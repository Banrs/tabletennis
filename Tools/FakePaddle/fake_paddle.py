#!/usr/bin/env python3
"""A fake iPhone paddle for testing a Mac game against Docs/PhoneProtocol.md.

One file, Python 3 standard library only.

It speaks protocol version 1 over UDP:
  phone -> Mac: Hello(1), Motion(2), Button(3), Ping(4), Goodbye(5)
  Mac -> phone: Welcome(16), Refused(17), Pong(18), Feedback(19),
                State(20), ButtonAck(21)

Motion is generated from a smooth wrist position path p(t) and a smooth wrist
rotation q(t) in the reference frame xArbitraryZVertical (z up, x right, y
forward).  The wire values are derived from those paths:
  * attitude        = q(t) as (x, y, z, w)
  * rotationRate    = body/device-frame angular velocity
                      from q(t)^-1 * dq/dt
  * userAcceleration = device-frame inertial signal -d2p/dt2 / g
So integrating rotationRate with the attitude reproduces q(t).

Recorded CSV columns:
  time,hand,qx,qy,qz,qw,rot_x,rot_y,rot_z,acc_x,acc_y,acc_z
"""

from __future__ import annotations

import argparse
import csv
import heapq
import math
import random
import select
import signal
import socket
import struct
import sys
import threading
import time
from collections import deque
from dataclasses import dataclass
from typing import Any, Deque, Dict, List, NamedTuple, Optional, Sequence, Tuple

Vec3 = Tuple[float, float, float]
Quat = Tuple[float, float, float, float]  # w, x, y, z

# ---------------------------------------------------------------------------
# Protocol constants and wire format
# ---------------------------------------------------------------------------

MAGIC = 0x5450
VERSION = 1
MAX_DATAGRAM = 256

T_HELLO = 1
T_MOTION = 2
T_BUTTON = 3
T_PING = 4
T_GOODBYE = 5

T_WELCOME = 16
T_REFUSED = 17
T_PONG = 18
T_FEEDBACK = 19
T_STATE = 20
T_BUTTON_ACK = 21

HEADER_SIZE = 12
SAMPLE_SIZE = 48

HEADER_STRUCT = struct.Struct("<HBBII")          # magic, version, type, session, sequence
HELLO_FIXED_STRUCT = struct.Struct("<HB")       # code, nameLength
MOTION_PREFIX_STRUCT = struct.Struct("<BBH")    # count, hand, reserved
SAMPLE_STRUCT = struct.Struct("<d10f")          # time, attitude xyzw, rot xyz, acc xyz
BUTTON_STRUCT = struct.Struct("<IB")            # eventId, button
PING_STRUCT = struct.Struct("<d")               # phoneTime
WELCOME_STRUCT = struct.Struct("<IB")           # newSession, slot
REFUSED_STRUCT = struct.Struct("<B")            # reason
PONG_STRUCT = struct.Struct("<dd")              # phoneTime, macTime
FEEDBACK_STRUCT = struct.Struct("<IB3sff")      # eventId, kind, reserved[3], strength, sharpness
STATE_STRUCT = struct.Struct("<BBBB")           # state, ownScore, otherScore, slot
BUTTON_ACK_STRUCT = struct.Struct("<I")         # eventId

# Protocol enumerations
BUTTON_MAIN = 1
BUTTON_RECENTRE = 2
BUTTON_PAUSE = 3

BUTTON_NAMES = {BUTTON_MAIN: "main", BUTTON_RECENTRE: "recentre", BUTTON_PAUSE: "pause"}
BUTTON_CODES = {name: code for code, name in BUTTON_NAMES.items()}

KIND_CONTACT = 1
KIND_BOUNCE = 2
KIND_MISS = 3
KIND_POINT_WON = 4
KIND_POINT_LOST = 5
KIND_YOUR_SERVE = 6
FEEDBACK_KINDS = {
    KIND_CONTACT: "contact",
    KIND_BOUNCE: "bounce",
    KIND_MISS: "miss",
    KIND_POINT_WON: "point_won",
    KIND_POINT_LOST: "point_lost",
    KIND_YOUR_SERVE: "your_serve",
}

STATE_WAITING = 0
STATE_RECENTRE = 1
STATE_SERVE = 2
STATE_RALLY = 3
STATE_PAUSED = 4
STATE_RESULT = 5
STATE_NAMES = {
    STATE_WAITING: "waiting",
    STATE_RECENTRE: "recentre",
    STATE_SERVE: "serve",
    STATE_RALLY: "rally",
    STATE_PAUSED: "paused",
    STATE_RESULT: "result",
}

REASON_WRONG_CODE = 1
REASON_FULL = 2
REASON_TOO_MANY_ATTEMPTS = 3
REASON_WRONG_VERSION = 4
REFUSED_REASONS = {
    REASON_WRONG_CODE: "wrong_code",
    REASON_FULL: "full",
    REASON_TOO_MANY_ATTEMPTS: "too_many_attempts",
    REASON_WRONG_VERSION: "wrong_version",
}

# Phone-side timing (seconds)
HELLO_INTERVAL = 0.250
PING_INTERVAL = 0.500
BUTTON_INTERVAL = 0.050
BUTTON_MAX_SENDS = 20  # at t=0, 50 ms, ..., 950 ms; at most 1 s
LINK_TIMEOUT = 3.0
MOTION_DT = 0.01  # 100 Hz
START_TIME = 1000.0  # phone clock of the first sample
G0 = 9.80665

CSV_HEADER = [
    "time", "hand", "qx", "qy", "qz", "qw",
    "rot_x", "rot_y", "rot_z", "acc_x", "acc_y", "acc_z",
]


def _check_uint(value: int, name: str, bits: int) -> int:
    if isinstance(value, bool) or not isinstance(value, int):
        raise ValueError("%s must be an integer" % name)
    if not (0 <= value < 1 << bits):
        raise ValueError("%s out of u%d range: %r" % (name, bits, value))
    return value


def _check_finite(value: float, name: str) -> float:
    f = float(value)
    if not math.isfinite(f):
        raise ValueError("%s must be finite" % name)
    return f


def pack_header(msg_type: int, session: int, sequence: int) -> bytes:
    _check_uint(msg_type, "type", 8)
    _check_uint(session, "session", 32)
    _check_uint(sequence, "sequence", 32)
    return HEADER_STRUCT.pack(MAGIC, VERSION, msg_type, session, sequence)


class MotionSample(NamedTuple):
    """One 48-byte motion sample, in wire order; the attitude is x y z w."""

    time: float
    att_x: float
    att_y: float
    att_z: float
    att_w: float
    rot_x: float
    rot_y: float
    rot_z: float
    acc_x: float
    acc_y: float
    acc_z: float

    def rot_xyz(self) -> Vec3:
        return (self.rot_x, self.rot_y, self.rot_z)

    def acc_xyz(self) -> Vec3:
        return (self.acc_x, self.acc_y, self.acc_z)


# ---- phone -> Mac packers -------------------------------------------------

def pack_hello(session: int, sequence: int, code: int, name: str) -> bytes:
    if isinstance(code, bool) or not isinstance(code, int) or not (0 <= code <= 9999):
        raise ValueError("code must be 0..9999")
    raw_name = name.encode("utf-8")
    if len(raw_name) > 24:
        raise ValueError("name must be at most 24 UTF-8 bytes")
    return (
        pack_header(T_HELLO, session, sequence)
        + HELLO_FIXED_STRUCT.pack(code, len(raw_name))
        + raw_name
    )


