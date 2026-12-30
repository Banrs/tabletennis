#!/usr/bin/env python3
"""Unit and loopback tests for fake_paddle.py (standard library only)."""

import collections
import io
import math
import os
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import traceback
import unittest

import fake_paddle as fp

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "fake_paddle.py")


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

def q_wxyz(sample):
    return (sample.att_w, sample.att_x, sample.att_y, sample.att_z)


def integrate_rates(samples, method="midpoint"):
    """Integrate device-frame rotation rate samples and compare to attitude."""

    q = q_wxyz(samples[0])
    errors_deg = []
    for i in range(len(samples) - 1):
        s0 = samples[i]
        s1 = samples[i + 1]
        dt = s1.time - s0.time
        w0 = s0.rot_xyz()
        w1 = s1.rot_xyz()
        if method == "left":
            w = w0
        elif method == "midpoint":
            w = tuple(0.5 * (a + b) for a, b in zip(w0, w1))
        else:
            raise ValueError(method)
        q = fp.q_mul(q, fp.quat_exp(tuple(c * dt for c in w)))
        q = fp.q_normalize(q)
        errors_deg.append(math.degrees(fp.q_angle_between(q, q_wxyz(s1))))
    return errors_deg


def cycle_samples(gen):
    """One cycle of a preset and the sample after it, or two seconds of idle."""

    count = 200 if gen.motion is None else int(round(gen.cycle_duration / fp.MOTION_DT)) + 1
    return [gen.next_sample() for _ in range(count)]


class TinyMacServer:
    """A tiny UDP test double for the Mac: receive, decode, schedule replies.

    handler(server, message, address) answers each datagram.
    """

    def __init__(self, handler):
        self.handler = handler
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind(("127.0.0.1", 0))
        self.sock.settimeout(0.002)
        self.port = self.sock.getsockname()[1]
        self.lock = threading.Lock()
        self.stop_evt = threading.Event()
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.rx = []  # list of (time, decoded message)
        self.tx_seq = 0
        self.due = []  # list of (due time, data, address)
        self.errors = []

    def __enter__(self):
        self.thread.start()
        return self

    def __exit__(self, *_exc):
        self.stop_evt.set()
        self.thread.join(timeout=2.0)
        self.sock.close()

    # The server answers from its own thread, so only that thread uses these.
    def next_seq(self):
        self.tx_seq += 1
        return self.tx_seq

    def schedule(self, delay, data, addr):
        self.due.append((time.monotonic() + delay, data, addr))

    def send_welcome(self, new_session, slot, addr):
        self.sock.sendto(fp.pack_welcome(0, self.next_seq(), new_session, slot), addr)

    def send_pong(self, ping, addr):
        self.sock.sendto(fp.pack_pong(ping["session"], self.next_seq(), ping["phone_time"], 42.5), addr)

    def send_button_ack(self, button, addr):
        self.sock.sendto(fp.pack_button_ack(button["session"], self.next_seq(), button["event_id"]), addr)

    def _run(self):
        while not self.stop_evt.is_set():
            now = time.monotonic()
            due_now = sorted((item for item in self.due if item[0] <= now), key=lambda item: item[0])
            self.due = [item for item in self.due if item[0] > now]
            try:
                for _due, data, addr in due_now:
                    self.sock.sendto(data, addr)
                raw, addr = self.sock.recvfrom(4096)
                msg = fp.decode_message(raw)
                if msg is None:
                    self.errors.append("a datagram that does not decode: %s" % raw.hex())
                    continue
                with self.lock:
                    self.rx.append((time.monotonic(), msg))
                self.handler(self, msg, addr)
            except socket.timeout:
                continue
            except Exception:
                self.errors.append(traceback.format_exc())

    def times(self, mtype):
        with self.lock:
            return [t for t, m in self.rx if m["type"] == mtype]

    def messages(self, mtype=None):
        with self.lock:
            return [m for _, m in self.rx if mtype is None or m["type"] == mtype]


def welcoming(session, slot):
    """A handler that lets the phone in and keeps the link up."""

    def handler(srv, msg, addr):
        if msg["type"] == fp.T_HELLO:
            srv.send_welcome(session, slot, addr)
        elif msg["type"] == fp.T_PING:
            srv.send_pong(msg, addr)

    return handler


def max_forward_speed(motion, samples_grid=3000):
    """Peak |dp/dt| over the whole preset cycle, via central differences."""

    h = 1e-5
    vmax = 0.0
    for i in range(samples_grid + 1):
        t = motion.T * i / samples_grid
        p1 = motion.position(t + h)
        p0 = motion.position(t - h)
        v2 = 0.0
        for a, b in zip(p1, p0):
            v = (a - b) / (2.0 * h)
            v2 += v * v
        vmax = max(vmax, math.sqrt(v2))
    return vmax


# ---------------------------------------------------------------------------
# Wire format: sizes, offsets, validation
# ---------------------------------------------------------------------------

