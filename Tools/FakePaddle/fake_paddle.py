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
from typing import Deque, Dict, List, Optional, Sequence, Set, Tuple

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
FEEDBACK_STRUCT = struct.Struct("<IB3xff")      # eventId, kind, reserved[3], strength, sharpness
STATE_STRUCT = struct.Struct("<BBBB")           # state, ownScore, otherScore, slot
BUTTON_ACK_STRUCT = struct.Struct("<I")         # eventId

# Protocol enumerations
BUTTON_MAIN = 1
BUTTON_RECENTRE = 2
BUTTON_PAUSE = 3

BUTTON_NAMES = {BUTTON_MAIN: "main", BUTTON_RECENTRE: "recentre", BUTTON_PAUSE: "pause"}
BUTTON_CODES = {"main": BUTTON_MAIN, "recentre": BUTTON_RECENTRE, "pause": BUTTON_PAUSE}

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
G0 = 9.80665

CSV_HEADER = [
    "time", "hand", "qx", "qy", "qz", "qw",
    "rot_x", "rot_y", "rot_z", "acc_x", "acc_y", "acc_z",
]


def _finite(value: float) -> bool:
    return isinstance(value, (int, float)) and math.isfinite(float(value))


def _check_u32(value: int, name: str) -> int:
    if isinstance(value, bool) or not isinstance(value, int):
        raise ValueError("%s must be an integer" % name)
    if not (0 <= value <= 0xFFFFFFFF):
        raise ValueError("%s out of u32 range: %r" % (name, value))
    return value


def _check_u8(value: int, name: str) -> int:
    if isinstance(value, bool) or not isinstance(value, int):
        raise ValueError("%s must be an integer" % name)
    if not (0 <= value <= 0xFF):
        raise ValueError("%s out of u8 range: %r" % (name, value))
    return value


def _check_finite(value: float, name: str) -> float:
    f = float(value)
    if not math.isfinite(f):
        raise ValueError("%s must be finite" % name)
    return f


def pack_header(msg_type: int, session: int, sequence: int) -> bytes:
    _check_u8(msg_type, "type")
    _check_u32(session, "session")
    _check_u32(sequence, "sequence")
    return HEADER_STRUCT.pack(MAGIC, VERSION, msg_type, session, sequence)


@dataclass(frozen=True)
class MotionSample:
    """One 48-byte motion sample; attitude is stored x y z w as on the wire."""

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

    @classmethod
    def from_quat_arrays(
        cls,
        time_s: float,
        q_wxyz: Tuple[float, float, float, float],
        omega_xyz: Tuple[float, float, float],
        acc_xyz: Tuple[float, float, float],
    ) -> "MotionSample":
        return cls(
            float(time_s),
            float(q_wxyz[1]), float(q_wxyz[2]), float(q_wxyz[3]), float(q_wxyz[0]),
            float(omega_xyz[0]), float(omega_xyz[1]), float(omega_xyz[2]),
            float(acc_xyz[0]), float(acc_xyz[1]), float(acc_xyz[2]),
        )

    def rot_xyz(self) -> Tuple[float, float, float]:
        return (self.rot_x, self.rot_y, self.rot_z)

    def acc_xyz(self) -> Tuple[float, float, float]:
        return (self.acc_x, self.acc_y, self.acc_z)


# ---- phone -> Mac packers -------------------------------------------------

def pack_hello(session: int, sequence: int, code: int, name: str) -> bytes:
    if isinstance(code, bool) or not isinstance(code, int) or not (0 <= code <= 9999):
        raise ValueError("code must be 0..9999")
    raw_name = name.encode("utf-8") if isinstance(name, str) else bytes(name)
    if len(raw_name) > 24:
        raise ValueError("name must be at most 24 UTF-8 bytes")
    return (
        pack_header(T_HELLO, session, sequence)
        + HELLO_FIXED_STRUCT.pack(code, len(raw_name))
        + raw_name
    )


def pack_sample(sample: MotionSample) -> bytes:
    values = (
        sample.time,
        sample.att_x, sample.att_y, sample.att_z, sample.att_w,
        sample.rot_x, sample.rot_y, sample.rot_z,
        sample.acc_x, sample.acc_y, sample.acc_z,
    )
    for v in values:
        if not _finite(v):
            raise ValueError("motion sample contains a non-finite value")
    return SAMPLE_STRUCT.pack(*values)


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
    if len(out) > MAX_DATAGRAM:
        raise ValueError("datagram exceeds 256 bytes")
    return bytes(out)


def pack_button(session: int, sequence: int, event_id: int, button: int) -> bytes:
    _check_u32(event_id, "eventId")
    if button not in (BUTTON_MAIN, BUTTON_RECENTRE, BUTTON_PAUSE):
        raise ValueError("button must be 1, 2 or 3")
    return pack_header(T_BUTTON, session, sequence) + BUTTON_STRUCT.pack(event_id, button)


def pack_ping(session: int, sequence: int, phone_time: float) -> bytes:
    return pack_header(T_PING, session, sequence) + PING_STRUCT.pack(_check_finite(phone_time, "phoneTime"))


def pack_goodbye(session: int, sequence: int) -> bytes:
    return pack_header(T_GOODBYE, session, sequence)


# ---- Mac -> phone packers (for tests / tiny servers) ----------------------

def pack_welcome(session: int, sequence: int, new_session: int, slot: int) -> bytes:
    _check_u32(new_session, "newSession")
    if slot not in (0, 1):
        raise ValueError("slot must be 0 or 1")
    return pack_header(T_WELCOME, session, sequence) + WELCOME_STRUCT.pack(new_session, slot)


def pack_refused(session: int, sequence: int, reason: int) -> bytes:
    _check_u8(reason, "reason")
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
    _check_u32(event_id, "eventId")
    _check_u8(kind, "kind")
    st = _check_finite(strength, "strength")
    sh = _check_finite(sharpness, "sharpness")
    return pack_header(T_FEEDBACK, session, sequence) + FEEDBACK_STRUCT.pack(event_id, kind, st, sh)


def pack_state(
    session: int,
    sequence: int,
    state: int,
    own_score: int,
    other_score: int,
    slot: int,
) -> bytes:
    for name, val in (("state", state), ("ownScore", own_score), ("otherScore", other_score), ("slot", slot)):
        _check_u8(val, name)
    return pack_header(T_STATE, session, sequence) + STATE_STRUCT.pack(state, own_score, other_score, slot)


def pack_button_ack(session: int, sequence: int, event_id: int) -> bytes:
    _check_u32(event_id, "eventId")
    return pack_header(T_BUTTON_ACK, session, sequence) + BUTTON_ACK_STRUCT.pack(event_id)