def pack_sample(sample: MotionSample) -> bytes:
    if not all(map(math.isfinite, sample)):
        raise ValueError("motion sample contains a non-finite value")
    return SAMPLE_STRUCT.pack(*sample)


def wire_roundtrip_sample(sample: MotionSample) -> MotionSample:
    """Return the sample exactly as it will appear after f32 wire encoding."""

    return MotionSample(*SAMPLE_STRUCT.unpack(pack_sample(sample)))


def pack_motion(session: int, sequence: int, hand: int, samples: Sequence[MotionSample]) -> bytes:
    if hand not in (0, 1):
        raise ValueError("hand must be 0 (right) or 1 (left)")
    if not (1 <= len(samples) <= 4):
        raise ValueError("motion datagram needs 1 to 4 samples")
    out = bytearray(pack_header(T_MOTION, session, sequence))
    out += MOTION_PREFIX_STRUCT.pack(len(samples), hand, 0)
    for s in samples:
        out += pack_sample(s)
    return bytes(out)


def pack_button(session: int, sequence: int, event_id: int, button: int) -> bytes:
    _check_uint(event_id, "eventId", 32)
    if button not in (BUTTON_MAIN, BUTTON_RECENTRE, BUTTON_PAUSE):
        raise ValueError("button must be 1, 2 or 3")
    return pack_header(T_BUTTON, session, sequence) + BUTTON_STRUCT.pack(event_id, button)


def pack_ping(session: int, sequence: int, phone_time: float) -> bytes:
    return pack_header(T_PING, session, sequence) + PING_STRUCT.pack(_check_finite(phone_time, "phoneTime"))


def pack_goodbye(session: int, sequence: int) -> bytes:
    return pack_header(T_GOODBYE, session, sequence)


# ---- Mac -> phone packers (for tests / tiny servers) ----------------------

def pack_welcome(session: int, sequence: int, new_session: int, slot: int) -> bytes:
    _check_uint(new_session, "newSession", 32)
    if slot not in (0, 1):
        raise ValueError("slot must be 0 or 1")
    return pack_header(T_WELCOME, session, sequence) + WELCOME_STRUCT.pack(new_session, slot)


def pack_refused(session: int, sequence: int, reason: int) -> bytes:
    _check_uint(reason, "reason", 8)
    return pack_header(T_REFUSED, session, sequence) + REFUSED_STRUCT.pack(reason)


def pack_pong(session: int, sequence: int, phone_time: float, mac_time: float) -> bytes:
    return (
        pack_header(T_PONG, session, sequence)
        + PONG_STRUCT.pack(
            _check_finite(phone_time, "phoneTime"),
            _check_finite(mac_time, "macTime"),
        )
    )


def pack_feedback(
    session: int,
    sequence: int,
    event_id: int,
    kind: int,
    strength: float,
    sharpness: float,
) -> bytes:
    _check_uint(event_id, "eventId", 32)
    _check_uint(kind, "kind", 8)
    st = _check_finite(strength, "strength")
    sh = _check_finite(sharpness, "sharpness")
    return pack_header(T_FEEDBACK, session, sequence) + FEEDBACK_STRUCT.pack(event_id, kind, b"", st, sh)


def pack_state(
    session: int,
    sequence: int,
    state: int,
    own_score: int,
    other_score: int,
    slot: int,
) -> bytes:
    for name, val in (("state", state), ("ownScore", own_score), ("otherScore", other_score), ("slot", slot)):
        _check_uint(val, name, 8)
    return pack_header(T_STATE, session, sequence) + STATE_STRUCT.pack(state, own_score, other_score, slot)


def pack_button_ack(session: int, sequence: int, event_id: int) -> bytes:
    _check_uint(event_id, "eventId", 32)
    return pack_header(T_BUTTON_ACK, session, sequence) + BUTTON_ACK_STRUCT.pack(event_id)


# ---- decoding / validation ------------------------------------------------

# Messages with one fixed payload: its layout and the names of its fields.
FIXED_PAYLOADS = {
    T_BUTTON: (BUTTON_STRUCT, ("event_id", "button")),
    T_PING: (PING_STRUCT, ("phone_time",)),
    T_GOODBYE: (struct.Struct("<"), ()),
    T_WELCOME: (WELCOME_STRUCT, ("new_session", "slot")),
    T_REFUSED: (REFUSED_STRUCT, ("reason",)),
    T_PONG: (PONG_STRUCT, ("phone_time", "mac_time")),
    T_FEEDBACK: (FEEDBACK_STRUCT, ("event_id", "kind", "reserved", "strength", "sharpness")),
    T_STATE: (STATE_STRUCT, ("state", "own_score", "other_score", "slot")),
    T_BUTTON_ACK: (BUTTON_ACK_STRUCT, ("event_id",)),
}


def decode_message(data: bytes) -> Optional[Dict[str, Any]]:
    """Decode and structurally validate one datagram.

    Returns a dict with 'type', 'session', 'sequence' and payload fields, or
    None when the datagram must be dropped (bad magic, version, type, length,
    non-finite number, invalid UTF-8).
    """

    if not HEADER_SIZE <= len(data) <= MAX_DATAGRAM:
        return None
    magic, version, mtype, session, sequence = HEADER_STRUCT.unpack_from(data)
    if magic != MAGIC or version != VERSION:
        return None
    msg: Dict[str, Any] = {"type": mtype, "session": session, "sequence": sequence}
    payload = data[HEADER_SIZE:]

    if mtype in FIXED_PAYLOADS:
        layout, names = FIXED_PAYLOADS[mtype]
        if len(payload) != layout.size:
            return None
        values = layout.unpack(payload)
        if not all(math.isfinite(v) for v in values if isinstance(v, float)):
            return None
        msg.update(zip(names, values))
        return msg

    if mtype == T_HELLO:
        if len(payload) < HELLO_FIXED_STRUCT.size:
            return None
        code, name_len = HELLO_FIXED_STRUCT.unpack_from(payload)
        raw_name = payload[HELLO_FIXED_STRUCT.size:]
        if name_len > 24 or len(raw_name) != name_len:
            return None
        try:
            name = raw_name.decode("utf-8")
        except UnicodeDecodeError:
            return None
        msg.update(code=code, name_length=name_len, name=name)
        return msg

    if mtype == T_MOTION:
        if len(payload) < MOTION_PREFIX_STRUCT.size:
            return None
        count, hand, reserved = MOTION_PREFIX_STRUCT.unpack_from(payload)
        body = payload[MOTION_PREFIX_STRUCT.size:]
        if not (1 <= count <= 4) or len(body) != SAMPLE_SIZE * count:
            return None
        samples = [MotionSample(*vals) for vals in SAMPLE_STRUCT.iter_unpack(body)]
        if not all(math.isfinite(v) for sample in samples for v in sample):
            return None
        msg.update(count=count, hand=hand, reserved=reserved, samples=samples)
        return msg

    return None


# ---------------------------------------------------------------------------
# Quaternion math.  Internally q = (w, x, y, z); wire attitude is x, y, z, w.
# q maps device-frame vectors into the reference frame: v_ref = R(q) v_dev.
# ---------------------------------------------------------------------------

Q_IDENTITY: Quat = (1.0, 0.0, 0.0, 0.0)


def q_mul(a: Quat, b: Quat) -> Quat:
    aw, ax, ay, az = a
    bw, bx, by, bz = b
    return (
        aw * bw - ax * bx - ay * by - az * bz,
        aw * bx + ax * bw + ay * bz - az * by,
        aw * by - ax * bz + ay * bw + az * bx,
        aw * bz + ax * by - ay * bx + az * bw,
    )