class WireFormatTests(unittest.TestCase):
    SESSION = 0x11223344
    SEQ = 0x55667788

    def assert_header(self, raw, mtype, session=SESSION, seq=SEQ):
        self.assertGreaterEqual(len(raw), 12)
        self.assertEqual(raw[0:2], b"\x50\x54")  # 0x5450 little endian
        self.assertEqual(raw[2], 1)
        self.assertEqual(raw[3], mtype)
        self.assertEqual(struct.unpack_from("<I", raw, 4)[0], session)
        self.assertEqual(struct.unpack_from("<I", raw, 8)[0], seq)

    def test_phone_to_mac_wire_sizes_and_offsets(self):
        S, Q = self.SESSION, self.SEQ

        # Hello: header 12 | code u16 @12 | nameLength u8 @14 | UTF-8 name @15
        name = "Paddleé"  # 8 UTF-8 bytes
        raw = fp.pack_hello(S, Q, 9876, name)
        self.assertEqual(len(raw), 12 + 2 + 1 + 8)
        self.assert_header(raw, fp.T_HELLO)
        self.assertEqual(struct.unpack_from("<H", raw, 12)[0], 9876)
        self.assertEqual(raw[14], 8)
        self.assertEqual(raw[15:], name.encode("utf-8"))
        msg = fp.decode_message(raw)
        self.assertEqual((msg["type"], msg["session"], msg["sequence"]), (fp.T_HELLO, S, Q))
        self.assertEqual((msg["code"], msg["name_length"], msg["name"]), (9876, 8, name))
        # max name 24 bytes
        raw_max = fp.pack_hello(S, Q, 0, "x" * 24)
        self.assertEqual(len(raw_max), 39)
        with self.assertRaises(ValueError):
            fp.pack_hello(S, Q, 0, "x" * 25)
        with self.assertRaises(ValueError):
            fp.pack_hello(S, Q, 10000, "x")

        # Motion: header 12 | count u8 @12 | hand u8 @13 | reserved u16 @14 | samples @16
        samples = [
            fp.MotionSample(
                time=10.0 + i,
                att_x=0.1 + i, att_y=0.2 + i, att_z=0.3 + i, att_w=0.4 + i,
                rot_x=1.1 + i, rot_y=1.2 + i, rot_z=1.3 + i,
                acc_x=2.1 + i, acc_y=2.2 + i, acc_z=2.3 + i,
            )
            for i in range(4)
        ]
        raw = fp.pack_motion(S, Q, 1, samples)
        self.assertEqual(len(raw), 16 + 4 * 48)
        self.assert_header(raw, fp.T_MOTION)
        self.assertEqual(raw[12], 4)
        self.assertEqual(raw[13], 1)
        self.assertEqual(raw[14:16], b"\x00\x00")
        for i, sample in enumerate(samples):
            base = 16 + 48 * i
            self.assertAlmostEqual(struct.unpack_from("<d", raw, base + 0)[0], sample.time, places=12)
            floats = struct.unpack_from("<10f", raw, base + 8)
            for got, want in zip(floats, sample[1:]):
                self.assertAlmostEqual(got, want, places=5)
        msg = fp.decode_message(raw)
        self.assertEqual(msg["count"], 4)
        self.assertEqual(msg["hand"], 1)
        self.assertEqual(msg["reserved"], 0)
        self.assertEqual(len(msg["samples"]), 4)
        self.assertEqual(msg["samples"][3].time, 13.0)
        raw1 = fp.pack_motion(S, Q, 0, samples[:1])
        self.assertEqual(len(raw1), 12 + 4 + 48)
        self.assertEqual(fp.decode_message(raw1)["count"], 1)
        with self.assertRaises(ValueError):
            fp.pack_motion(S, Q, 0, [])
        with self.assertRaises(ValueError):
            fp.pack_motion(S, Q, 0, samples + samples[:1])

        # Button: header 12 | eventId u32 @12 | button u8 @16
        raw = fp.pack_button(S, Q, 0x01020304, fp.BUTTON_RECENTRE)
        self.assertEqual(len(raw), 17)
        self.assert_header(raw, fp.T_BUTTON)
        self.assertEqual(struct.unpack_from("<I", raw, 12)[0], 0x01020304)
        self.assertEqual(raw[16], 2)
        msg = fp.decode_message(raw)
        self.assertEqual((msg["event_id"], msg["button"]), (0x01020304, 2))
        with self.assertRaises(ValueError):
            fp.pack_button(S, Q, 1, 4)

        # Ping: header 12 | phoneTime f64 @12
        raw = fp.pack_ping(S, Q, 1234.5)
        self.assertEqual(len(raw), 20)
        self.assert_header(raw, fp.T_PING)
        self.assertEqual(struct.unpack_from("<d", raw, 12)[0], 1234.5)
        self.assertEqual(fp.decode_message(raw)["phone_time"], 1234.5)

        # Goodbye: header only
        raw = fp.pack_goodbye(S, Q)
        self.assertEqual(len(raw), 12)
        self.assert_header(raw, fp.T_GOODBYE)
        self.assertEqual(fp.decode_message(raw)["type"], fp.T_GOODBYE)

    def test_mac_to_phone_wire_sizes_and_offsets(self):
        S, Q = 0, 9

        # Welcome: header 12 | newSession u32 @12 | slot u8 @16
        raw = fp.pack_welcome(S, Q, 0xA1B2C3D4, 1)
        self.assertEqual(len(raw), 17)
        self.assert_header(raw, fp.T_WELCOME, session=S, seq=Q)
        self.assertEqual(struct.unpack_from("<I", raw, 12)[0], 0xA1B2C3D4)
        self.assertEqual(raw[16], 1)
        msg = fp.decode_message(raw)
        self.assertEqual((msg["new_session"], msg["slot"]), (0xA1B2C3D4, 1))

        # Refused: header 12 | reason u8 @12
        raw = fp.pack_refused(S, Q, 3)
        self.assertEqual(len(raw), 13)
        self.assert_header(raw, fp.T_REFUSED, session=S, seq=Q)
        self.assertEqual(raw[12], 3)
        self.assertEqual(fp.decode_message(raw)["reason"], 3)

        # Pong: header 12 | phoneTime f64 @12 | macTime f64 @20
        raw = fp.pack_pong(S, Q, 11.25, 22.5)
        self.assertEqual(len(raw), 28)
        self.assert_header(raw, fp.T_PONG, session=S, seq=Q)
        self.assertEqual(struct.unpack_from("<d", raw, 12)[0], 11.25)
        self.assertEqual(struct.unpack_from("<d", raw, 20)[0], 22.5)
        msg = fp.decode_message(raw)
        self.assertEqual((msg["phone_time"], msg["mac_time"]), (11.25, 22.5))

        # Feedback: header 12 | eventId u32 @12 | kind u8 @16 | reserved[3] @17 | strength f32 @20 | sharpness f32 @24
        raw = fp.pack_feedback(S, Q, 0x0A0B0C0D, fp.KIND_POINT_WON, 0.75, 0.25)
        self.assertEqual(len(raw), 28)
        self.assert_header(raw, fp.T_FEEDBACK, session=S, seq=Q)
        self.assertEqual(struct.unpack_from("<I", raw, 12)[0], 0x0A0B0C0D)
        self.assertEqual(raw[16], fp.KIND_POINT_WON)
        self.assertEqual(raw[17:20], b"\x00\x00\x00")
        self.assertAlmostEqual(struct.unpack_from("<f", raw, 20)[0], 0.75, places=6)
        self.assertAlmostEqual(struct.unpack_from("<f", raw, 24)[0], 0.25, places=6)
        msg = fp.decode_message(raw)
        self.assertEqual(msg["event_id"], 0x0A0B0C0D)
        self.assertEqual(msg["kind"], fp.KIND_POINT_WON)
        self.assertEqual(msg["reserved"], b"\x00\x00\x00")
        self.assertAlmostEqual(msg["strength"], 0.75, places=6)
        self.assertAlmostEqual(msg["sharpness"], 0.25, places=6)

        # State: header 12 | state u8 @12 | ownScore u8 @13 | otherScore u8 @14 | slot u8 @15
        raw = fp.pack_state(S, Q, fp.STATE_RALLY, 3, 4, 1)
        self.assertEqual(len(raw), 16)
        self.assert_header(raw, fp.T_STATE, session=S, seq=Q)
        self.assertEqual(tuple(raw[12:16]), (fp.STATE_RALLY, 3, 4, 1))
        msg = fp.decode_message(raw)
        self.assertEqual(
            (msg["state"], msg["own_score"], msg["other_score"], msg["slot"]),
            (fp.STATE_RALLY, 3, 4, 1),
        )

        # ButtonAck: header 12 | eventId u32 @12
        raw = fp.pack_button_ack(S, Q, 0xDEADBEEF)
        self.assertEqual(len(raw), 16)
        self.assert_header(raw, fp.T_BUTTON_ACK, session=S, seq=Q)
        self.assertEqual(struct.unpack_from("<I", raw, 12)[0], 0xDEADBEEF)
        self.assertEqual(fp.decode_message(raw)["event_id"], 0xDEADBEEF)

    def test_decode_drops_malformed_datagrams(self):
        good = [
            fp.pack_hello(0, 1, 1234, "Name"),
            fp.pack_motion(1, 2, 0, [fp.MotionSample(1.0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0)]),
            fp.pack_button(1, 3, 1, 1),
            fp.pack_ping(1, 4, 12.0),
            fp.pack_goodbye(1, 5),
            fp.pack_welcome(0, 1, 99, 0),
            fp.pack_refused(0, 2, 1),
            fp.pack_pong(99, 3, 12.0, 13.0),
            fp.pack_feedback(99, 4, 1, 1, 0.5, 0.5),
            fp.pack_state(99, 5, 3, 0, 0, 0),
            fp.pack_button_ack(99, 6, 1),
        ]
        for raw in good:
            self.assertIsNotNone(fp.decode_message(raw), raw)
            self.assertIsNone(fp.decode_message(raw[:-1]), "truncated accepted")
            self.assertIsNone(fp.decode_message(raw + b"\x00"), "extra byte accepted")
            self.assertIsNone(fp.decode_message(b"\xaf" + raw[1:]), "wrong magic accepted")
            self.assertIsNone(fp.decode_message(raw[:2] + b"\x02" + raw[3:]), "wrong version accepted")

        # non-finite floats anywhere are dropped
        nan64 = struct.pack("<d", float("nan"))
        inf64 = struct.pack("<d", float("inf"))
        inf32 = struct.pack("<f", float("-inf"))
        for raw, offset, value in [
            (fp.pack_ping(1, 1, 5.0), 12, nan64),
            (fp.pack_pong(1, 1, 5.0, 6.0), 20, inf64),
            (fp.pack_feedback(1, 1, 1, 1, 0.5, 0.5), 24, inf32),
            (fp.pack_motion(1, 1, 0, [fp.MotionSample(1.0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0)]), 16, nan64),
        ]:
            self.assertIsNone(fp.decode_message(raw[:offset] + value + raw[offset + len(value):]))

        # wrong sizes and non-finite pack requests
        self.assertIsNone(fp.decode_message(b""))
        self.assertIsNone(fp.decode_message(b"\x50\x54"))
        self.assertIsNone(fp.decode_message(b"\x00" * 300))
        with self.assertRaises(ValueError):
            fp.pack_ping(1, 1, float("nan"))
        with self.assertRaises(ValueError):
            fp.pack_motion(1, 1, 0, [fp.MotionSample(float("inf"), 0, 0, 0, 1, 0, 0, 0, 0, 0, 0)])