# ---- decoding / validation ------------------------------------------------

def decode_message(data: bytes) -> Optional[Dict[str, object]]:
    """Decode and structurally validate one datagram.

    Returns a dict with 'type', 'session', 'sequence', 'length' and payload
    fields, or None when the datagram must be dropped (bad magic, version,
    type, length, non-finite number, invalid UTF-8).
    """

    if not isinstance(data, (bytes, bytearray, memoryview)):
        return None
    if len(data) < HEADER_SIZE or len(data) > MAX_DATAGRAM:
        return None
    b = bytes(data)
    magic, version, mtype, session, sequence = HEADER_STRUCT.unpack_from(b, 0)
    if magic != MAGIC or version != VERSION:
        return None
    msg: Dict[str, object] = {
        "type": mtype,
        "session": session,
        "sequence": sequence,
        "length": len(b),
    }

    if mtype == T_HELLO:
        if len(b) < HEADER_SIZE + 3:
            return None
        code, name_len = HELLO_FIXED_STRUCT.unpack_from(b, HEADER_SIZE)
        if name_len > 24 or len(b) != HEADER_SIZE + 3 + name_len:
            return None
        try:
            name = b[HEADER_SIZE + 3: HEADER_SIZE + 3 + name_len].decode("utf-8")
        except UnicodeDecodeError:
            return None
        msg.update(code=code, name_length=name_len, name=name)
        return msg

    if mtype == T_MOTION:
        if len(b) < HEADER_SIZE + 4:
            return None
        count, hand, reserved = MOTION_PREFIX_STRUCT.unpack_from(b, HEADER_SIZE)
        if not (1 <= count <= 4):
            return None
        if len(b) != HEADER_SIZE + 4 + SAMPLE_SIZE * count:
            return None
        samples: List[MotionSample] = []
        off = HEADER_SIZE + 4
        for _ in range(count):
            vals = SAMPLE_STRUCT.unpack_from(b, off)
            if not all(math.isfinite(v) for v in vals):
                return None
            samples.append(MotionSample(*vals))
            off += SAMPLE_SIZE
        msg.update(count=count, hand=hand, reserved=reserved, samples=samples)
        return msg

    if mtype == T_BUTTON:
        if len(b) != HEADER_SIZE + 5:
            return None
        event_id, button = BUTTON_STRUCT.unpack_from(b, HEADER_SIZE)
        msg.update(event_id=event_id, button=button)
        return msg

    if mtype == T_PING:
        if len(b) != HEADER_SIZE + 8:
            return None
        (phone_time,) = PING_STRUCT.unpack_from(b, HEADER_SIZE)
        if not math.isfinite(phone_time):
            return None
        msg.update(phone_time=phone_time)
        return msg

    if mtype == T_GOODBYE:
        if len(b) != HEADER_SIZE:
            return None
        return msg

    if mtype == T_WELCOME:
        if len(b) != HEADER_SIZE + 5:
            return None
        new_session, slot = WELCOME_STRUCT.unpack_from(b, HEADER_SIZE)
        msg.update(new_session=new_session, slot=slot)
        return msg

    if mtype == T_REFUSED:
        if len(b) != HEADER_SIZE + 1:
            return None
        (reason,) = REFUSED_STRUCT.unpack_from(b, HEADER_SIZE)
        msg.update(reason=reason)
        return msg

    if mtype == T_PONG:
        if len(b) != HEADER_SIZE + 16:
            return None
        phone_time, mac_time = PONG_STRUCT.unpack_from(b, HEADER_SIZE)
        if not (math.isfinite(phone_time) and math.isfinite(mac_time)):
            return None
        msg.update(phone_time=phone_time, mac_time=mac_time)
        return msg

    if mtype == T_FEEDBACK:
        if len(b) != HEADER_SIZE + 16:
            return None
        event_id, kind, strength, sharpness = FEEDBACK_STRUCT.unpack_from(b, HEADER_SIZE)
        if not (math.isfinite(strength) and math.isfinite(sharpness)):
            return None
        msg.update(
            event_id=event_id,
            kind=kind,
            reserved=bytes(b[HEADER_SIZE + 5: HEADER_SIZE + 8]),
            strength=strength,
            sharpness=sharpness,
        )
        return msg

    if mtype == T_STATE:
        if len(b) != HEADER_SIZE + 4:
            return None
        state, own_score, other_score, slot = STATE_STRUCT.unpack_from(b, HEADER_SIZE)
        msg.update(state=state, own_score=own_score, other_score=other_score, slot=slot)
        return msg

    if mtype == T_BUTTON_ACK:
        if len(b) != HEADER_SIZE + 4:
            return None
        (event_id,) = BUTTON_ACK_STRUCT.unpack_from(b, HEADER_SIZE)
        msg.update(event_id=event_id)
        return msg

    return None


# ---------------------------------------------------------------------------
# Quaternion math.  Internally q = (w, x, y, z); wire attitude is x, y, z, w.
# q maps device-frame vectors into the reference frame: v_ref = R(q) v_dev.
# ---------------------------------------------------------------------------

def q_identity() -> Tuple[float, float, float, float]:
    return (1.0, 0.0, 0.0, 0.0)


def q_mul(a: Tuple[float, ...], b: Tuple[float, ...]) -> Tuple[float, float, float, float]:
    aw, ax, ay, az = a
    bw, bx, by, bz = b
    return (
        aw * bw - ax * bx - ay * by - az * bz,
        aw * bx + ax * bw + ay * bz - az * by,
        aw * by - ax * bz + ay * bw + az * bx,
        aw * bz + ax * by - ay * bx + az * bw,
    )


def q_conj(q: Tuple[float, float, float, float]) -> Tuple[float, float, float, float]:
    return (q[0], -q[1], -q[2], -q[3])


def q_dot(a: Tuple[float, ...], b: Tuple[float, ...]) -> float:
    return sum(x * y for x, y in zip(a, b))


def q_normalize(q: Tuple[float, float, float, float]) -> Tuple[float, float, float, float]:
    n = math.sqrt(q_dot(q, q))
    if n == 0.0 or not math.isfinite(n):
        return q_identity()
    return (q[0] / n, q[1] / n, q[2] / n, q[3] / n)


def q_from_axis_angle(axis: Tuple[float, float, float], angle: float) -> Tuple[float, float, float, float]:
    ax, ay, az = axis
    n = math.sqrt(ax * ax + ay * ay + az * az)
    if n == 0.0:
        return q_identity()
    half = 0.5 * angle
    s = math.sin(half) / n
    return (math.cos(half), ax * s, ay * s, az * s)