def q_conj(q: Quat) -> Quat:
    return (q[0], -q[1], -q[2], -q[3])


def q_dot(a: Quat, b: Quat) -> float:
    return sum(x * y for x, y in zip(a, b))


def q_near(q: Quat, other: Quat) -> Quat:
    """The same rotation as other, with the sign that is closer to q."""

    return tuple(-c for c in other) if q_dot(q, other) < 0.0 else other


def q_normalize(q: Quat) -> Quat:
    n = math.sqrt(q_dot(q, q))
    if n == 0.0 or not math.isfinite(n):
        return Q_IDENTITY
    return (q[0] / n, q[1] / n, q[2] / n, q[3] / n)


def q_from_axis_angle(axis: Vec3, angle: float) -> Quat:
    ax, ay, az = axis
    n = math.sqrt(ax * ax + ay * ay + az * az)
    if n == 0.0:
        return Q_IDENTITY
    half = 0.5 * angle
    s = math.sin(half) / n
    return (math.cos(half), ax * s, ay * s, az * s)


def quat_exp(rotvec: Vec3) -> Quat:
    """Quaternion exponential of a rotation vector (radians)."""

    x, y, z = rotvec
    angle = math.sqrt(x * x + y * y + z * z)
    if angle < 1e-12:
        return q_normalize((1.0, 0.5 * x, 0.5 * y, 0.5 * z))
    half = 0.5 * angle
    s = math.sin(half) / angle
    return (math.cos(half), x * s, y * s, z * s)


def quat_log(q: Quat) -> Vec3:
    """Rotation vector (radians) of a unit quaternion, choosing angle <= pi."""

    w, x, y, z = q
    if w < 0.0:
        w, x, y, z = -w, -x, -y, -z
    w = min(1.0, max(-1.0, w))
    vnorm = math.sqrt(x * x + y * y + z * z)
    if vnorm < 1e-12:
        return (0.0, 0.0, 0.0)
    angle = 2.0 * math.atan2(vnorm, w)
    s = angle / vnorm
    return (x * s, y * s, z * s)


def q_rotate(q: Quat, v: Vec3) -> Vec3:
    """Rotate v by q: R(q) v."""

    w, x, y, z = q
    vx, vy, vz = v
    tx = 2.0 * (y * vz - z * vy)
    ty = 2.0 * (z * vx - x * vz)
    tz = 2.0 * (x * vy - y * vx)
    return (
        vx + w * tx + (y * tz - z * ty),
        vy + w * ty + (z * tx - x * tz),
        vz + w * tz + (x * ty - y * tx),
    )


def q_rotate_inv(q: Quat, v: Vec3) -> Vec3:
    return q_rotate(q_conj(q), v)


def q_angle_between(a: Quat, b: Quat) -> float:
    """Angle in radians between two orientations, ignoring quaternion sign."""

    an = q_normalize(a)
    bn = q_normalize(b)
    return 2.0 * math.acos(min(1.0, abs(q_dot(an, bn))))


# Ready attitude: phone upright, screen facing the player, top up.
# It maps device z (out of screen) to reference -y and device y to reference +z.
Q_BASE = q_from_axis_angle((1.0, 0.0, 0.0), math.pi / 2.0)


def quat_from_angles(yaw: float, pitch: float, roll: float) -> Quat:
    """Orientation helper used for the ready pose and idle hand tremor.

    q = Rz(yaw) * Rx(pitch) * Ry(roll) * Q_BASE
    Angles are radians in the reference frame.  The composition is smooth in
    all three angles and stays well away from quaternion sign flips.
    """

    q = q_from_axis_angle((0.0, 0.0, 1.0), yaw)
    q = q_mul(q, q_from_axis_angle((1.0, 0.0, 0.0), pitch))
    q = q_mul(q, q_from_axis_angle((0.0, 1.0, 0.0), roll))
    return q_mul(q, Q_BASE)


# ---------------------------------------------------------------------------
# Motion presets
# ---------------------------------------------------------------------------

def smootherstep(u: float) -> float:
    if u <= 0.0:
        return 0.0
    if u >= 1.0:
        return 1.0
    return u * u * u * (u * (u * 6.0 - 15.0) + 10.0)


def smootherstep_d(u: float) -> float:
    if u <= 0.0 or u >= 1.0:
        return 0.0
    return 30.0 * u * u * (1.0 - u) * (1.0 - u)


def _v_add(a: Vec3, b: Vec3) -> Vec3:
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def _v_scale(a: Vec3, k: float) -> Vec3:
    return (a[0] * k, a[1] * k, a[2] * k)


def _v_norm(a: Vec3) -> float:
    return math.sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2])


def _v_lerp(a: Vec3, b: Vec3, s: float) -> Vec3:
    return (
        a[0] + (b[0] - a[0]) * s,
        a[1] + (b[1] - a[1]) * s,
        a[2] + (b[2] - a[2]) * s,
    )


# Reference frame: x right, y forward (toward net), z up.  Metres.
P0_RIGHT = (0.28, 0.30, 0.95)


@dataclass(frozen=True)
class PresetConfig:
    duration: float
    peak_speed: float
    face_angle: float  # degrees
    # fractions of the cycle: ready hold, backswing, forward swing, recovery
    phases: Quat
    # key position offsets (metres) relative to the ready position (right hand)
    back_offset: Vec3
    forward_vec: Vec3  # backswing top -> follow-through
    curve: Vec3        # orthogonal arc added to forward swing
    # Wrist rotation keys as rotation vectors in device-frame axes (degrees):
    # ready -> backswing top, and backswing top -> follow-through.
    # The recovery uses the single shortest rotation from the follow-through
    # back to the ready attitude.
    back_rot: Vec3
    swing_rot: Vec3


_ZERO3 = (0.0, 0.0, 0.0)

PRESET_CONFIGS: Dict[str, PresetConfig] = {
    "idle": PresetConfig(
        1.0, 0.0, 0.0,
        (1.0, 0.0, 0.0, 0.0),
        _ZERO3, _ZERO3, _ZERO3, _ZERO3, _ZERO3,
    ),
    "forehand_drive": PresetConfig(
        1.10, 4.5, 8.0,
        (0.22, 0.20, 0.28, 0.30),
        (0.10, -0.24, -0.04),
        (-0.22, 0.72, 0.22),
        (0.0, 0.0, 0.05),
        (5.4, -9.0, 2.7),
        (-10.8, 17.1, -6.3),
    ),
    "forehand_loop": PresetConfig(
        1.20, 5.0, 20.0,
        (0.20, 0.20, 0.28, 0.32),
        (0.12, -0.28, -0.16),
        (-0.24, 0.66, 0.42),
        (0.02, 0.0, 0.08),
        (8.1, -10.8, 5.4),
        (-10.8, 18.0, -14.4),
    ),
    "backhand_drive": PresetConfig(
        1.15, 4.2, 5.0,
        (0.22, 0.20, 0.28, 0.30),
        (-0.20, -0.20, 0.0),
        (0.26, 0.68, 0.20),
        (0.0, 0.0, 0.05),
        (4.5, 9.0, -3.6),
        (-9.9, -16.2, 9.0),
    ),
    "push": PresetConfig(
        1.00, 2.2, 15.0,
        (0.26, 0.20, 0.26, 0.28),
        (0.05, -0.16, 0.03),
        (-0.03, 0.34, 0.04),
        (0.0, 0.0, 0.02),
        (4.5, -3.6, 1.8),
        (-3.6, 7.2, -3.6),
    ),
    "serve": PresetConfig(
        1.40, 6.0, 10.0,
        (0.24, 0.22, 0.26, 0.28),
        (0.04, -0.14, -0.26),
        (-0.06, 0.20, 0.85),
        (0.0, 0.04, 0.03),
        (13.5, -4.5, 4.5),
        (-24.3, 7.2, -8.1),
    ),
    "wild_overhit": PresetConfig(
        1.00, 9.0, 32.0,
        (0.16, 0.20, 0.30, 0.34),
        (0.22, -0.38, -0.06),
        (-0.34, 0.72, 0.38),
        (0.05, 0.0, 0.10),
        (7.2, -8.1, 3.6),
        (-15.3, 17.1, -12.6),
    ),
}