# ---------------------------------------------------------------------------
# Motion physics
# ---------------------------------------------------------------------------

class MotionTests(unittest.TestCase):
    def test_all_presets_rotation_rate_integrates_to_attitude(self):
        for hand in ("right", "left"):
            for preset in fp.PRESET_NAMES:
                gen = fp.MotionGenerator(preset=preset, hand=hand, seed=123)
                samples = cycle_samples(gen)
                # 100 Hz timestamps
                for i, s in enumerate(samples):
                    self.assertAlmostEqual(s.time, 1000.0 + i * 0.01, places=9)
                    self.assertTrue(all(map(math.isfinite, s)))
                    qnorm = math.sqrt(fp.q_dot(q_wxyz(s), q_wxyz(s)))
                    self.assertAlmostEqual(qnorm, 1.0, places=5)
                for method in ("midpoint", "left"):
                    errors = integrate_rates(samples, method)
                    max_err = max(errors)
                    self.assertLess(
                        max_err, 0.5,
                        "%s %s %s integration error %.4f deg" % (hand, preset, method, max_err),
                    )

    def test_all_presets_rotation_rate_integrates_after_f32_wire_roundtrip(self):
        for preset in fp.PRESET_NAMES:
            gen = fp.MotionGenerator(preset=preset, seed=7)
            samples = cycle_samples(gen)
            wire_samples = []
            for i in range(0, len(samples), 4):
                chunk = samples[i:i + 4]
                raw = fp.pack_motion(123, i + 1, 0, chunk)
                decoded = fp.decode_message(raw)
                self.assertIsNotNone(decoded)
                wire_samples.extend(decoded["samples"])
            self.assertEqual(len(wire_samples), len(samples))
            for method in ("midpoint", "left"):
                max_err = max(integrate_rates(wire_samples, method))
                self.assertLess(max_err, 0.5, "%s wire %s error %.4f" % (preset, method, max_err))

    def test_user_acceleration_matches_position_curvature(self):
        for preset in fp.PRESET_NAMES:
            gen = fp.MotionGenerator(preset=preset, seed=99)
            if preset == "idle":
                phase = 0.0  # next_sample() below is the first sample at t_rel=0
            else:
                m = gen.motion
                phase = m.t_back + 0.42 * m.t_fwd_dur
            sample = gen.next_sample(phase)
            p, q = gen.pose(phase)
            h = 5e-4
            pp, _ = gen.pose(phase + h)
            pm, _ = gen.pose(phase - h)
            acc_ref = tuple((pp[i] - 2.0 * p[i] + pm[i]) / (h * h) / fp.G0 for i in range(3))
            expected_dev = tuple(-v for v in fp.q_rotate_inv(q, acc_ref))
            # sample used h=1e-4 for its second derivative; differences are tiny
            diff = max(abs(sample.acc_xyz()[i] - expected_dev[i]) for i in range(3))
            self.assertLess(diff, 0.01, "%s accel mismatch %.5f g" % (preset, diff))

    def test_presets_have_four_smooth_phases_and_peak_speed(self):
        for preset in fp.PRESET_NAMES:
            if preset == "idle":
                continue
            cfg = fp.PRESET_CONFIGS[preset]
            gen = fp.MotionGenerator(preset=preset)
            m = gen.motion
            self.assertGreater(m.t_ready, 0.0)
            self.assertGreater(m.t_back_dur, 0.0)
            self.assertGreater(m.t_fwd_dur, 0.0)
            self.assertGreater(m.t_rec_dur, 0.0)
            self.assertAlmostEqual(m.t_ready + m.t_back_dur + m.t_fwd_dur + m.t_rec_dur, m.T, places=9)
            p_ready = m.position(0.0)
            p_back = m.position(m.t_back)
            p_fwd = m.position(m.t_fwd)
            self.assertGreater(math.dist(p_ready, p_back), 0.1)
            self.assertGreater(math.dist(p_back, p_fwd), 0.15)
            # orientation really changes and returns to ready at cycle end
            q_ready = m.quaternion(0.0)
            q_back = m.quaternion(m.t_back)
            q_fwd = m.quaternion(m.t_fwd)
            self.assertGreater(fp.q_angle_between(q_ready, q_back), math.radians(3.0))
            self.assertGreater(fp.q_angle_between(q_back, q_fwd), math.radians(8.0))
            self.assertAlmostEqual(fp.q_angle_between(m.quaternion(m.T), q_ready), 0.0, places=9)
            # peak forward wrist speed equals the preset option
            vmax = max_forward_speed(m, samples_grid=2000)
            self.assertAlmostEqual(vmax, cfg.peak_speed, delta=cfg.peak_speed * 0.01)

    def test_peak_speed_duration_face_angle_options_and_hand_mirror(self):
        default = fp.MotionGenerator(preset="forehand_drive", seed=1)
        custom = fp.MotionGenerator(
            preset="forehand_drive", peak_speed=7.25, duration=0.8, face_angle=42.0, seed=1
        )
        vmax = max_forward_speed(custom.motion, samples_grid=2000)
        self.assertAlmostEqual(vmax, 7.25, delta=7.25 * 0.01)
        self.assertAlmostEqual(custom.cycle_duration, 0.8, places=9)
        # face angle changes the ready attitude
        _, q_default = default.pose(0.0)
        _, q_custom = custom.pose(0.0)
        self.assertGreater(fp.q_angle_between(q_default, q_custom), math.radians(20.0))
        # sample timestamps still 100 Hz and cycle restarts after duration
        samples = [custom.next_sample() for _ in range(81)]
        self.assertAlmostEqual(samples[80].time - samples[0].time, 0.8, places=9)
        self.assertLess(fp.q_angle_between(q_wxyz(samples[0]), q_wxyz(samples[80])), 1e-6)

        # left hand is the mirror of right hand in x and quaternion (w, x, -y, -z)
        right = fp.MotionGenerator(preset="serve", hand="right")
        left = fp.MotionGenerator(preset="serve", hand="left")
        self.assertEqual(right.hand_code, 0)
        self.assertEqual(left.hand_code, 1)
        for phase in (0.0, 0.2, 0.5, 0.7, 0.9):
            pr, qr = right.pose(phase)
            pl, ql = left.pose(phase)
            self.assertAlmostEqual(pl[0], -pr[0], places=9)
            self.assertAlmostEqual(pl[1], pr[1], places=9)
            self.assertAlmostEqual(pl[2], pr[2], places=9)
            self.assertEqual(len(ql), 4)
            for a, b in zip(ql, (qr[0], qr[1], -qr[2], -qr[3])):
                self.assertAlmostEqual(a, b, places=9)

    def test_idle_hand_tremor_seeded_and_smooth(self):
        # test_motion_generator_repeatable_for_seed covers the seed.
        a = fp.MotionGenerator(preset="idle", seed=42)
        sa = [a.next_sample() for _ in range(80)]
        # tremor is real motion, not a static hold
        self.assertGreater(max(math.hypot(*s.rot_xyz()) for s in sa), 0.01)
        self.assertGreater(max(math.hypot(*s.acc_xyz()) for s in sa), 0.005)
        p0, _ = a.pose(0.0)
        max_offset = max(
            math.dist(a.pose(i * 0.05)[0], p0) for i in range(1, 20)
        )
        self.assertGreater(max_offset, 5e-4)
        # small frame-to-frame changes (smooth, not noisy)
        for i in range(len(sa) - 1):
            dq = fp.q_angle_between(q_wxyz(sa[i]), q_wxyz(sa[i + 1]))
            self.assertLess(dq, math.radians(1.0))
            self.assertLess(abs(sa[i + 1].acc_x - sa[i].acc_x), 0.05)