def quat_exp(rotvec: Tuple[float, float, float]) -> Tuple[float, float, float, float]:
    """Quaternion exponential of a rotation vector (radians)."""

    x, y, z = rotvec
    angle = math.sqrt(x * x + y * y + z * z)
    if angle < 1e-12:
        return q_normalize((1.0, 0.5 * x, 0.5 * y, 0.5 * z))
    half = 0.5 * angle
    s = math.sin(half) / angle
    return (math.cos(half), x * s, y * s, z * s)


def quat_log(q: Tuple[float, float, float, float]) -> Tuple[float, float, float]:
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


def q_rotate(q: Tuple[float, float, float, float], v: Tuple[float, float, float]) -> Tuple[float, float, float]:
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


def q_rotate_inv(q: Tuple[float, float, float, float], v: Tuple[float, float, float]) -> Tuple[float, float, float]:
    return q_rotate(q_conj(q), v)


def q_angle_between(a: Tuple[float, float, float, float], b: Tuple[float, float, float, float]) -> float:
    """Angle in radians between two orientations, ignoring quaternion sign."""

    an = q_normalize(a)
    bn = q_normalize(b)
    d = abs(q_dot(an, bn))
    d = min(1.0, max(0.0, d))
    return 2.0 * math.acos(d)


# Ready attitude: phone upright, screen facing the player, top up.
# It maps device z (out of screen) to reference -y and device y to reference +z.
Q_BASE = q_from_axis_angle((1.0, 0.0, 0.0), math.pi / 2.0)


def quat_from_angles(yaw: float, pitch: float, roll: float) -> Tuple[float, float, float, float]:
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


def _v_add(a: Tuple[float, float, float], b: Tuple[float, float, float]) -> Tuple[float, float, float]:
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def _v_scale(a: Tuple[float, float, float], k: float) -> Tuple[float, float, float]:
    return (a[0] * k, a[1] * k, a[2] * k)


def _v_norm(a: Tuple[float, float, float]) -> float:
    return math.sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2])


def _v_lerp(a: Tuple[float, float, float], b: Tuple[float, float, float], s: float) -> Tuple[float, float, float]:
    return (
        a[0] + (b[0] - a[0]) * s,
        a[1] + (b[1] - a[1]) * s,
        a[2] + (b[2] - a[2]) * s,
    )


# Reference frame: x right, y forward (toward net), z up.  Metres.
P0_RIGHT = (0.28, 0.30, 0.95)


@dataclass(frozen=True)
class PresetConfig:
    name: str
    duration: float
    peak_speed: float
    face_angle: float  # degrees
    # fractions of the cycle: ready hold, backswing, forward swing, recovery
    phases: Tuple[float, float, float, float]
    # key position offsets (metres) relative to the ready position (right hand)
    back_offset: Tuple[float, float, float]
    forward_vec: Tuple[float, float, float]  # backswing top -> follow-through
    curve: Tuple[float, float, float]        # orthogonal arc added to forward swing
    # Wrist rotation keys as rotation vectors in device-frame axes (degrees):
    # ready -> backswing top, and backswing top -> follow-through.
    # The recovery uses the single shortest rotation from the follow-through
    # back to the ready attitude.
    back_rot: Tuple[float, float, float]
    swing_rot: Tuple[float, float, float]


_ZERO3 = (0.0, 0.0, 0.0)

PRESET_CONFIGS: Dict[str, PresetConfig] = {
    "idle": PresetConfig(
        "idle", 1.0, 0.0, 0.0,
        (1.0, 0.0, 0.0, 0.0),
        _ZERO3, _ZERO3, _ZERO3, _ZERO3, _ZERO3,
    ),
    "forehand_drive": PresetConfig(
        "forehand_drive", 1.10, 4.5, 8.0,
        (0.22, 0.20, 0.28, 0.30),
        (0.10, -0.24, -0.04),
        (-0.22, 0.72, 0.22),
        (0.0, 0.0, 0.05),
        (5.4, -9.0, 2.7),
        (-10.8, 17.1, -6.3),
    ),
    "forehand_loop": PresetConfig(
        "forehand_loop", 1.20, 5.0, 20.0,
        (0.20, 0.20, 0.28, 0.32),
        (0.12, -0.28, -0.16),
        (-0.24, 0.66, 0.42),
        (0.02, 0.0, 0.08),
        (8.1, -10.8, 5.4),
        (-10.8, 18.0, -14.4),
    ),
    "backhand_drive": PresetConfig(
        "backhand_drive", 1.15, 4.2, 5.0,
        (0.22, 0.20, 0.28, 0.30),
        (-0.20, -0.20, 0.0),
        (0.26, 0.68, 0.20),
        (0.0, 0.0, 0.05),
        (4.5, 9.0, -3.6),
        (-9.9, -16.2, 9.0),
    ),
    "push": PresetConfig(
        "push", 1.00, 2.2, 15.0,
        (0.26, 0.20, 0.26, 0.28),
        (0.05, -0.16, 0.03),
        (-0.03, 0.34, 0.04),
        (0.0, 0.0, 0.02),
        (4.5, -3.6, 1.8),
        (-3.6, 7.2, -3.6),
    ),
    "serve": PresetConfig(
        "serve", 1.40, 6.0, 10.0,
        (0.24, 0.22, 0.26, 0.28),
        (0.04, -0.14, -0.26),
        (-0.06, 0.20, 0.85),
        (0.0, 0.04, 0.03),
        (13.5, -4.5, 4.5),
        (-24.3, 7.2, -8.1),
    ),
    "wild_overhit": PresetConfig(
        "wild_overhit", 1.00, 9.0, 32.0,
        (0.16, 0.20, 0.30, 0.34),
        (0.22, -0.38, -0.06),
        (-0.34, 0.72, 0.38),
        (0.05, 0.0, 0.10),
        (7.2, -8.1, 3.6),
        (-15.3, 17.1, -12.6),
    ),
}

PRESET_NAMES = list(PRESET_CONFIGS.keys())