PRESET_NAMES = list(PRESET_CONFIGS)


class PresetMotion:
    """Ready hold -> backswing -> forward swing -> recovery cycle.

    All phase transitions use the quintic smootherstep, which has zero first
    and second derivatives at every phase boundary, so position, velocity,
    acceleration, orientation and angular velocity are continuous (C2).
    """

    def __init__(self, cfg: PresetConfig, duration: float, peak_speed: float, face_angle_deg: float):
        self.T = duration
        ready_f, back_f, fwd_f, _ = cfg.phases
        self.t_ready = ready_f * self.T
        self.t_back = self.t_ready + back_f * self.T
        self.t_fwd = self.t_back + fwd_f * self.T
        self.t_back_dur = self.t_back - self.t_ready
        self.t_fwd_dur = self.t_fwd - self.t_back
        self.t_rec_dur = self.T - self.t_fwd

        self.p0 = P0_RIGHT
        self.p1 = _v_add(self.p0, cfg.back_offset)
        d = cfg.forward_vec
        b = cfg.curve

        # Find the unscaled peak forward-swing speed numerically, then scale
        # the swing displacement so that the peak speed equals the option.
        max_unscaled = 0.0
        steps = 2000
        for i in range(steps + 1):
            u = i / float(steps)
            s = smootherstep(u)
            sd = smootherstep_d(u) / self.t_fwd_dur
            bump_d = math.pi * math.sin(2.0 * math.pi * s)
            vec = (
                d[0] + b[0] * bump_d,
                d[1] + b[1] * bump_d,
                d[2] + b[2] * bump_d,
            )
            max_unscaled = max(max_unscaled, sd * _v_norm(vec))
        k = peak_speed / max_unscaled
        self.d = _v_scale(d, k)
        self.b = _v_scale(b, k)
        self.p2 = _v_add(self.p1, self.d)

        # Attitude path.  q_ready includes the face-angle pitch about ref x.
        # Each motion phase rotates about one fixed body axis by a smooth
        # angle (smootherstep): q = q_start * exp(vec * s(u)).
        # That keeps device-frame angular velocity along a fixed axis during
        # each phase (zero at phase boundaries), so integrating the sampled
        # rates reproduces the attitude very accurately.
        self.q_ready = quat_from_angles(0.0, math.radians(face_angle_deg), 0.0)
        self.back_vec = tuple(math.radians(a) for a in cfg.back_rot)
        self.swing_vec = tuple(math.radians(a) for a in cfg.swing_rot)
        self.q_back = q_mul(self.q_ready, quat_exp(self.back_vec))
        self.q_fwd = q_mul(self.q_back, quat_exp(self.swing_vec))
        # Recovery vector in the follow-through body frame back to ready.
        self.rec_vec = quat_log(q_mul(q_conj(self.q_fwd), self.q_ready))

    def _phase(self, t: float) -> Tuple[str, float]:
        """The part of the cycle at time t, and how far through it the eased motion is."""

        if t < self.t_ready or t >= self.T:
            return "ready", 0.0
        if t < self.t_back:
            return "back", smootherstep((t - self.t_ready) / self.t_back_dur)
        if t < self.t_fwd:
            return "forward", smootherstep((t - self.t_back) / self.t_fwd_dur)
        return "recovery", smootherstep((t - self.t_fwd) / self.t_rec_dur)

    def position(self, t: float) -> Vec3:
        phase, s = self._phase(t)
        if phase == "ready":
            return self.p0
        if phase == "back":
            return _v_lerp(self.p0, self.p1, s)
        if phase == "forward":
            bump = math.sin(math.pi * s) ** 2
            return tuple(p + d * s + b * bump for p, d, b in zip(self.p1, self.d, self.b))
        return _v_lerp(self.p2, self.p0, s)

    def quaternion(self, t: float) -> Quat:
        """Attitude quaternion (w, x, y, z) at cycle phase time t."""

        phase, s = self._phase(t)
        if phase == "ready":
            return self.q_ready
        start, turn = {
            "back": (self.q_ready, self.back_vec),
            "forward": (self.q_back, self.swing_vec),
            "recovery": (self.q_fwd, self.rec_vec),
        }[phase]
        return q_mul(start, quat_exp(_v_scale(turn, s)))


class HandTremor:
    """Smooth deterministic hand tremor for the idle preset.

    Each channel is a sum of a few sinusoids with seed-chosen frequencies,
    phases and amplitudes.  Position amplitude is about 1.6 mm per axis and
    orientation amplitude about 0.01 rad per axis.
    """

    def __init__(self, rng: random.Random):
        self.pos_channels = [self._make_channel(rng, 3, 0.0016, 1.0, 5.5) for _ in range(3)]
        self.ang_channels = [self._make_channel(rng, 3, 0.010, 0.6, 3.5) for _ in range(3)]

    @staticmethod
    def _make_channel(
        rng: random.Random, n: int, amplitude: float, fmin: float, fmax: float
    ) -> Tuple[Tuple[Vec3, ...], float]:
        comps: List[Vec3] = []
        total = 0.0
        for _ in range(n):
            a = rng.uniform(0.4, 1.0)
            f = rng.uniform(fmin, fmax)
            ph = rng.uniform(0.0, 2.0 * math.pi)
            comps.append((a, f, ph))
            total += a
        scale = amplitude / total
        scaled = tuple((a * scale, f, ph) for a, f, ph in comps)
        offset = sum(a * math.sin(ph) for a, f, ph in scaled)
        return scaled, offset

    @staticmethod
    def _eval(channel: Tuple[Tuple[Vec3, ...], float], t: float) -> float:
        comps, offset = channel
        return sum(a * math.sin(2.0 * math.pi * f * t + ph) for a, f, ph in comps) - offset

    def position(self, t: float) -> Vec3:
        return tuple(self._eval(channel, t) for channel in self.pos_channels)

    def angles(self, t: float) -> Vec3:
        return tuple(self._eval(channel, t) for channel in self.ang_channels)


def parse_button(value: str) -> int:
    """A button from its name or its number."""

    key = value.strip().lower()
    if key in BUTTON_CODES:
        return BUTTON_CODES[key]
    if key.isdigit() and int(key) in BUTTON_NAMES:
        return int(key)
    raise ValueError("unknown button %r" % (value,))


def parse_hand(value: str) -> int:
    v = value.strip().lower()
    if v in ("right", "r", "0"):
        return 0
    if v in ("left", "l", "1"):
        return 1
    raise ValueError("hand must be right/0 or left/1")