# ---------------------------------------------------------------------------
# Network trouble determinism
# ---------------------------------------------------------------------------

class ImpairmentTests(unittest.TestCase):
    def test_impairment_repeatable_for_seed(self):
        def decisions(seed):
            imp = fp.Impairment(loss=30.0, jitter_ms=20.0, delay_ms=5.0, seed=seed)
            return [imp.schedule(100.0 + i * 0.01, bytes([i])) for i in range(150)], imp

        d1, imp1 = decisions(1234)
        d2, imp2 = decisions(1234)
        d3, _ = decisions(999)
        self.assertEqual(d1, d2)
        self.assertEqual(imp1.considered, 150)
        self.assertEqual(imp1.dropped, imp2.dropped)
        self.assertNotEqual(d1, d3)
        self.assertGreater(imp1.dropped, 10)
        self.assertLess(imp1.dropped, 80)
        # bounds check using no-loss impairment
        imp = fp.Impairment(loss=0.0, jitter_ms=15.0, delay_ms=4.0, seed=5)
        for i in range(50):
            res = imp.schedule(10.0 + i, b"x")
            self.assertIsNotNone(res)
            send_at, _ = res
            self.assertGreaterEqual(send_at - (10.0 + i), 0.004 - 1e-12)
            self.assertLessEqual(send_at - (10.0 + i), 0.019 + 1e-12)

    def test_motion_generator_repeatable_for_seed(self):
        for preset in fp.PRESET_NAMES:
            s1, s2, s3 = (cycle_samples(fp.MotionGenerator(preset=preset, seed=seed)) for seed in (77, 77, 78))
            self.assertEqual(s1, s2, preset)
            if preset == "idle":
                self.assertNotEqual(s1, s3)
            else:
                # presets are deterministic independent of the tremor seed
                self.assertEqual(s1, s3)