class PresetMotion:
    """Ready hold -> backswing -> forward swing -> recovery cycle.

    All phase transitions use the quintic smootherstep, which has zero first
    and second derivatives at every phase boundary, so position, velocity,
    acceleration, orientation and angular velocity are continuous (C2).
    """

    def __init__(self, cfg: PresetConfig, duration: float, peak_speed: float, face_angle_deg: float):
        if not (_finite(duration) and duration > 0.0):
            raise ValueError("duration must be a positive finite number")
        if not (_finite(peak_speed) and peak_speed > 0.0):
            raise ValueError("peak speed must be a positive finite number")
        if not _finite(face_angle_deg):
            raise ValueError("face angle must be finite")
        self.T = float(duration)
        self.face_angle_deg = float(face_angle_deg)

        ready_f, back_f, fwd_f, rec_f = cfg.phases
        total_f = ready_f + back_f + fwd_f + rec_f
        if total_f <= 0.0 or min(ready_f, back_f, fwd_f, rec_f) < 0.0:
            raise ValueError("invalid phase fractions")
        # normalise fractions just in case
        ready_f, back_f, fwd_f, rec_f = (v / total_f for v in (ready_f, back_f, fwd_f, rec_f))
        self.t_ready = ready_f * self.T
        self.t_back = self.t_ready + back_f * self.T
        self.t_fwd = self.t_back + fwd_f * self.T
        self.t_back_dur = self.t_back - self.t_ready
        self.t_fwd_dur = self.t_fwd - self.t_back
        self.t_rec_dur = self.T - self.t_fwd
        if min(self.t_back_dur, self.t_fwd_dur, self.t_rec_dur) <= 0.0:
            raise ValueError("every preset needs a backswing, forward swing and recovery")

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
            speed = sd * _v_norm(vec)
            if speed > max_unscaled:
                max_unscaled = speed
        if max_unscaled <= 0.0:
            raise ValueError("preset has no forward swing motion")
        k = float(peak_speed) / max_unscaled
        self.d = _v_scale(d, k)
        self.b = _v_scale(b, k)
        self.p2 = _v_add(self.p1, self.d)

        # Attitude path.  q_ready includes the face-angle pitch about ref x.
        # Each motion phase rotates about one fixed body axis by a smooth
        # angle (smootherstep): q = q_start * exp(vec * s(u)).
        # That keeps device-frame angular velocity along a fixed axis during
        # each phase (zero at phase boundaries), so integrating the sampled
        # rates reproduces the attitude very accurately.
        self.q_ready = quat_from_angles(0.0, math.radians(self.face_angle_deg), 0.0)
        self.back_vec = tuple(math.radians(a) for a in cfg.back_rot)
        self.swing_vec = tuple(math.radians(a) for a in cfg.swing_rot)
        self.q_back = q_mul(self.q_ready, quat_exp(self.back_vec))
        self.q_fwd = q_mul(self.q_back, quat_exp(self.swing_vec))
        # Recovery vector in the follow-through body frame back to ready.
        self.rec_vec = quat_log(q_mul(q_conj(self.q_fwd), self.q_ready))

    def position(self, t: float) -> Tuple[float, float, float]:
        if t <= 0.0 or t >= self.T:
            return self.p0
        if t < self.t_ready:
            return self.p0
        if t < self.t_back:
            s = smootherstep((t - self.t_ready) / self.t_back_dur)
            return _v_lerp(self.p0, self.p1, s)
        if t < self.t_fwd:
            s = smootherstep((t - self.t_back) / self.t_fwd_dur)
            bump = math.sin(math.pi * s) ** 2
            return (
                self.p1[0] + self.d[0] * s + self.b[0] * bump,
                self.p1[1] + self.d[1] * s + self.b[1] * bump,
                self.p1[2] + self.d[2] * s + self.b[2] * bump,
            )
        s = smootherstep((t - self.t_fwd) / self.t_rec_dur)
        return _v_lerp(self.p2, self.p0, s)

    def quaternion(self, t: float) -> Tuple[float, float, float, float]:
        """Attitude quaternion (w, x, y, z) at cycle phase time t."""

        if t <= 0.0 or t >= self.T:
            return self.q_ready
        if t < self.t_ready:
            return self.q_ready
        if t < self.t_back:
            s = smootherstep((t - self.t_ready) / self.t_back_dur)
            return q_mul(self.q_ready, quat_exp(_v_scale(self.back_vec, s)))
        if t < self.t_fwd:
            s = smootherstep((t - self.t_back) / self.t_fwd_dur)
            return q_mul(self.q_back, quat_exp(_v_scale(self.swing_vec, s)))
        s = smootherstep((t - self.t_fwd) / self.t_rec_dur)
        return q_mul(self.q_fwd, quat_exp(_v_scale(self.rec_vec, s)))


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
    ) -> Tuple[Tuple[Tuple[float, float, float], ...], float]:
        comps: List[Tuple[float, float, float]] = []
        total = 0.0
        for _ in range(n):
            a = rng.uniform(0.4, 1.0)
            f = rng.uniform(fmin, fmax)
            ph = rng.uniform(0.0, 2.0 * math.pi)
            comps.append((a, f, ph))
            total += a
        scale = amplitude / total if total > 0.0 else 0.0
        scaled = tuple((a * scale, f, ph) for a, f, ph in comps)
        offset = sum(a * math.sin(ph) for a, f, ph in scaled)
        return scaled, offset

    @staticmethod
    def _eval(channel: Tuple[Tuple[Tuple[float, float, float], ...], float], t: float) -> float:
        comps, offset = channel
        return sum(a * math.sin(2.0 * math.pi * f * t + ph) for a, f, ph in comps) - offset

    def position(self, t: float) -> Tuple[float, float, float]:
        return (
            self._eval(self.pos_channels[0], t),
            self._eval(self.pos_channels[1], t),
            self._eval(self.pos_channels[2], t),
        )

    def angles(self, t: float) -> Tuple[float, float, float]:
        return (
            self._eval(self.ang_channels[0], t),
            self._eval(self.ang_channels[1], t),
            self._eval(self.ang_channels[2], t),
        )


def parse_button(value) -> int:
    """A button from its name or its number, as an int or as text."""

    if isinstance(value, str):
        key = value.strip().lower()
        if key in BUTTON_CODES:
            return BUTTON_CODES[key]
        if key.isdigit() and int(key) in BUTTON_NAMES:
            return int(key)
    elif value in BUTTON_NAMES:
        return int(value)
    raise ValueError("unknown button %r" % (value,))