class MotionGenerator:
    """Deterministic 100 Hz motion sample generator.

    Derives attitude, device-frame rotation rate and device-frame user
    acceleration from smooth q(t) and p(t).  Device frame uses the same axes
    as the attitude: rotationRate and userAcceleration are expressed in the
    phone's own frame, and q maps device vectors to xArbitraryZVertical.
    """

    def __init__(
        self,
        preset: str = "idle",
        hand: str = "right",
        peak_speed: Optional[float] = None,
        duration: Optional[float] = None,
        face_angle: Optional[float] = None,
        seed: Optional[int] = 0,
    ):
        cfg = PRESET_CONFIGS[preset]
        self.hand_code = parse_hand(hand)
        self.sample_index = 0
        self.face_angle_deg = cfg.face_angle if face_angle is None else face_angle
        self.tremor: Optional[HandTremor] = None
        self.motion: Optional[PresetMotion] = None
        if preset == "idle":
            self.tremor = HandTremor(random.Random(seed))
            self.cycle_duration = cfg.duration
        else:
            self.cycle_duration = cfg.duration if duration is None else duration
            self.motion = PresetMotion(
                cfg, self.cycle_duration, cfg.peak_speed if peak_speed is None else peak_speed, self.face_angle_deg
            )

    # -- pose evaluation ----------------------------------------------------
    def pose(self, phase_t: float) -> Tuple[Vec3, Quat]:
        """Return (position in reference frame, quaternion wxyz) at phase_t.

        The idle preset has no cycle, so there it is the time since the start.
        """

        if self.tremor is not None:
            p = _v_add(P0_RIGHT, self.tremor.position(phase_t))
            yaw, pitch, roll = self.tremor.angles(phase_t)
            q = quat_from_angles(yaw, pitch + math.radians(self.face_angle_deg), roll)
        else:
            p = self.motion.position(phase_t)
            q = self.motion.quaternion(phase_t)

        if self.hand_code == 1:
            # Mirror through the reference yz plane: x -> -x and, for a
            # quaternion, (w, x, y, z) -> (w, x, -y, -z).
            p = (-p[0], p[1], p[2])
            q = (q[0], q[1], -q[2], -q[3])
        return p, q

    def _make_sample(self, phase_t: float, timestamp: float) -> MotionSample:
        hq = 1e-5
        ha = 1e-4
        p, q = self.pose(phase_t)
        q_plus = q_near(q, self.pose(phase_t + hq)[1])
        q_minus = q_near(q, self.pose(phase_t - hq)[1])
        qd = tuple((a - b) / (2.0 * hq) for a, b in zip(q_plus, q_minus))
        # q_dot = 0.5 * q * (0, omega_body)  =>  omega_body = 2 * vec(q^-1 q_dot)
        wq = q_mul(q_conj(q), qd)

        # Exact body-frame rotation increment to the next 100 Hz sample.
        # Averaging the instantaneous derivative with that forward increment
        # (a half-sample lead) keeps the reported rate centred for integration:
        # either left-endpoint or midpoint quaternion integration reproduces
        # the attitude well inside 0.5 degrees.
        q_next = q_near(q, self.pose(phase_t + MOTION_DT)[1])
        delta = quat_log(q_mul(q_conj(q), q_next))
        omega = tuple(0.5 * (2.0 * w + d / MOTION_DT) for w, d in zip(wq[1:], delta))

        p_plus, _ = self.pose(phase_t + ha)
        p_minus, _ = self.pose(phase_t - ha)
        acc_ref = tuple((a - 2.0 * b + c) / (ha * ha) / G0 for a, b, c in zip(p_plus, p, p_minus))
        # Match the sign of raw CMDeviceMotion samples in the recorded phone sessions.
        acc_dev = tuple(-v for v in q_rotate_inv(q, acc_ref))
        return MotionSample(timestamp, *q[1:], q[0], *omega, *acc_dev)

    # -- sampling -----------------------------------------------------------
    def next_sample(self, phase_t: Optional[float] = None) -> MotionSample:
        """Emit the next sample and advance the 100 Hz sample clock.

        The preset loops, unless phase_t asks for one point of its cycle: 0 is
        the ready hold. The idle preset always keeps its tremor.
        """

        t_rel = self.sample_index * MOTION_DT
        self.sample_index += 1
        if self.tremor is not None:
            phase_t = t_rel
        elif phase_t is None:
            phase_t = math.fmod(t_rel, self.cycle_duration)
            if phase_t < 1e-9 or self.cycle_duration - phase_t < 1e-9:
                phase_t = 0.0
        return self._make_sample(phase_t, START_TIME + t_rel)


# ---------------------------------------------------------------------------
# CSV record / replay helpers
# ---------------------------------------------------------------------------

def load_csv_samples(path: str) -> List[Tuple[MotionSample, int]]:
    rows: List[Tuple[MotionSample, int]] = []
    with open(path, "r", newline="", encoding="utf-8") as handle:
        reader = csv.reader(handle)
        try:
            header = next(reader)
        except StopIteration:
            raise ValueError("replay CSV is empty: %s" % path)
        if header != CSV_HEADER:
            raise ValueError(
                "replay CSV header must be %s, got %s" % (",".join(CSV_HEADER), ",".join(header))
            )
        for line_no, row in enumerate(reader, start=2):
            if not row or all(cell.strip() == "" for cell in row):
                continue
            if len(row) != len(CSV_HEADER):
                raise ValueError("replay CSV line %d has %d columns, expected %d" % (line_no, len(row), len(CSV_HEADER)))
            try:
                hand = int(row[1])
                if hand not in (0, 1):
                    raise ValueError("hand must be 0 or 1")
                vals = [float(cell) for cell in [row[0]] + row[2:]]
            except ValueError as exc:
                raise ValueError("replay CSV line %d: %s" % (line_no, exc))
            if not all(math.isfinite(v) for v in vals):
                raise ValueError("replay CSV line %d contains a non-finite number" % line_no)
            rows.append((MotionSample(*vals), hand))
    return rows


# ---------------------------------------------------------------------------
# Network simulation and protocol state machine
# ---------------------------------------------------------------------------

class Impairment:
    """Seeded outbound packet loss / delay / jitter simulator."""

    def __init__(self, loss: float = 0.0, jitter_ms: float = 0.0, delay_ms: float = 0.0, seed: Optional[int] = None):
        self.loss = loss / 100.0
        self.jitter = jitter_ms / 1000.0
        self.delay = delay_ms / 1000.0
        self.rng = random.Random(seed)
        self.considered = 0
        self.dropped = 0

    def schedule(self, now: float, data: bytes) -> Optional[Tuple[float, bytes]]:
        """Return (send_at, data), or None if the packet is dropped."""

        self.considered += 1
        if self.loss > 0.0 and self.rng.random() < self.loss:
            self.dropped += 1
            return None
        send_at = now + self.delay
        if self.jitter > 0.0:
            send_at += self.rng.uniform(0.0, self.jitter)
        return send_at, data


@dataclass
class PendingButton:
    event_id: int
    button_code: int
    started: float
    next_send: float
    sends_done: int