# ---------------------------------------------------------------------------
# Loopback tests against a tiny in-test Mac server
# ---------------------------------------------------------------------------

class LoopbackTests(unittest.TestCase):
    def run_phone(self, server, rc=0, timeout=5.0, **options):
        """Run a phone to its own end. Returns it and what it printed."""

        out = io.StringIO()
        phone = fp.FakePhone("127.0.0.1", server.port, out=out, **options)
        stop = threading.Event()
        result = []
        thread = threading.Thread(target=lambda: result.append(phone.run(stop_event=stop)), daemon=True)
        thread.start()
        thread.join(timeout=timeout)
        stop.set()
        self.assertEqual(result, [rc], "the phone did not stop on its own, or not with this exit code")
        time.sleep(0.08)  # the last datagrams
        self.assertEqual(server.errors, [])
        return phone, out.getvalue()

    def test_full_protocol_loopback(self):
        seen = collections.Counter()
        SESSION = 4242
        SLOT = 1

        def handler(srv, msg, addr):
            t = msg["type"]
            seen[t] += 1
            if t == fp.T_HELLO and seen[t] >= 3:
                # The first two Hellos are ignored: the phone must retry every
                # 250 ms. A repeated Hello gets the same Welcome again.
                srv.send_welcome(SESSION, SLOT, addr)
            elif t == fp.T_PING:
                srv.send_pong(msg, addr)
            elif t == fp.T_BUTTON and seen[t] == 2:
                srv.send_button_ack(msg, addr)
            elif t == fp.T_MOTION and seen[t] == 1:
                good_state = fp.pack_state(SESSION, srv.next_seq(), fp.STATE_PAUSED, 0, 0, 0)
                nan_feedback = bytearray(fp.pack_feedback(SESSION, srv.next_seq(), 79, 1, 0.5, 0.5))
                nan_feedback[20:24] = struct.pack("<f", float("nan"))
                contact = fp.pack_feedback(SESSION, srv.next_seq(), 77, fp.KIND_CONTACT, 0.8, 0.4)
                for delay, data in [
                    # Feedback 77 three times, 8 ms apart, and another event 78.
                    (0.000, contact), (0.008, contact), (0.016, contact),
                    (0.030, fp.pack_feedback(SESSION, srv.next_seq(), 78, fp.KIND_YOUR_SERVE, 0.6, 0.9)),
                    (0.012, fp.pack_state(SESSION, srv.next_seq(), fp.STATE_SERVE, 1, 2, SLOT)),
                    (0.040, fp.pack_state(SESSION, srv.next_seq(), fp.STATE_RALLY, 1, 2, SLOT)),
                    # These must be dropped: another session, NaN strength,
                    # wrong magic, wrong version and truncated.
                    (0.020, fp.pack_state(SESSION + 1, srv.next_seq(), fp.STATE_RALLY, 9, 9, 0)),
                    (0.022, bytes(nan_feedback)),
                    (0.024, b"\xaf" + good_state[1:]),
                    (0.026, good_state[:2] + b"\x09" + good_state[3:]),
                    (0.028, good_state[:-2]),
                ]:
                    srv.schedule(delay, data, addr)

        with TinyMacServer(handler) as server:
            _, text = self.run_phone(
                server, code=1234, name="FakePhone", hand="right",
                preset="forehand_drive", seed=5, buttons="main", run_seconds=1.75,
            )

            all_msgs = server.messages()
            # Every phone->Mac datagram has valid format and incremented sequence.
            self.assertTrue(all_msgs)
            self.assertEqual([m["sequence"] for m in all_msgs], list(range(1, len(all_msgs) + 1)))
            self.assertTrue(all(m["session"] in (0, SESSION) for m in all_msgs))

            # Hello retries every 250 ms until answered; payload fields exact.
            hellos = server.messages(fp.T_HELLO)
            self.assertGreaterEqual(len(hellos), 3)
            self.assertEqual([h["code"] for h in hellos[:3]], [1234, 1234, 1234])
            self.assertEqual([h["name"] for h in hellos[:3]], ["FakePhone"] * 3)
            self.assertEqual([h["session"] for h in hellos[:3]], [0, 0, 0])
            hello_times = server.times(fp.T_HELLO)
            self.assertAlmostEqual(hello_times[1] - hello_times[0], 0.25, delta=0.12)
            self.assertAlmostEqual(hello_times[2] - hello_times[1], 0.25, delta=0.12)

            # Motion: hand, session, oldest-first sliding window of 4 (3 repeats + new).
            motions = server.messages(fp.T_MOTION)
            self.assertGreater(len(motions), 80)
            self.assertTrue(all(m["session"] == SESSION and m["hand"] == 0 for m in motions))
            for i, m in enumerate(motions):
                self.assertEqual(m["count"], min(4, i + 1))
                if i >= 4:
                    prev = motions[i - 1]["samples"]
                    self.assertEqual(m["samples"][:3], prev[1:4])
            self.assertAlmostEqual(motions[0]["samples"][0].time, 1000.0, places=6)
            self.assertAlmostEqual(motions[-1]["samples"][-1].time - motions[0]["samples"][0].time,
                                   (len(motions) - 1) * 0.01, delta=0.015)

            # Ping/Pong
            ping_times = server.times(fp.T_PING)
            self.assertGreaterEqual(len(ping_times), 2)
            self.assertAlmostEqual(ping_times[1] - ping_times[0], 0.5, delta=0.12)

            # Button retried at 50 ms until ButtonAck.
            buttons = server.messages(fp.T_BUTTON)
            button_times = server.times(fp.T_BUTTON)
            self.assertEqual(len(buttons), 2)
            self.assertEqual(buttons[0]["event_id"], buttons[1]["event_id"])
            self.assertEqual(buttons[0]["button"], fp.BUTTON_MAIN)
            self.assertEqual(buttons[0]["session"], SESSION)
            self.assertAlmostEqual(button_times[1] - button_times[0], 0.05, delta=0.04)

            # Goodbye sent three times at the end.
            goodbyes = server.messages(fp.T_GOODBYE)
            self.assertEqual(len(goodbyes), 3)
            self.assertTrue(all(g["session"] == SESSION for g in goodbyes))
            self.assertEqual([m["type"] for m in all_msgs[-3:]], [fp.T_GOODBYE] * 3)

            self.assertIn("Welcome session=4242 slot=1", text)
            self.assertIn("ButtonAck eventId=1 button=main", text)
            self.assertIn("Pong", text)
            # Feedback printed once per eventId, even though 77 arrived three times.
            fb_lines = [line for line in text.splitlines() if line.startswith("Feedback")]
            self.assertEqual(len(fb_lines), 2)
            self.assertIn("Feedback eventId=77 kind=contact strength=0.800 sharpness=0.400", fb_lines)
            self.assertIn("Feedback eventId=78 kind=your_serve strength=0.600 sharpness=0.900", fb_lines)
            # State printed; wrong-session/truncated/bad-magic states dropped.
            state_lines = [line for line in text.splitlines() if line.startswith("State")]
            self.assertEqual(len(state_lines), 2)
            self.assertIn("State state=serve ownScore=1 otherScore=2 slot=1", state_lines)
            self.assertIn("State state=rally ownScore=1 otherScore=2 slot=1", state_lines)
            self.assertIn("Goodbye sent", text)

    def test_refused_wrong_code_exits(self):
        def handler(srv, msg, addr):
            if msg["type"] == fp.T_HELLO:
                srv.schedule(0.0, fp.pack_refused(0, srv.next_seq(), fp.REASON_WRONG_CODE), addr)

        with TinyMacServer(handler) as server:
            _, text = self.run_phone(
                server, rc=2, timeout=1.0, code=1111, name="RefusedPhone", preset="push", run_seconds=2.0,
            )
            self.assertIn("Refused reason=wrong_code code=1", text)
            self.assertEqual([m["type"] for m in server.messages()], [fp.T_HELLO])

    def test_link_loss_returns_to_hello_and_reconnects(self):
        SESSION = 555

        def handler(srv, msg, addr):
            if msg["type"] == fp.T_HELLO:
                # Same Welcome again for returning Hello from same address/port.
                srv.send_welcome(SESSION, 0, addr)

        with TinyMacServer(handler) as server:
            _, text = self.run_phone(
                server, code=2468, name="Linkless", preset="idle", seed=3, link_timeout=0.25, run_seconds=0.95,
            )

            hellos = server.messages(fp.T_HELLO)
            self.assertGreaterEqual(len(hellos), 3)
            self.assertTrue(all(h["session"] == 0 and h["code"] == 2468 for h in hellos))
            # Returning Hello is immediate after 250 ms of silence.
            hello_times = server.times(fp.T_HELLO)
            gaps = [hello_times[i + 1] - hello_times[i] for i in range(len(hello_times) - 1)]
            self.assertTrue(any(0.2 <= g <= 0.45 for g in gaps), gaps)
            self.assertGreaterEqual(text.count("Link lost; returning to Hello"), 2)
            self.assertIn("Welcome session=555 slot=0", text)
            # Motion resumed under the session after each Welcome.
            motions = server.messages(fp.T_MOTION)
            self.assertGreater(len(motions), 40)
            self.assertTrue(all(m["session"] == SESSION for m in motions))
            # Sequence numbers never reset across the reconnect.
            all_msgs = server.messages()
            self.assertEqual([m["sequence"] for m in all_msgs], list(range(1, len(all_msgs) + 1)))
            goodbyes = server.messages(fp.T_GOODBYE)
            self.assertEqual(len(goodbyes), 3)
            self.assertTrue(all(g["session"] in (0, SESSION) for g in goodbyes))

    def test_swing_on_state_button_and_swing_timing(self):
        SESSION = 777
        INTERVAL = 0.25
        welcome = welcoming(SESSION, 0)

        def handler(srv, msg, addr):
            welcome(srv, msg, addr)
            if msg["type"] == fp.T_HELLO:
                # Serve triggers button+swing; then rally (repeated 4x/s
                # style) triggers steady interval swings.
                for delay, state, own in [
                    (0.05, fp.STATE_SERVE, 0),
                    (0.20, fp.STATE_RALLY, 0),
                    (0.38, fp.STATE_RALLY, 0),
                    (0.55, fp.STATE_RALLY, 0),
                    (0.72, fp.STATE_RALLY, 1),
                    (0.80, fp.STATE_PAUSED, 1),
                ]:
                    srv.schedule(delay, fp.pack_state(SESSION, srv.next_seq(), state, own, 0, 0), addr)
            elif msg["type"] == fp.T_BUTTON:
                srv.send_button_ack(msg, addr)

        with TinyMacServer(handler) as server:
            phone, text = self.run_phone(
                server, code=99, name="StateSwing", preset="forehand_drive",
                duration=0.4, swing_on_state=True, interval=INTERVAL, run_seconds=1.15,
            )

            # Serve caused a main button press (acknowledged once).
            buttons = server.messages(fp.T_BUTTON)
            self.assertGreaterEqual(len(buttons), 1)
            self.assertTrue(all(b["button"] == fp.BUTTON_MAIN and b["session"] == SESSION for b in buttons))
            self.assertIn("ButtonAck eventId=1 button=main", text)
            self.assertIn("State state=serve", text)
            self.assertIn("State state=rally", text)
            self.assertIn("State state=paused", text)

            # Serve = 1 swing request; rally triggers at 0.20, 0.45, 0.70 s.
            times = phone.swing_request_times
            self.assertGreaterEqual(len(times), 4)
            # The rally-triggered requests after the first (serve) are steady.
            rally_times = times[1:]
            gaps = [rally_times[i + 1] - rally_times[i] for i in range(len(rally_times) - 1)]
            self.assertTrue(gaps)
            for gap in gaps:
                self.assertAlmostEqual(gap, INTERVAL, delta=0.06, msg="rally gaps %r" % (gaps,))

            # Motion actually contains swings (rotation/acceleration far from hold).
            motions = server.messages(fp.T_MOTION)
            self.assertGreater(len(motions), 80)
            new_samples = [m["samples"][-1] for m in motions]
            max_rot = max(math.hypot(*s.rot_xyz()) for s in new_samples)
            max_acc = max(math.hypot(*s.acc_xyz()) for s in new_samples)
            self.assertGreater(max_rot, 0.5)
            self.assertGreater(max_acc, 0.5)
            # Beginning (before State serve) is a quiet ready hold.
            self.assertLess(math.hypot(*new_samples[0].rot_xyz()), 1e-3)
            self.assertLess(math.hypot(*new_samples[0].acc_xyz()), 1e-2)
            self.assertEqual(len(server.messages(fp.T_GOODBYE)), 3)

    def test_record_and_replay_roundtrip(self):
        with tempfile.TemporaryDirectory() as tmp:
            record_path = os.path.join(tmp, "motion.csv")
            with TinyMacServer(welcoming(888, 0)) as server:
                self.run_phone(
                    server, code=7, name="Recorder", hand="left",
                    preset="forehand_loop", duration=0.5, peak_speed=3.0,
                    face_angle=12.0, seed=11, cycles=1, run_seconds=3.0, record=record_path,
                )
                motions1 = server.messages(fp.T_MOTION)
            self.assertEqual(len(motions1), 50)  # 0.5 s at 100 Hz
            self.assertTrue(all(m["hand"] == 1 and m["session"] == 888 for m in motions1))
            samples1 = [m["samples"][-1] for m in motions1]

            # CSV content: header + 50 rows, hand=1, finite numbers, 100 Hz times.
            with open(record_path, "r", encoding="utf-8") as handle:
                lines = handle.read().splitlines()
            self.assertEqual(lines[0], ",".join(fp.CSV_HEADER))
            self.assertEqual(len(lines), 51)
            for row in lines[1:]:
                cols = row.split(",")
                self.assertEqual(len(cols), 12)
                self.assertEqual(cols[1], "1")
                self.assertTrue(all(math.isfinite(float(c)) for c in cols))
            first_row = [float(c) for c in lines[1].split(",")]
            self.assertEqual((first_row[0], *first_row[2:]), samples1[0])

            # Replay sends the same motion samples and exits on its own.
            with TinyMacServer(welcoming(999, 1)) as server:
                _, text = self.run_phone(
                    server, timeout=2.0, code=7, name="Replayer", seed=11, replay=record_path, run_seconds=5.0,
                )
                motions2 = server.messages(fp.T_MOTION)
                self.assertEqual(len(server.messages(fp.T_GOODBYE)), 3)
            self.assertTrue(all(m["hand"] == 1 and m["session"] == 999 for m in motions2))
            self.assertEqual(samples1, [m["samples"][-1] for m in motions2])
            self.assertEqual([m["count"] for m in motions2[:5]], [1, 2, 3, 4, 4])
            self.assertIn("Welcome session=999 slot=1", text)

    def test_cli_subprocess_fixed_seed_repeatable(self):
        def run_cli(record_path):
            """The recording and everything the Mac received."""

            with TinyMacServer(welcoming(321, 0)) as server:
                proc = subprocess.run([
                    sys.executable, SCRIPT,
                    "--host", "127.0.0.1",
                    "--port", str(server.port),
                    "--code", "4321",
                    "--name", "CLIPhone",
                    "--hand", "left",
                    "--preset", "push",
                    "--duration", "0.30",
                    "--peak-speed", "3.5",
                    "--face-angle", "18",
                    "--seed", "42",
                    "--cycles", "1",
                    "--run-seconds", "3",
                    "--record", record_path,
                ], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, timeout=6.0)
                time.sleep(0.06)
                self.assertEqual((proc.returncode, proc.stderr), (0, ""))
                with open(record_path, "rb") as handle:
                    return handle.read(), server

        with tempfile.TemporaryDirectory() as tmp:
            data1, server = run_cli(os.path.join(tmp, "one.csv"))
            hello = server.messages(fp.T_HELLO)[0]
            self.assertEqual((hello["code"], hello["name"]), (4321, "CLIPhone"))
            motions = server.messages(fp.T_MOTION)
            self.assertEqual(len(motions), 30)
            self.assertTrue(all(m["hand"] == 1 for m in motions))
            self.assertEqual(len(server.messages(fp.T_GOODBYE)), 3)

            data2, _ = run_cli(os.path.join(tmp, "two.csv"))
            self.assertEqual(data1, data2, "fixed seed record output differs between runs")
            self.assertEqual(len(data1.decode().splitlines()), 31)


if __name__ == "__main__":
    unittest.main(verbosity=2)