def parse_hand(value) -> int:
    if isinstance(value, str):
        v = value.strip().lower()
        if v in ("right", "r", "0"):
            return 0
        if v in ("left", "l", "1"):
            return 1
        raise ValueError("hand must be right/0 or left/1")
    if value in (0, 1) and not isinstance(value, bool):
        return int(value)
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
        hand="right",
        peak_speed: Optional[float] = None,
        duration: Optional[float] = None,
        face_angle: Optional[float] = None,
        seed: Optional[int] = 0,
        start_time: float = 1000.0,
    ):
        if preset not in PRESET_CONFIGS:
            raise ValueError("unknown preset %r" % (preset,))
        self.preset = preset
        self.hand_code = parse_hand(hand)
        self.hand = "left" if self.hand_code == 1 else "right"
        cfg = PRESET_CONFIGS[preset]
        self.start_time = float(start_time)
        self.dt = MOTION_DT
        self.sample_index = 0

        self.duration = float(duration) if duration is not None else float(cfg.duration)
        self.peak_speed = float(peak_speed) if peak_speed is not None else float(cfg.peak_speed)
        self.face_angle_deg = float(face_angle) if face_angle is not None else float(cfg.face_angle)

        if preset == "idle":
            self.cycle_duration = 1.0
            self.tremor = HandTremor(random.Random(seed))
            self.motion: Optional[PresetMotion] = None
        else:
            self.tremor = None
            self.motion = PresetMotion(cfg, self.duration, self.peak_speed, self.face_angle_deg)
            self.cycle_duration = float(self.duration)

    # -- pose evaluation ----------------------------------------------------
    def pose(
        self, phase_t: float, tremor_t: Optional[float] = None
    ) -> Tuple[Tuple[float, float, float], Tuple[float, float, float, float]]:
        """Return (position in reference frame, quaternion wxyz) at phase_t."""

        if tremor_t is None:
            tremor_t = phase_t
        if self.preset == "idle":
            assert self.tremor is not None
            tp = self.tremor.position(tremor_t)
            yaw, pitch, roll = self.tremor.angles(tremor_t)
            p = (P0_RIGHT[0] + tp[0], P0_RIGHT[1] + tp[1], P0_RIGHT[2] + tp[2])
            q = quat_from_angles(yaw, pitch + math.radians(self.face_angle_deg), roll)
        else:
            assert self.motion is not None
            p = self.motion.position(phase_t)
            q = self.motion.quaternion(phase_t)

        if self.hand_code == 1:
            # Mirror through the reference yz plane: x -> -x and, for a
            # quaternion, (w, x, y, z) -> (w, x, -y, -z).
            p = (-p[0], p[1], p[2])
            q = (q[0], q[1], -q[2], -q[3])
        return p, q

    def _make_sample(self, phase_t: float, timestamp: float, tremor_t: float) -> MotionSample:
        hq = 1e-5
        ha = 1e-4
        p, q = self.pose(phase_t, tremor_t)
        _, q_plus = self.pose(phase_t + hq, tremor_t + hq)
        _, q_minus = self.pose(phase_t - hq, tremor_t - hq)
        if q_dot(q, q_plus) < 0.0:
            q_plus = tuple(-c for c in q_plus)
        if q_dot(q, q_minus) < 0.0:
            q_minus = tuple(-c for c in q_minus)
        qd = tuple((q_plus[i] - q_minus[i]) / (2.0 * hq) for i in range(4))
        # q_dot = 0.5 * q * (0, omega_body)  =>  omega_body = 2 * vec(q^-1 q_dot)
        wq = q_mul(q_conj(q), qd)
        omega_true = (2.0 * wq[1], 2.0 * wq[2], 2.0 * wq[3])

        # Exact body-frame rotation increment to the next 100 Hz sample.
        # Averaging the instantaneous derivative with that forward increment
        # (a half-sample lead) keeps the reported rate centred for integration:
        # either left-endpoint or midpoint quaternion integration reproduces
        # the attitude well inside 0.5 degrees.
        _, q_next = self.pose(phase_t + self.dt, tremor_t + self.dt)
        if q_dot(q, q_next) < 0.0:
            q_next = tuple(-c for c in q_next)
        delta = quat_log(q_mul(q_conj(q), q_next))
        omega_fd = (delta[0] / self.dt, delta[1] / self.dt, delta[2] / self.dt)
        omega = (
            0.5 * (omega_true[0] + omega_fd[0]),
            0.5 * (omega_true[1] + omega_fd[1]),
            0.5 * (omega_true[2] + omega_fd[2]),
        )

        p_plus, _ = self.pose(phase_t + ha, tremor_t + ha)
        p_minus, _ = self.pose(phase_t - ha, tremor_t - ha)
        acc_ref = (
            (p_plus[0] - 2.0 * p[0] + p_minus[0]) / (ha * ha) / G0,
            (p_plus[1] - 2.0 * p[1] + p_minus[1]) / (ha * ha) / G0,
            (p_plus[2] - 2.0 * p[2] + p_minus[2]) / (ha * ha) / G0,
        )
        # Match the sign of raw CMDeviceMotion samples in the recorded phone sessions.
        acc_dev = tuple(-v for v in q_rotate_inv(q, acc_ref))
        return MotionSample.from_quat_arrays(timestamp, q, omega, acc_dev)

    # -- sampling -----------------------------------------------------------
    def next_sample(self, mode: str = "loop", phase_t: float = 0.0) -> MotionSample:
        """Emit the next sample and advance the 100 Hz sample clock.

        mode='loop'  : cycle continuously (preset phase = t_rel % T)
        mode='hold'  : hold ready pose (idle keeps its tremor)
        mode='fixed' : evaluate the preset at the given phase_t (or idle at t_rel)
        """

        i = self.sample_index
        t_rel = i * self.dt
        ts = self.start_time + t_rel
        if self.preset == "idle":
            sample = self._make_sample(t_rel, ts, t_rel)
        elif mode == "loop":
            phase = math.fmod(t_rel, self.cycle_duration)
            if phase < 0.0:
                phase += self.cycle_duration
            if phase < 1e-9 or self.cycle_duration - phase < 1e-9:
                phase = 0.0
            sample = self._make_sample(phase, ts, t_rel)
        elif mode == "hold":
            sample = self._make_sample(0.0, ts, t_rel)
        elif mode == "fixed":
            sample = self._make_sample(float(phase_t), ts, t_rel)
        else:
            raise ValueError("unknown sampling mode %r" % (mode,))
        self.sample_index += 1
        return sample


# ---------------------------------------------------------------------------
# CSV record / replay helpers
# ---------------------------------------------------------------------------

def write_csv_header(handle) -> None:
    writer = csv.writer(handle)
    writer.writerow(CSV_HEADER)
    handle.flush()


def write_csv_sample(writer, sample: MotionSample, hand_code: int) -> None:
    writer.writerow([
        repr(float(sample.time)),
        int(hand_code),
        repr(float(sample.att_x)), repr(float(sample.att_y)),
        repr(float(sample.att_z)), repr(float(sample.att_w)),
        repr(float(sample.rot_x)), repr(float(sample.rot_y)), repr(float(sample.rot_z)),
        repr(float(sample.acc_x)), repr(float(sample.acc_y)), repr(float(sample.acc_z)),
    ])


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
            sample = MotionSample(*vals)
            rows.append((sample, hand))
    return rows