class FakePhone:
    """The fake iPhone protocol state machine over one UDP socket."""

    def __init__(
        self,
        host: str,
        port: int,
        code: int = 0,
        name: str = "FakePaddle",
        hand: str = "right",
        preset: str = "idle",
        peak_speed: Optional[float] = None,
        duration: Optional[float] = None,
        face_angle: Optional[float] = None,
        seed: Optional[int] = None,
        loss: float = 0.0,
        jitter: float = 0.0,
        delay: float = 0.0,
        swing_on_state: bool = False,
        interval: float = 1.5,
        record: Optional[str] = None,
        replay: Optional[str] = None,
        run_seconds: Optional[float] = None,
        cycles: Optional[int] = None,
        buttons: str = "",
        link_timeout: float = LINK_TIMEOUT,
        out=None,
    ):
        self.host = host
        self.port = port
        self.code = code
        self.name = name.encode("utf-8")[:24].decode("utf-8", "ignore")
        self.preset = preset
        self.generator = MotionGenerator(
            preset=preset,
            hand=hand,
            peak_speed=peak_speed,
            duration=duration,
            face_angle=face_angle,
            seed=seed,
        )
        self.impairment = Impairment(loss=loss, jitter_ms=jitter, delay_ms=delay, seed=seed)
        self.swing_on_state = swing_on_state
        self.interval = interval
        self.record_path = record
        self.replay_samples = load_csv_samples(replay) if replay else None
        self.run_seconds = float("inf") if run_seconds is None else run_seconds
        self.cycles = cycles
        self.link_timeout = link_timeout
        self.out = sys.stdout if out is None else out
        self.cli_buttons = [parse_button(item) for item in buttons.split(",") if item.strip()]

        self.sock: Optional[socket.socket] = None
        self.stop_event: Optional[threading.Event] = None
        self.record_file = None
        self.record_writer = None
        self._reset()

    def _reset(self) -> None:
        """Everything a run changes, as it is before the first Hello."""

        self.refused = False
        self.finished = False

        self.tx_sequence = 0
        self.session = 0
        self.welcomed = False
        self.last_rx = 0.0
        self.next_hello = 0.0
        self.next_ping = 0.0
        self.next_motion = 0.0
        self.send_queue: List[Tuple[float, int, bytes]] = []
        self.queue_counter = 0
        self.next_button_event_id = 1
        self.seen_feedback: Deque[Tuple[int, int]] = deque(maxlen=4096)  # session, event id
        self.swing_start_index = 0
        self.completed_cycles = 0
        self.swing_request_times: List[float] = []
        self.replay_index = 0
        self.replay_start_wall = 0.0
        self.replay_start_time = 0.0
        self.replay_next_due = 0.0
        self._forget_link()

    def _forget_link(self) -> None:
        """Nothing pressed, sent or shown in one session carries over to the next."""

        self.pending_buttons: List[PendingButton] = []
        self.button_names: Dict[int, str] = {}
        self.last_samples: Deque[MotionSample] = deque(maxlen=4)
        self.prev_state: Optional[int] = None
        self.next_rally_swing: Optional[float] = None
        self.swing_active = False
        self.swing_pending = False
        self.replay_reset_timing = True

    # -- output -------------------------------------------------------------
    def log(self, line: str) -> None:
        try:
            self.out.write(line + "\n")
            self.out.flush()
        except Exception:
            pass

    # -- socket / scheduling ------------------------------------------------
    def _next_seq(self) -> int:
        self.tx_sequence = (self.tx_sequence + 1) & 0xFFFFFFFF
        if self.tx_sequence == 0:
            self.tx_sequence = 1
        return self.tx_sequence

    def _transmit(self, packet: bytes, now: float) -> None:
        scheduled = self.impairment.schedule(now, packet)
        if scheduled is not None:
            self._queue(*scheduled)

    def _queue(self, send_at: float, data: bytes) -> None:
        heapq.heappush(self.send_queue, (send_at, self.queue_counter, data))
        self.queue_counter += 1

    def _flush_send_queue(self, now: float) -> None:
        while self.send_queue and self.send_queue[0][0] <= now:
            _, _, data = heapq.heappop(self.send_queue)
            try:
                self.sock.send(data)
            except (BlockingIOError, InterruptedError):
                # Re-queue very briefly; localhost UDP should not hit this.
                self._queue(now + 0.0005, data)
                break
            except OSError:
                pass

    # -- phone -> Mac message senders --------------------------------------
    def _send_button(self, pending: PendingButton, now: float) -> None:
        packet = pack_button(self.session, self._next_seq(), pending.event_id, pending.button_code)
        self._transmit(packet, now)

    def press_button(self, code: int, now: float) -> None:
        """Press a button and retry it every 50 ms until its ButtonAck (max 1 s)."""

        event_id = self.next_button_event_id
        self.next_button_event_id += 1
        self.button_names[event_id] = BUTTON_NAMES[code]
        # The first copy goes right away; the service loop handles retries.
        pending = PendingButton(event_id, code, started=now, next_send=now + BUTTON_INTERVAL, sends_done=1)
        self.pending_buttons.append(pending)
        self._send_button(pending, now)

    def _service_buttons(self, now: float) -> None:
        for pending in self.pending_buttons:
            while pending.sends_done < BUTTON_MAX_SENDS and now >= pending.next_send - 1e-9:
                self._send_button(pending, now)
                pending.sends_done += 1
                pending.next_send = pending.started + pending.sends_done * BUTTON_INTERVAL
        self.pending_buttons = [b for b in self.pending_buttons if b.sends_done < BUTTON_MAX_SENDS]

    # -- received Mac -> phone messages ------------------------------------
    def _handle_datagram(self, data: bytes, now: float) -> None:
        msg = decode_message(data)
        if msg is None:
            return
        mtype = msg["type"]
        if mtype == T_WELCOME:
            self._handle_welcome(msg, now)
            return
        if mtype == T_REFUSED:
            if msg["session"] in (0, self.session):
                self._handle_refused(msg)
            return
        # Everything else needs an established matching session.
        if not self.welcomed or msg["session"] != self.session:
            return
        self.last_rx = now
        if mtype == T_PONG:
            self._handle_pong(msg, now)
        elif mtype == T_FEEDBACK:
            self._handle_feedback(msg)
        elif mtype == T_STATE:
            self._handle_state(msg, now)
        elif mtype == T_BUTTON_ACK:
            self._handle_button_ack(msg)
        # Phone-to-Mac message types are ignored.

    def _handle_welcome(self, msg: Dict[str, Any], now: float) -> None:
        new_session = msg["new_session"]
        # Before welcome the header session is 0; after welcome it is the
        # assigned session.  Accept either 0 or newSession on Welcome itself.
        if msg["session"] not in (0, new_session):
            return
        if self.welcomed:
            if new_session == self.session:
                self.last_rx = now
            return
        self.last_rx = now
        self.session = new_session
        self.welcomed = True
        self._forget_link()
        self.next_ping = now + PING_INTERVAL
        self.next_motion = now
        self.log("Welcome session=%d slot=%d" % (new_session, msg["slot"]))
        codes, self.cli_buttons = self.cli_buttons, []
        for code in codes:
            self.press_button(code, now)

    def _handle_refused(self, msg: Dict[str, Any]) -> None:
        self.refused = True
        self.log("Refused reason=%s code=%d" % (REFUSED_REASONS.get(msg["reason"], "unknown"), msg["reason"]))

    def _handle_pong(self, msg: Dict[str, Any], now: float) -> None:
        rtt_ms = (now - msg["phone_time"]) * 1000.0
        self.log("Pong phoneTime=%.6f macTime=%.6f rttMs=%.3f" % (msg["phone_time"], msg["mac_time"], rtt_ms))

    def _handle_feedback(self, msg: Dict[str, Any]) -> None:
        event = (self.session, msg["event_id"])
        if event in self.seen_feedback:
            return
        self.seen_feedback.append(event)
        self.log(
            "Feedback eventId=%d kind=%s strength=%.3f sharpness=%.3f"
            % (msg["event_id"], FEEDBACK_KINDS.get(msg["kind"], "unknown(%d)" % msg["kind"]), msg["strength"], msg["sharpness"])
        )

    def _handle_state(self, msg: Dict[str, Any], now: float) -> None:
        state = msg["state"]
        self.log(
            "State state=%s ownScore=%d otherScore=%d slot=%d"
            % (STATE_NAMES.get(state, "unknown(%d)" % state), msg["own_score"], msg["other_score"], msg["slot"])
        )
        prev = self.prev_state
        self.prev_state = state
        if not self.swing_on_state:
            return
        if state == STATE_SERVE:
            self.next_rally_swing = None
            if prev != STATE_SERVE:
                self.press_button(BUTTON_MAIN, now)
                self._request_swing(now)
        elif state == STATE_RALLY:
            if prev != STATE_RALLY or self.next_rally_swing is None:
                self.next_rally_swing = now
        else:
            self.next_rally_swing = None

    def _handle_button_ack(self, msg: Dict[str, Any]) -> None:
        event_id = msg["event_id"]
        if event_id not in self.button_names:
            return
        name = self.button_names.pop(event_id)
        self.pending_buttons = [b for b in self.pending_buttons if b.event_id != event_id]
        self.log("ButtonAck eventId=%d button=%s" % (event_id, name))

    def _lose_link(self, now: float) -> None:
        self.log("Link lost; returning to Hello")
        self.welcomed = False
        self.session = 0
        self.next_hello = now
        self._forget_link()

    # -- state-triggered swings --------------------------------------------
    def _request_swing(self, now: float) -> None:
        if self.preset == "idle" or self.replay_samples is not None:
            return
        self.swing_request_times.append(now)
        self.swing_pending = True

    def _service_rally_swing(self, now: float) -> None:
        if self.prev_state != STATE_RALLY or self.next_rally_swing is None:
            return
        if now >= self.next_rally_swing:
            self._request_swing(now)
            self.next_rally_swing += self.interval
            if self.next_rally_swing <= now:
                self.next_rally_swing = now + self.interval

    # -- motion emission ----------------------------------------------------
    def _emit_motion_datagram(self, sample: MotionSample, hand_code: int, now: float) -> None:
        # Record/store exactly the f32 values that go on the wire.
        sample = wire_roundtrip_sample(sample)
        self.last_samples.append(sample)
        if self.record_file is not None:
            self.record_writer.writerow([sample.time, hand_code, *sample[1:]])
            self.record_file.flush()
        # Oldest first, up to 4 (3 repeats + new).
        self._transmit(pack_motion(self.session, self._next_seq(), hand_code, self.last_samples), now)

    def _next_triggered_sample(self) -> Optional[MotionSample]:
        """The swing in progress, the start of a requested one, or the ready hold."""

        if self.swing_active:
            elapsed = (self.generator.sample_index - self.swing_start_index) * MOTION_DT
            if elapsed < self.generator.cycle_duration - 1e-9:
                return self.generator.next_sample(elapsed)
            self.swing_active = False
            self.completed_cycles += 1
            if not self.swing_pending and self.cycles is not None and self.completed_cycles >= self.cycles:
                self.finished = True
                return None
        if self.swing_pending:
            self.swing_pending = False
            self.swing_active = True
            self.swing_start_index = self.generator.sample_index
        return self.generator.next_sample(0.0)

    def _service_live_motion(self, now: float) -> None:
        # Without a trigger, --cycles counts the looping preset; idle has no cycle.
        triggered = self.swing_on_state and self.preset != "idle"
        last_index = None
        if self.cycles is not None and not self.swing_on_state and self.preset != "idle":
            last_index = max(1, int(round(self.cycles * self.generator.cycle_duration / MOTION_DT)))
        ticks = 0
        while now >= self.next_motion and ticks < 50:
            sample = self._next_triggered_sample() if triggered else self.generator.next_sample()
            if sample is None:
                return
            self._emit_motion_datagram(sample, self.generator.hand_code, now)
            ticks += 1
            self.next_motion += MOTION_DT
            if last_index is not None and self.generator.sample_index >= last_index:
                self.finished = True
                return
        if self.next_motion < now - 0.05:
            self.next_motion = now + MOTION_DT

    def _service_replay_motion(self, now: float) -> bool:
        """Returns True when the whole replay file has been sent."""

        if self.replay_index >= len(self.replay_samples):
            return True
        if self.replay_reset_timing:
            self.replay_start_wall = now
            self.replay_start_time = self.replay_samples[self.replay_index][0].time
            self.replay_next_due = now
            self.replay_reset_timing = False
        count = 0
        while self.replay_index < len(self.replay_samples) and now >= self.replay_next_due:
            sample, hand_code = self.replay_samples[self.replay_index]
            self._emit_motion_datagram(sample, hand_code, now)
            self.replay_index += 1
            count += 1
            if self.replay_index >= len(self.replay_samples):
                return True
            next_t = self.replay_samples[self.replay_index][0].time
            self.replay_next_due = self.replay_start_wall + (next_t - self.replay_start_time)
            if count > 10000:
                break
        return False

    # -- loop ---------------------------------------------------------------
    def _drain_socket(self) -> None:
        while not self.refused:
            try:
                data = self.sock.recv(4096)
            except OSError:  # nothing left to read, or nobody at the other end yet
                break
            if not data:
                continue
            self._handle_datagram(data, time.monotonic())

    def _next_timeout(self, now: float) -> float:
        candidates = [now + 0.01, self.deadline]
        if not self.welcomed:
            candidates.append(self.next_hello)
        else:
            candidates += [self.next_ping, self.next_motion, self.last_rx + self.link_timeout]
            if self.replay_samples is None:
                candidates += [b.next_send for b in self.pending_buttons]
                if self.next_rally_swing is not None:
                    candidates.append(self.next_rally_swing)
        if self.send_queue:
            candidates.append(self.send_queue[0][0])
        return max(0.0, min(candidates) - now)

    def _run_loop(self) -> None:
        clock = time.monotonic
        now = clock()
        self.deadline = now + self.run_seconds
        self.last_rx = now
        self.next_hello = now
        self.next_ping = now + PING_INTERVAL
        self.next_motion = now

        while True:
            now = clock()
            if self.stop_event is not None and self.stop_event.is_set():
                break
            if now >= self.deadline:
                break

            self._drain_socket()
            if self.refused:
                break

            now = clock()
            if self.welcomed and (now - self.last_rx) >= self.link_timeout:
                self._lose_link(now)
                now = clock()

            if not self.welcomed:
                if now >= self.next_hello:
                    self._transmit(pack_hello(0, self._next_seq(), self.code, self.name), now)
                    self.next_hello += HELLO_INTERVAL
                    if self.next_hello <= now:
                        self.next_hello = now + HELLO_INTERVAL
            else:
                while now >= self.next_ping:
                    self._transmit(pack_ping(self.session, self._next_seq(), now), now)
                    self.next_ping += PING_INTERVAL
                    if self.next_ping < now - 1.0:
                        self.next_ping = now + PING_INTERVAL

                self._service_buttons(now)
                if self.swing_on_state:
                    self._service_rally_swing(now)

                if self.replay_samples is not None:
                    if self._service_replay_motion(now):
                        break
                else:
                    self._service_live_motion(now)
                    if self.finished:
                        break

            self._flush_send_queue(now)

            timeout = self._next_timeout(clock())
            if timeout > 0.0:
                try:
                    select.select([self.sock], [], [], timeout)
                except (OSError, ValueError):
                    time.sleep(min(timeout, 0.005))
            else:
                # Yield a little if a deadline is already due but no socket event.
                time.sleep(0.0005)

    def _say_goodbye(self) -> None:
        now = time.monotonic()
        session = self.session if self.welcomed else 0
        for _ in range(3):
            self._transmit(pack_goodbye(session, self._next_seq()), now)
        grace_end = now + min(2.0, self.impairment.delay + self.impairment.jitter + 0.25)
        while self.send_queue and time.monotonic() <= grace_end:
            self._flush_send_queue(time.monotonic())
            if self.send_queue:
                time.sleep(0.002)
        self._flush_send_queue(time.monotonic())
        self.log("Goodbye sent")

    def run(self, stop_event: Optional[threading.Event] = None) -> int:
        self.stop_event = stop_event
        self._reset()

        if self.record_path is not None:
            self.record_file = open(self.record_path, "w", newline="", encoding="utf-8")
            self.record_writer = csv.writer(self.record_file)
            self.record_writer.writerow(CSV_HEADER)
            self.record_file.flush()

        sock: Optional[socket.socket] = None
        try:
            family, socktype, proto, _canon, sockaddr = socket.getaddrinfo(
                self.host, self.port, 0, socket.SOCK_DGRAM)[0]
            sock = socket.socket(family, socktype, proto)
            sock.connect(sockaddr)
            sock.setblocking(False)
            self.sock = sock
            self._run_loop()
            return 2 if self.refused else 0
        except KeyboardInterrupt:
            return 0
        finally:
            if self.sock is not None and not self.refused:
                self._say_goodbye()
            self.sock = None
            if sock is not None:
                sock.close()
            if self.record_file is not None:
                self.record_file.close()
                self.record_file = None


# ---------------------------------------------------------------------------
# Command line
# ---------------------------------------------------------------------------

def build_arg_parser() -> argparse.ArgumentParser:
    epilog = (
        "Presets: %s.\n"
        "Motion is 100 Hz; --duration sets one ready/backswing/forward/recovery cycle.\n"
        "CSV columns: %s"
        % (", ".join(PRESET_NAMES), ",".join(CSV_HEADER))
    )
    parser = argparse.ArgumentParser(
        prog="fake_paddle.py",
        description="Fake iPhone paddle speaking Paddle protocol v1 over UDP.",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=epilog,
    )
    parser.add_argument("--host", default="127.0.0.1", help="Mac address/host (default 127.0.0.1)")
    parser.add_argument("--port", type=int, default=5000, help="Mac UDP port, which the game picks and logs as 'phones can join on port N'")
    parser.add_argument("--code", type=int, default=0, help="4 digit pairing code, 0..9999")
    parser.add_argument("--name", default="FakePaddle", help="phone name (<=24 UTF-8 bytes)")
    parser.add_argument("--hand", default="right", help="right/0 or left/1 (default right)")
    parser.add_argument("--preset", choices=PRESET_NAMES, default=None,
                        help="motion preset (default idle; forehand_drive with --swing-on-state)")
    parser.add_argument("--peak-speed", type=float, default=None, metavar="MPS",
                        help="peak forward-swing wrist speed in m/s")
    parser.add_argument("--duration", type=float, default=None, metavar="SECONDS",
                        help="duration of one preset cycle (hold+backswing+forward+recovery)")
    parser.add_argument("--face-angle", type=float, default=None, metavar="DEG",
                        help="paddle face pitch in degrees at the ready pose")
    parser.add_argument("--loss", type=float, default=0.0, metavar="PERCENT",
                        help="outbound packet loss percent, 0..100")
    parser.add_argument("--jitter", type=float, default=0.0, metavar="MS",
                        help="extra random outbound delay, uniform 0..MS")
    parser.add_argument("--delay", type=float, default=0.0, metavar="MS",
                        help="fixed outbound delay in ms")
    parser.add_argument("--seed", type=int, default=None, help="seed for repeatable tremor/network trouble")
    parser.add_argument("--swing-on-state", action="store_true",
                        help="button+swing on State serve; swing every --interval during rally")
    parser.add_argument("--interval", type=float, default=1.5, metavar="SECONDS",
                        help="rally swing interval for --swing-on-state (default 1.5)")
    parser.add_argument("--record", metavar="FILE.csv", default=None,
                        help="write generated motion samples to CSV")
    parser.add_argument("--replay", metavar="FILE.csv", default=None,
                        help="send motion samples from a recorded CSV, then exit")
    parser.add_argument("--buttons", default="", metavar="LIST",
                        help="comma-separated buttons to press once after Welcome: main,recentre,pause")
    parser.add_argument("--run-seconds", type=float, default=None, metavar="SECONDS",
                        help="stop gracefully after this many seconds (default run until interrupted)")
    parser.add_argument("--cycles", type=int, default=None, metavar="N",
                        help="stop after N preset cycles (live motion) or N triggered swings")
    parser.add_argument("--link-timeout", type=float, default=LINK_TIMEOUT, metavar="SECONDS",
                        help="silence timeout before returning to Hello (default 3.0)")
    return parser


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = build_arg_parser()
    args = parser.parse_args(argv)

    preset = args.preset
    if preset is None:
        preset = "forehand_drive" if args.swing_on_state else "idle"

    try:
        parse_hand(args.hand)
    except ValueError as exc:
        parser.error(str(exc))

    if not (0 <= args.code <= 9999):
        parser.error("--code must be 0..9999")
    if not (1 <= args.port <= 65535):
        parser.error("--port must be 1..65535")
    if args.duration is not None and not (math.isfinite(args.duration) and args.duration > 0.0):
        parser.error("--duration must be positive")
    if args.peak_speed is not None and not (math.isfinite(args.peak_speed) and args.peak_speed > 0.0):
        parser.error("--peak-speed must be positive")
    if args.face_angle is not None and not math.isfinite(args.face_angle):
        parser.error("--face-angle must be finite")
    if not (0.0 <= args.loss <= 100.0):
        parser.error("--loss must be 0..100")
    if args.jitter < 0.0 or args.delay < 0.0:
        parser.error("--jitter and --delay must be non-negative")
    if not (math.isfinite(args.interval) and args.interval > 0.0):
        parser.error("--interval must be positive")
    if args.run_seconds is not None and not (math.isfinite(args.run_seconds) and args.run_seconds > 0.0):
        parser.error("--run-seconds must be positive")
    if args.cycles is not None and args.cycles < 1:
        parser.error("--cycles must be >= 1")
    if not (math.isfinite(args.link_timeout) and args.link_timeout > 0.0):
        parser.error("link-timeout must be positive")
    if not math.isfinite(args.jitter):
        parser.error("jitter must be >= 0 ms")
    if not math.isfinite(args.delay):
        parser.error("delay must be >= 0 ms")

    try:
        phone = FakePhone(
            host=args.host,
            port=args.port,
            code=args.code,
            name=args.name,
            hand=args.hand,
            preset=preset,
            peak_speed=args.peak_speed,
            duration=args.duration,
            face_angle=args.face_angle,
            seed=args.seed,
            loss=args.loss,
            jitter=args.jitter,
            delay=args.delay,
            swing_on_state=args.swing_on_state,
            interval=args.interval,
            record=args.record,
            replay=args.replay,
            run_seconds=args.run_seconds,
            cycles=args.cycles,
            buttons=args.buttons,
            link_timeout=args.link_timeout,
        )
    except (ValueError, OSError) as exc:
        parser.error(str(exc))

    stop_event = threading.Event()

    def _on_signal(signum, frame):  # noqa: ANN001
        stop_event.set()

    try:
        signal.signal(signal.SIGINT, _on_signal)
        signal.signal(signal.SIGTERM, _on_signal)
    except (ValueError, OSError):
        pass

    try:
        return phone.run(stop_event=stop_event)
    except OSError as exc:
        sys.stderr.write("fake_paddle: %s\n" % exc)
        return 1


if __name__ == "__main__":
    sys.exit(main())