# ---------------------------------------------------------------------------
# Network simulation and protocol state machine
# ---------------------------------------------------------------------------

class Impairment:
    """Seeded outbound packet loss / delay / jitter simulator."""

    def __init__(self, loss: float = 0.0, jitter_ms: float = 0.0, delay_ms: float = 0.0, seed: Optional[int] = None):
        if not (_finite(loss) and 0.0 <= float(loss) <= 100.0):
            raise ValueError("loss must be 0..100 percent")
        if not (_finite(jitter_ms) and float(jitter_ms) >= 0.0):
            raise ValueError("jitter must be >= 0 ms")
        if not (_finite(delay_ms) and float(delay_ms) >= 0.0):
            raise ValueError("delay must be >= 0 ms")
        self.loss = float(loss) / 100.0
        self.jitter = float(jitter_ms) / 1000.0
        self.delay = float(delay_ms) / 1000.0
        self.rng = random.Random(seed)
        self.considered = 0
        self.dropped = 0

    def schedule(self, now: float, data: bytes) -> Optional[Tuple[float, bytes]]:
        """Return (send_at, data), or None if the packet is dropped."""

        self.considered += 1
        if self.loss > 0.0:
            if self.rng.random() < self.loss:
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
    sends_done: int = 0


def truncate_utf8(text: str, max_bytes: int = 24) -> str:
    raw = text.encode("utf-8")
    if len(raw) <= max_bytes:
        return text
    return raw[:max_bytes].decode("utf-8", "ignore")


class FakePhone:
    """The fake iPhone protocol state machine over one UDP socket."""

    def __init__(
        self,
        host: str,
        port: int,
        code: int = 0,
        name: str = "FakePaddle",
        hand="right",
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
        buttons: Optional[Sequence] = None,
        link_timeout: float = LINK_TIMEOUT,
        out=None,
    ):
        if isinstance(code, bool) or not isinstance(code, int) or not (0 <= code <= 9999):
            raise ValueError("code must be 0..9999")
        if not (1 <= int(port) <= 65535):
            raise ValueError("port must be 1..65535")
        if not (_finite(interval) and float(interval) > 0.0):
            raise ValueError("interval must be a positive number of seconds")
        if run_seconds is not None and not (_finite(run_seconds) and float(run_seconds) > 0.0):
            raise ValueError("run-seconds must be positive")
        if cycles is not None and (isinstance(cycles, bool) or not isinstance(cycles, int) or cycles < 1):
            raise ValueError("cycles must be a positive integer")
        if not (_finite(link_timeout) and float(link_timeout) > 0.0):
            raise ValueError("link-timeout must be positive")

        self.host = host
        self.port = int(port)
        self.code = int(code)
        self.name = truncate_utf8(str(name), 24)
        self.hand_code = parse_hand(hand)
        self.preset = preset
        if preset not in PRESET_CONFIGS:
            raise ValueError("unknown preset %r" % (preset,))
        self.generator = MotionGenerator(
            preset=preset,
            hand=self.hand_code,
            peak_speed=peak_speed,
            duration=duration,
            face_angle=face_angle,
            seed=seed,
            start_time=1000.0,
        )
        self.impairment = Impairment(loss=loss, jitter_ms=jitter, delay_ms=delay, seed=seed)
        self.swing_on_state = bool(swing_on_state)
        self.interval = float(interval)
        self.record_path = record
        self.replay_samples: Optional[List[Tuple[MotionSample, int]]] = (
            load_csv_samples(replay) if replay else None
        )
        self.run_seconds = float(run_seconds) if run_seconds is not None else None
        self.cycles = cycles
        self.link_timeout = float(link_timeout)
        self.out = out if out is not None else sys.stdout
        if isinstance(buttons, str):
            buttons = [part for part in buttons.split(",") if part.strip()]
        self.cli_buttons = [parse_button(item) for item in buttons or ()]

        self.sock: Optional[socket.socket] = None
        self.stop_event: Optional[threading.Event] = None
        self.record_file = None
        self.record_writer = None
        self._reset()

    def _reset(self) -> None:
        """Everything a run changes, as it is before the first Hello."""

        self.exit_code = 0
        self.refused = False
        self.shutdown_done = False
        self.finished = False
        self.stop_requested = False

        self.tx_sequence = 0
        self.session = 0
        self.slot: Optional[int] = None
        self.welcomed = False
        self.last_rx = 0.0
        self.next_hello = 0.0
        self.next_ping = 0.0
        self.next_motion = 0.0
        self.send_queue: List[Tuple[float, int, bytes]] = []
        self.queue_counter = 0
        self.next_button_event_id = 1
        self.seen_feedback: Set[int] = set()
        self.feedback_order: Deque[int] = deque()
        self.feedback_session: Optional[int] = None
        self.swing_start_index = 0
        self.completed_cycles = 0
        self.swing_requests = 0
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
        if scheduled is None:
            return
        send_at, data = scheduled
        heapq.heappush(self.send_queue, (send_at, self.queue_counter, data))
        self.queue_counter += 1

    def _flush_send_queue(self, now: float) -> None:
        if self.sock is None:
            return
        while self.send_queue and self.send_queue[0][0] <= now:
            _, _, data = heapq.heappop(self.send_queue)
            try:
                self.sock.send(data)
            except (BlockingIOError, InterruptedError):
                # Re-queue very briefly; localhost UDP should not hit this.
                heapq.heappush(self.send_queue, (now + 0.0005, self.queue_counter, data))
                self.queue_counter += 1
                break
            except OSError:
                pass

    # -- phone -> Mac message senders --------------------------------------
    def _send_hello(self, now: float) -> None:
        packet = pack_hello(0, self._next_seq(), self.code, self.name)
        self._transmit(packet, now)

    def _send_ping(self, now: float) -> None:
        if not self.welcomed:
            return
        packet = pack_ping(self.session, self._next_seq(), now)
        self._transmit(packet, now)

    def _send_button_packet(self, pending: PendingButton, now: float) -> None:
        if not self.welcomed:
            return
        packet = pack_button(self.session, self._next_seq(), pending.event_id, pending.button_code)
        self._transmit(packet, now)

    def press_button(self, button, now: Optional[float] = None) -> int:
        """Queue a button press with retry every 50 ms until ButtonAck (max 1 s)."""

        if now is None:
            now = time.monotonic()
        code = parse_button(button)
        event_id = self.next_button_event_id
        self.next_button_event_id += 1
        name = BUTTON_NAMES[code]
        self.button_names[event_id] = name
        pending = PendingButton(
            event_id=event_id,
            button_code=code,
            started=now,
            next_send=now,
            sends_done=0,
        )
        self.pending_buttons.append(pending)
        if self.welcomed:
            # Send the first copy right away; the service loop handles retries.
            self._send_button_packet(pending, now)
            pending.sends_done = 1
            pending.next_send = now + BUTTON_INTERVAL
        return event_id

    def _service_buttons(self, now: float) -> None:
        if not self.welcomed:
            return
        remaining: List[PendingButton] = []
        for pending in self.pending_buttons:
            while pending.sends_done < BUTTON_MAX_SENDS and now >= pending.next_send - 1e-9:
                self._send_button_packet(pending, now)
                pending.sends_done += 1
                pending.next_send = pending.started + pending.sends_done * BUTTON_INTERVAL
            if pending.sends_done < BUTTON_MAX_SENDS:
                remaining.append(pending)
        self.pending_buttons = remaining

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
            if msg["session"] == 0 or (self.welcomed and msg["session"] == self.session):
                self._handle_refused(msg, now)
            return
        # Everything else needs an established matching session.
        if not self.welcomed or msg["session"] != self.session:
            return
        self.last_rx = now
        if mtype == T_PONG:
            self._handle_pong(msg, now)
        elif mtype == T_FEEDBACK:
            self._handle_feedback(msg, now)
        elif mtype == T_STATE:
            self._handle_state(msg, now)
        elif mtype == T_BUTTON_ACK:
            self._handle_button_ack(msg, now)
        # Unknown / phone-to-Mac message types are ignored (decode already
        # rejects types outside the protocol).

    def _handle_welcome(self, msg: Dict[str, object], now: float) -> None:
        new_session = int(msg["new_session"])  # type: ignore[arg-type]
        slot = int(msg["slot"])  # type: ignore[arg-type]
        header_session = int(msg["session"])  # type: ignore[arg-type]
        # Before welcome the header session is 0; after welcome it is the
        # assigned session.  Accept either 0 or newSession on Welcome itself.
        if header_session not in (0, new_session):
            return
        if self.welcomed and new_session != self.session:
            return
        self.last_rx = now
        new_connection = (not self.welcomed) or new_session != self.session
        if not new_connection:
            return
        self.session = new_session
        self.slot = slot
        self.welcomed = True
        self._forget_link()
        self.next_ping = now + PING_INTERVAL
        self.next_motion = now
        self.log("Welcome session=%d slot=%d" % (new_session, slot))
        if self.cli_buttons:
            codes = list(self.cli_buttons)
            self.cli_buttons = []
            for code in codes:
                self.press_button(code, now)

    def _handle_refused(self, msg: Dict[str, object], now: float) -> None:
        reason = int(msg["reason"])  # type: ignore[arg-type]
        name = REFUSED_REASONS.get(reason, "unknown")
        self.refused = True
        self.exit_code = 2
        self.stop_requested = True
        self.log("Refused reason=%s code=%d" % (name, reason))

    def _handle_pong(self, msg: Dict[str, object], now: float) -> None:
        phone_time = float(msg["phone_time"])  # type: ignore[arg-type]
        mac_time = float(msg["mac_time"])      # type: ignore[arg-type]
        rtt_ms = (now - phone_time) * 1000.0
        self.log("Pong phoneTime=%.6f macTime=%.6f rttMs=%.3f" % (phone_time, mac_time, rtt_ms))

    def _handle_feedback(self, msg: Dict[str, object], now: float) -> None:
        if self.feedback_session != self.session:
            self.feedback_session = self.session
            self.seen_feedback.clear()
            self.feedback_order.clear()
        event_id = int(msg["event_id"])  # type: ignore[arg-type]
        if event_id in self.seen_feedback:
            return
        self.seen_feedback.add(event_id)
        self.feedback_order.append(event_id)
        while len(self.feedback_order) > 4096:
            old = self.feedback_order.popleft()
            self.seen_feedback.discard(old)
        kind = int(msg["kind"])  # type: ignore[arg-type]
        kind_name = FEEDBACK_KINDS.get(kind, "unknown(%d)" % kind)
        strength = float(msg["strength"])  # type: ignore[arg-type]
        sharpness = float(msg["sharpness"])  # type: ignore[arg-type]
        self.log(
            "Feedback eventId=%d kind=%s strength=%.3f sharpness=%.3f"
            % (event_id, kind_name, strength, sharpness)
        )

    def _handle_state(self, msg: Dict[str, object], now: float) -> None:
        state = int(msg["state"])            # type: ignore[arg-type]
        own_score = int(msg["own_score"])    # type: ignore[arg-type]
        other_score = int(msg["other_score"])  # type: ignore[arg-type]
        slot = int(msg["slot"])              # type: ignore[arg-type]
        state_name = STATE_NAMES.get(state, "unknown(%d)" % state)
        self.log(
            "State state=%s ownScore=%d otherScore=%d slot=%d"
            % (state_name, own_score, other_score, slot)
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

    def _handle_button_ack(self, msg: Dict[str, object], now: float) -> None:
        event_id = int(msg["event_id"])  # type: ignore[arg-type]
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
    def _request_swing(self, now: Optional[float] = None) -> None:
        if self.preset == "idle" or self.replay_samples is not None:
            return
        self.swing_requests += 1
        self.swing_request_times.append(time.monotonic() if now is None else float(now))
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
    def _store_and_record(self, sample: MotionSample, hand_code: int) -> None:
        self.last_samples.append(sample)
        if self.record_writer is not None:
            write_csv_sample(self.record_writer, sample, hand_code)
            if self.record_file is not None:
                self.record_file.flush()

    def _emit_motion_datagram(self, sample: MotionSample, hand_code: int, now: float) -> None:
        # Record/store exactly the f32 values that go on the wire.
        sample = wire_roundtrip_sample(sample)
        self._store_and_record(sample, hand_code)
        datagram = pack_motion(
            self.session,
            self._next_seq(),
            hand_code,
            list(self.last_samples),  # oldest first, up to 4 (3 repeats + new)
        )
        self._transmit(datagram, now)

    def _next_triggered_sample(self) -> Optional[MotionSample]:
        if self.preset == "idle":
            return self.generator.next_sample("loop")
        if self.swing_pending and not self.swing_active:
            self.swing_active = True
            self.swing_pending = False
            self.swing_start_index = self.generator.sample_index
        if self.swing_active:
            elapsed = (self.generator.sample_index - self.swing_start_index) * MOTION_DT
            if elapsed >= self.generator.cycle_duration - 1e-9:
                self.swing_active = False
                self.completed_cycles += 1
                if self.swing_pending:
                    self.swing_pending = False
                    self.swing_active = True
                    self.swing_start_index = self.generator.sample_index
                    elapsed = 0.0
                else:
                    if self.cycles is not None and self.completed_cycles >= self.cycles:
                        self.finished = True
                        return None
                    return self.generator.next_sample("hold")
            return self.generator.next_sample("fixed", elapsed)
        return self.generator.next_sample("hold")

    def _service_live_motion(self, now: float) -> None:
        if now < self.next_motion:
            return
        ticks = 0
        while now >= self.next_motion and ticks < 50:
            if self.swing_on_state and self.preset != "idle":
                sample = self._next_triggered_sample()
                if sample is None or self.finished:
                    return
            else:
                sample = self.generator.next_sample("loop")
            self._emit_motion_datagram(sample, self.hand_code, now)
            ticks += 1
            self.next_motion += MOTION_DT

            if not self.swing_on_state and self.cycles is not None and self.preset != "idle":
                needed = max(1, int(round(self.cycles * self.generator.cycle_duration / MOTION_DT)))
                if self.generator.sample_index >= needed:
                    self.finished = True
                    return
        if self.next_motion < now - 0.05:
            self.next_motion = now + MOTION_DT

    def _service_replay_motion(self, now: float) -> bool:
        """Returns True when the whole replay file has been sent."""

        assert self.replay_samples is not None
        if self.replay_index >= len(self.replay_samples):
            return True
        if self.replay_reset_timing:
            current_time = self.replay_samples[self.replay_index][0].time
            self.replay_start_wall = now
            self.replay_start_time = current_time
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
        if self.sock is None:
            return
        while not self.stop_requested:
            try:
                data = self.sock.recv(4096)
            except (BlockingIOError, InterruptedError):
                break
            except OSError:
                break
            if not data:
                continue
            self._handle_datagram(data, time.monotonic())

    def _next_timeout(self, now: float) -> float:
        candidates: List[float] = [now + 0.01]
        if not self.welcomed:
            candidates.append(self.next_hello)
        else:
            candidates.append(self.next_ping)
            candidates.append(self.next_motion)
            candidates.append(self.last_rx + self.link_timeout)
            if self.replay_samples is None:
                for pending in self.pending_buttons:
                    if pending.sends_done < BUTTON_MAX_SENDS:
                        candidates.append(pending.next_send)
                if self.swing_on_state and self.next_rally_swing is not None:
                    candidates.append(self.next_rally_swing)
        if self.send_queue:
            candidates.append(self.send_queue[0][0])
        if self.run_seconds is not None:
            candidates.append(self.deadline)
        dt = min(candidates) - now
        if dt < 0.0:
            return 0.0
        return min(dt, 0.01)

    def _run_loop(self) -> None:
        assert self.sock is not None
        clock = time.monotonic
        start = clock()
        self.deadline = start + self.run_seconds if self.run_seconds is not None else float("inf")
        now = start
        self.last_rx = now
        self.next_hello = now
        self.next_ping = now + PING_INTERVAL
        self.next_motion = now

        while True:
            now = clock()
            if self.stop_event is not None and self.stop_event.is_set():
                break
            if self.run_seconds is not None and now >= self.deadline:
                break

            self._drain_socket()
            if self.stop_requested:
                break

            now = clock()
            if self.welcomed and (now - self.last_rx) >= self.link_timeout:
                self._lose_link(now)
                now = clock()

            if not self.welcomed:
                if now >= self.next_hello:
                    self._send_hello(now)
                    self.next_hello += HELLO_INTERVAL
                    if self.next_hello <= now:
                        self.next_hello = now + HELLO_INTERVAL
            else:
                while now >= self.next_ping:
                    self._send_ping(now)
                    self.next_ping += PING_INTERVAL
                    if self.next_ping < now - 1.0:
                        self.next_ping = now + PING_INTERVAL

                self._service_buttons(now)
                if self.swing_on_state:
                    self._service_rally_swing(now)

                if self.replay_samples is not None:
                    if self._service_replay_motion(now):
                        self.finished = True
                        break
                else:
                    self._service_live_motion(now)
                    if self.finished:
                        break

            self._flush_send_queue(now)

            now2 = clock()
            timeout = self._next_timeout(now2)
            if timeout > 0.0 and self.sock is not None:
                try:
                    select.select([self.sock], [], [], timeout)
                except (OSError, ValueError):
                    time.sleep(min(timeout, 0.005))
            elif timeout <= 0.0:
                # Yield a little if a deadline is already due but no socket event.
                time.sleep(0.0005)

    def _shutdown(self) -> None:
        sock = self.sock
        if sock is None:
            if self.record_file is not None:
                self.record_file.close()
                self.record_file = None
            return
        if not self.refused and not self.shutdown_done:
            self.shutdown_done = True
            now = time.monotonic()
            session = self.session if self.welcomed else 0
            for _ in range(3):
                self._transmit(pack_goodbye(session, self._next_seq()), now)
            grace_end = now + min(2.0, self.impairment.delay + self.impairment.jitter + 0.25)
            while self.send_queue and time.monotonic() <= grace_end:
                t = time.monotonic()
                self._flush_send_queue(t)
                if self.send_queue:
                    time.sleep(0.002)
            self._flush_send_queue(time.monotonic())
            self.log("Goodbye sent")
        try:
            sock.close()
        except OSError:
            pass
        self.sock = None
        if self.record_file is not None:
            try:
                self.record_file.flush()
                self.record_file.close()
            except OSError:
                pass
            self.record_file = None
            self.record_writer = None

    def run(self, stop_event: Optional[threading.Event] = None) -> int:
        self.stop_event = stop_event
        self._reset()

        if self.record_path is not None:
            self.record_file = open(self.record_path, "w", newline="", encoding="utf-8")
            write_csv_header(self.record_file)
            self.record_writer = csv.writer(self.record_file)

        sock: Optional[socket.socket] = None
        try:
            infos = socket.getaddrinfo(self.host, self.port, 0, socket.SOCK_DGRAM)
            if not infos:
                raise OSError("could not resolve %s:%s" % (self.host, self.port))
            family, socktype, proto, _canon, sockaddr = infos[0]
            sock = socket.socket(family, socktype, proto)
            sock.connect(sockaddr)
            sock.setblocking(False)
            self.sock = sock
            self._run_loop()
            return self.exit_code
        except KeyboardInterrupt:
            return 0
        finally:
            self._shutdown()
            if sock is not None:
                try:
                    sock.close()
                except OSError:
                    pass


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
        hand = parse_hand(args.hand)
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

    try:
        phone = FakePhone(
            host=args.host,
            port=args.port,
            code=args.code,
            name=args.name,
            hand=hand,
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
