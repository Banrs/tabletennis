"""Check game-space contact and service poses in a Rally.Trace CSV.

Run on a seeded solo or two-player autoplay trace. Socket units are cm. These
are checks on the finished animation, after retargeting and control rig IK.
Use --openers for the long-cut drill (Rally.Autoplay 3, Rally.Rival 1,
seed 43). A late reach in a mixed match need not have a full backswing.
"""
import argparse
from bisect import bisect_left
import csv
from math import acos, asin, atan2, degrees, dist, hypot, remainder, sqrt
from pathlib import Path
from statistics import median


def difference(end, start):
    return tuple(a - b for a, b in zip(end, start))


def joint_angle(a, b):
    length = hypot(*a) * hypot(*b)
    if length < .0001:
        raise ValueError("Collapsed bone in motion trace")
    return degrees(acos(max(-1., min(1., sum(x * y for x, y in zip(a, b)) / length))))


def elbow_plane(upper_arm, forearm):
    # Signed tilt of the bend plane away from vertical. A low elbow
    # opening toward the net has a different sign from a folded-out arm.
    x, y, z = upper_arm
    u, v, w = forearm
    normal = y*w - z*v, z*u - x*w, x*v - y*u
    return degrees(asin(normal[2] / max(.0001, hypot(*normal))))


def disc_distance(point, centre, normal):
    """Distance to a capped cylinder in cm, including the edges of the rubber."""
    offset = [a - b for a, b in zip(point, centre)]
    axial = abs(sum(a * n for a, n in zip(offset, normal))) / hypot(*normal)
    radius = sqrt(max(0., sum(a * a for a in offset) - axial * axial))
    return hypot(max(0., radius - 9.4), max(0., axial - .75))


def crosses_rubber(start, end, centre, normal):
    """Clip a bone to the two blade faces and test its closest point inside that slab."""
    arm = difference(end, start)
    offset = difference(start, centre)

    def dot(a, b):
        return sum(x * y for x, y in zip(a, b))

    height, slope = dot(offset, normal), dot(arm, normal)
    if abs(slope) < 1.e-6:
        if abs(height) > .75:
            return False
        lo, hi = 0., 1.
    else:
        first, last = sorted(((-.75 - height) / slope, (.75 - height) / slope))
        lo, hi = max(0., first), min(1., last)
        if lo > hi:
            return False
    across = tuple(x - n * slope for x, n in zip(arm, normal))
    t = min(hi, max(lo, -dot(offset, across) / max(1.e-8, dot(across, across))))
    return sum((x + t * y - height * n) ** 2 for x, y, n in zip(offset, across, normal)) < 9.4 ** 2


def check(path, both, openers=False, wrists=False):
    with path.open(encoding="utf-8-sig") as f:
        rows = list(csv.DictReader(f))
    if not rows:
        raise ValueError("Empty trace")
    # Trace() samples the last displayed pose before advancing the clock.
    # Its delta belongs to the interval *after* this row. In a live
    # controller run adjacent frames can have very different durations.
    times = [float(row["time"]) for row in rows]
    intervals = [0.] + [float(row["delta"]) for row in rows[:-1]]
    if any(dt <= 0. for dt in intervals[1:]):
        raise ValueError("Nonpositive pose duration")

    def nearest_frame(at):
        after = bisect_left(times, at)
        if 0 < after < len(times) and at - times[after - 1] <= times[after] - at:
            return after - 1
        return after

    errors = []
    checked_openers = 0
    for player in (0, 1):
        facing = 1 - 2 * player
        count = 0
        turns, leads, drift, gaps, lifts, contacts = [], [], [], [], [], []
        max_curl, max_turn, max_blade_turn = 0., 0., 0.
        lowest, fastest, foot_speed = float("inf"), 0., 0.
        soles, widths, rises, transfers, headings = [], [], [], [], []
        windups, brushes, drives, service_wrists = [], [], [], []
        draw_speeds, approach_speeds = [], []
        ranges, flagged = {}, set()
        wrist_motion = {}
        recoveries = []
        receiving, hops = 0, []

        def pos(frame, joint):
            return tuple(float(rows[frame][f"{joint}{player}.{axis}"]) for axis in "xyz")

        def toe(frame, side):
            return pos(frame, "ball_" + side)

        def upper(frame):
            return tuple(e - s for s, e in zip(pos(frame, "upperarm_r"), pos(frame, "lowerarm_r")))

        def within(frame, name, value, low, high):
            lo, hi = ranges.get(name, (value, value))
            ranges[name] = min(lo, value), max(hi, value)
            if not low <= value <= high and name not in flagged:
                errors.append(f"frame {frame}, P{player + 1} {name} {value:.1f}° outside {low:g}–{high:g}°")
                flagged.add(name)

        def blade_axes(frame):
            n, h = pos(frame, "normal"), pos(frame, "shaft")
            edge = (h[1] * n[2] - h[2] * n[1], h[2] * n[0] - h[0] * n[2], h[0] * n[1] - h[1] * n[0])
            return n + edge + h

        def wrist_direction(frame):
            # The grip is rigid in the hand. Express the forearm in that
            # frame so that a shoulder turn alone can't pass as wrist motion.
            arm = difference(pos(frame, "hand_r"), pos(frame, "lowerarm_r"))
            axes = blade_axes(frame)
            return tuple(sum(a * b for a, b in zip(arm, axes[j:j+3])) for j in (0, 3, 6))

        def yaw(frame, side="r"):
            foot, pivot = pos(frame, "foot_" + side), toe(frame, side)
            return degrees(atan2(facing * (pivot[1] - foot[1]), facing * (pivot[0] - foot[0])))

        def tip_heading(frame):
            # In each server's overhead view, 0 is toward the net,
            # 90 along the end line toward the player's right.
            x, y, _ = pos(frame, "shaft")
            return degrees(atan2(facing * y, facing * x))

        def ankle_height(frame):
            return pos(frame, "foot_r")[2] - toe(frame, "r")[2]

        def check_opener(hit):
            # Test the movement in the player's frame. World-space distance
            # alone includes stepping to the ball and sliding back to guard.
            def relative(i, joint):
                x, y, z = difference(pos(i, joint), pos(i, "pelvis"))
                return facing * x, facing * y, z

            def speed(i):
                return dist(pos(i, "blade"), pos(i - 1, "blade")) / intervals[i]

            def window(start, end):
                return range(nearest_frame(times[hit] + start), nearest_frame(times[hit] + end) + 1)

            if times[hit] < times[0] + .45 or times[-1] < times[hit] + .25:
                errors.append(f"frame {hit}, partial opening stroke")
                return
            load = min(window(-.45, -.14), key=lambda t: relative(t, "blade")[0])
            back, width, _ = relative(load, "blade")
            shoulder = difference(pos(load, "upperarm_r"), pos(load, "upperarm_l"))
            bank = degrees(atan2(-shoulder[2], hypot(*shoulder[:2])))
            lift = pos(hit, "blade")[2] - pos(load, "blade")[2]
            finish = max(window(.13, .25), key=lambda t: pos(t, "blade")[2])
            wrist = relative(finish, "hand_r")
            blade = relative(finish, "blade")
            # In this drill there's time to extend down beside the rear leg.
            # Check the whole low arc. A straight arm for one frame can hide
            # a second fold as the blade passes the hip.
            low = range(load, max(load, nearest_frame(times[hit] - .11)) + 1)
            elbow = max(joint_angle(upper(t), difference(pos(t, "hand_r"), pos(t, "lowerarm_r"))) for t in low)
            rise = pos(hit, "pelvis")[2] - pos(load, "pelvis")[2]
            travel = sum(relative(hit, foot)[1] - relative(load, foot)[1] for foot in ("foot_l", "foot_r")) / 2.
            if elbow > 52. or rise < 3. or travel < 5.:
                errors.append(f"frame {hit}, low elbow bend {elbow:.1f}°, hip rise {rise:.1f} cm, transfer {travel:.1f} cm")
            held = longest = 0.
            for t in range(load, hit + 1):
                held = held + intervals[t] if float(rows[t][f"wrist{player}"]) >= 51.8 else 0.
                longest = max(longest, held)
            approach = joint_angle(wrist_direction(load), wrist_direction(hit))
            release = joint_angle(wrist_direction(hit), wrist_direction(nearest_frame(times[hit] + .105)))
            if longest > .09 or min(approach, release) < 10.:
                errors.append(f"frame {hit}, wrist held at limit {longest * 1000:.0f} ms, "
                              f"movement into/out of contact {approach:.1f}°/{release:.1f}°")
            # A full-speed hit followed by a pause and a second acceleration
            # can pass every static joint test. Measure the moving rubber.
            ratio = speed(hit) / max(.01, max(map(speed, window(-.12, 0.))))
            if back > -15. or width < 45. or bank < 7. or lift < 25.:
                errors.append(f"frame {hit}, draw ({back:.1f}, {width:.1f}) cm, shoulder dip {bank:.1f}°, lift {lift:.1f} cm")
            if ratio < .85:
                errors.append(f"frame {hit}, racket slowed to {ratio:.0%} of approach speed before contact")
            if abs(wrist[1]) > 16. or abs(blade[1]) > 12. or wrist[2] < 38. or wrist[0] < relative(finish, "head")[0] + 10.:
                errors.append(f"frame {hit}, opening wrist finish {tuple(round(x, 1) for x in wrist)} cm, blade {blade[1]:+.1f} cm")
            print(f"     opening {hit}   draw {back:.1f} cm   dip {bank:.1f}°   rise {lift:.1f} cm   "
                  f"contact/peak {ratio:.0%}   wrist/blade finish {wrist[1]:+.1f}/{blade[1]:+.1f} cm")
            print(f"       low elbow bend up to {elbow:.1f}°   wrist into/out of contact {approach:.1f}°/{release:.1f}°   "
                  f"held {longest * 1000:.0f} ms   hip rise {rise:.1f} cm   transfer {travel:.1f} cm")

        def swept_gap(frame):
            # The collision is usually between two frames. Check the finished
            # rubber against that ball centre, independently of the grip goal.
            ball = tuple(float(rows[frame]["impact." + axis]) for axis in "xyz")
            centres = list(zip(pos(frame - 1, "blade"), pos(frame, "blade")))
            normals = list(zip(pos(frame - 1, "normal"), pos(frame, "normal")))

            def blend(pairs, t):
                return tuple(a + t * (b - a) for a, b in pairs)

            return max(0., min(disc_distance(ball, blend(centres, t / 24), blend(normals, t / 24))
                               for t in range(25)) - 3.)

        def table_distance(point):
            # Closest point on the entire top, including its edge and corners.
            x, y, z = point
            return hypot(max(0., abs(x) - 137.), max(0., abs(y) - 76.25), max(0., abs(z - 74.5) - 1.5))

        nearest = (float("inf"), 0, "")
        overlaps = {}
        for frame in range(1, len(rows)):
            row, prev = rows[frame], rows[frame - 1]
            dt = intervals[frame]
            # Include point reactions and the transition back to service.
            # Checking only the wrist misses the other end of the forearm.
            if "pinky_03_l0.x" in row:
                blade, normal = pos(frame, "blade"), pos(frame, "normal")
                normal = tuple(x / hypot(*normal) for x in normal)
                hand = pos(frame, "hand_l")
                if dist(hand, blade) < 42. and crosses_rubber(pos(frame, "lowerarm_l"), hand, blade, normal):
                    overlaps.setdefault("free forearm through racket", frame)
                if disc_distance(pos(frame, "head"), blade, normal) < 7.:
                    overlaps.setdefault("blade within 7 cm of head joint", frame)
                if dist(hand, blade) < 32. or hand[2] < 98.:
                    for finger in ("index", "middle", "ring", "pinky"):
                        tip = pos(frame, finger + "_03_l")
                        if crosses_rubber(pos(frame, finger + "_01_l"), tip, blade, normal):
                            overlaps.setdefault("free fingers through racket", frame)
                        if abs(tip[0]) <= 137. and abs(tip[1]) <= 76.25 and 73. <= tip[2] <= 76.:
                            overlaps.setdefault("free fingers inside tabletop", frame)
            # Both soles can be perfectly planted while an overextended
            # leg pulls the hips down to ankle level. Check the finished
            # pelvis through the approach and recovery, including late hits.
            if row["phase"] == prev["phase"] == "2" and f"pelvis{player}.z" in row:
                # A planted shoe can be under the top. The hips and trunk
                # should stay clear even during a full reach over the net.
                seat = pos(frame, "pelvis")
                if table_distance(seat) < 10.:
                    overlaps.setdefault("hips clipping the table", frame)
                if f"spine_03{player}.z" in row:
                    chest = pos(frame, "spine_03")
                    for share in (.25, .5, .75, 1.):
                        point = tuple(a + share * (b - a) for a, b in zip(seat, chest))
                        if table_distance(point) < 9.:
                            overlaps.setdefault("torso clipping the table", frame)
                head_step = dist(pos(frame, "head"), pos(frame - 1, "head"))
                if head_step > 2. + 700. * dt:
                    overlaps.setdefault("abrupt head displacement", frame)
                z = float(row[f"pelvis{player}.z"])
                rate = .01 * abs(z - float(prev[f"pelvis{player}.z"])) / dt
                lowest, fastest = min(lowest, z), max(fastest, rate)
                if z < 45. or rate > 4.:
                    errors.append(f"frame {frame}, P{player + 1} hips at {z:.1f} cm, vertical speed {rate:.2f} m/s")
                # A planted sole alone will not expose a whole step that
                # was played in a single tick after a change of deadline.
                for side in "lr":
                    speed = .01 * dist(toe(frame, side)[:2], toe(frame - 1, side)[:2]) / dt
                    foot_speed = max(foot_speed, speed)
                    if speed > 9.:
                        errors.append(f"frame {frame}, P{player + 1} {side} forefoot moved at {speed:.1f} m/s")
            # Editor traces can check actual skinned shoe vertices. Packaged
            # builds keep only the bone checks and need no CPU mesh copy.
            if (f"soleL{player}" in row and int(row["hitter"]) == player
                    and (row["phase"] == "1" or float(row["closing"]) > 0.)):
                for side in "LR":
                    height = row[f"sole{side}{player}"]
                    if not height or float(height) == 999.:
                        errors.append(f"frame {frame}, P{player + 1} missing {side} shoe geometry")
                        continue
                    soles.append(10. * float(height))
                    if abs(soles[-1]) > 1.:
                        errors.append(f"frame {frame}, P{player + 1} {side} sole {soles[-1]:.2f} mm above court")
            if (row["phase"] in ("0", "1", "2") and prev["phase"] in ("0", "1", "2")
                    and "upperarm_r0.x" in row):
                a, b = upper(frame - 1), upper(frame)
                turn = joint_angle(a, b)
                max_turn = max(max_turn, turn)
                # Independently measure the finished rig. Flexion is zero
                # at full extension. A tenth of a degree covers CSV rounding.
                down = difference(pos(frame, "pelvis"), pos(frame, "neck_01"))
                for side in "rl":
                    arm = difference(pos(frame, "lowerarm_" + side), pos(frame, "upperarm_" + side))
                    forearm = difference(pos(frame, "hand_" + side), pos(frame, "lowerarm_" + side))
                    within(frame, side + " elbow flexion", joint_angle(arm, forearm),
                           9.9 if side == "r" else 0., 144.1 if side == "r" else 145.)
                    within(frame, side + " shoulder elevation", joint_angle(down, arm), 0., 165.)
                    if f"thigh_{side}{player}.x" in row:
                        thigh = difference(pos(frame, "calf_" + side), pos(frame, "thigh_" + side))
                        shin = difference(pos(frame, "foot_" + side), pos(frame, "calf_" + side))
                        within(frame, side + " knee flexion", joint_angle(thigh, shin), 0., 145.)
                for key, limit in (("wrist", 58.1), ("freeWrist", 65.)):
                    if f"{key}{player}" in row:
                        within(frame, key, float(row[f"{key}{player}"]), 0., limit)
                # Watch for frame-to-frame switching between opposite elbow
                # solutions. Allow a larger arc when sampling fewer poses.
                if turn > 20. + 1800. * dt:
                    errors.append(f"frame {frame}, P{player + 1} elbow swung {turn:.1f} degrees in one frame")
            if row["phase"] in ("1", "2"):
                # A wing change can flip the face even if the elbow hardly
                # moves. The trace of the relative rotation is 1 + 2 cos(a).
                if row["phase"] == prev["phase"] and f"shaft{player}.x" in row:
                    trace = sum(a * b for a, b in zip(blade_axes(frame - 1), blade_axes(frame)))
                    angle = degrees(acos(max(-1., min(1., (trace - 1.) * .5))))
                    max_blade_turn = max(max_blade_turn, angle)
                    if angle > 20. + 1800. * dt:
                        errors.append(f"frame {frame}, P{player + 1} blade turned {angle:.1f} degrees in one frame")
                for joint in ("hand_l", "middle_01_l"):
                    gap = disc_distance(pos(frame, joint), pos(frame, "blade"), pos(frame, "normal"))
                    nearest = min(nearest, (gap, frame, joint))
            # Inspect actual forefoot motion around the opponent's return.
            # The old automatic hop lifted both shoes outside the step planner.
            # Allow a running shuffle when the player really needs to travel.
            if (row["phase"] == prev["phase"] == "2" and int(row["hitter"]) != player
                    and float(row["closing"]) > 0.):
                before = min(frame - 1, nearest_frame(times[frame] - .075))
                after = max(frame + 1, nearest_frame(times[frame] + .075))
                if times[frame] >= times[0] + .075 and after < len(rows):
                    receiving += 1
                    window = range(before, after + 1)
                    base = [min(toe(t, s)[2] for t in window) for s in "lr"]
                    if any(all(float(rows[t][f"raise{s.upper()}{player}"]) < .1
                               and toe(t, s)[2] - floor > .55 for s, floor in zip("lr", base))
                           for t in window):
                        hops.append(frame)
            if row["phase"] == "0" and prev["phase"] == "3" and int(row["hitter"]) == player:
                jump = dist(pos(frame - 1, "hand_l"), pos(frame, "hand_l"))
                if jump > max(1., 90. * dt):
                    errors.append(f"frame {frame}, P{player + 1} tossing hand jumped {jump:.2f} cm on reset")
            if row["phase"] == "1" and float(row[f"palm{player}"]) >= .999 and "ring_01_l0.x" in row:
                # Test the actual ball on the open hand before release. The
                # rig aims 86% of the way to the middle and ring knuckles.
                wrist = pos(frame, "hand_l")
                middle, ring = pos(frame, "middle_01_l"), pos(frame, "ring_01_l")
                support = [.14 * a + .43 * (b + c) for a, b, c in zip(wrist, middle, ring)]
                support[2] += 4.45
                lifts.append(dist(support, [float(row["ball." + axis]) for axis in "xyz"]))
                if lifts[-1] > 1.:
                    errors.append(f"frame {frame}, P{player + 1} ball {lifts[-1]:.2f} cm from palm target")
                if "middle_03_l0.x" in row:
                    for digit in ("index", "middle", "ring", "pinky"):
                        start, tip = pos(frame, digit + "_01_l"), pos(frame, digit + "_03_l")
                        length = dist(start, tip)
                        curl = abs(degrees(asin((tip[2] - start[2]) / length))) if length > 0. else 90.
                        max_curl = max(max_curl, curl)
                        if curl > 12. or length < 4.:
                            errors.append(f"frame {frame}, P{player + 1} {digit} curled on toss ({length:.1f} cm, {curl:.1f}°)")
            if row["phase"] != "2" or int(row["hitter"]) != player:
                continue
            if prev["phase"] == "2" and prev["hitter"] == row["hitter"]:
                continue
            count += 1
            if wrists and times[frame] - times[0] >= .15 and times[-1] - times[frame] >= .105:
                # Blocks need very little action. Report the distribution by
                # shot rather than prescribing one release for every stroke.
                name = row[f"doing{player}"].partition(" at ")[0].split()[-1]
                before = wrist_direction(nearest_frame(times[frame] - .15))
                at = wrist_direction(frame)
                after = wrist_direction(nearest_frame(times[frame] + .105))
                wrist_motion.setdefault(name, []).append((joint_angle(before, at), joint_angle(at, after)))
            if "fh_open_loop" in row.get(f"doing{player}", ""):
                if openers:
                    checked_openers += 1
                    check_opener(frame)
                # Flexion alone misses the forearm turning sideways as the
                # racket rises. Check both sides of contact, on either court.
                for t in range(nearest_frame(times[frame] - .09),
                               min(len(rows), nearest_frame(times[frame] + .055) + 1)):
                    forearm = difference(pos(t, "hand_r"), pos(t, "lowerarm_r"))
                    arm = upper(t)
                    if joint_angle(arm, forearm) >= 30.:
                        within(t, "opening loop outward tilt", elbow_plane(arm, forearm), -90., 45.)
            if float(row[f"raiseL{player}"]) + float(row[f"raiseR{player}"]) > .12:
                errors.append(f"frame {frame}, P{player + 1} still stepping at impact")
            if "impact.x" in row and float(row["closing"]) > 0:
                contacts.append(swept_gap(frame))
                if contacts[-1] > .5:
                    errors.append(f"frame {frame}, P{player + 1} visible rubber missed ball by {contacts[-1]:.2f} cm")
            gaps.append(float(row[f"gap{player}"]))
            if gaps[-1] > 1.0:
                errors.append(f"frame {frame}, P{player + 1} off the impact path by {gaps[-1]:.3f} cm")
            if prev["phase"] != "1":
                continue
            start = frame - 1
            while start and rows[start - 1]["phase"] == "1":
                start -= 1
            if start == 0:  # recording began in the middle of the action
                continue
            if f"shaft{player}.x" in row:
                # The face alone can't tell a pendulum from a scoop.
                # Measure the actual handle after wrist and shoulder IK.
                # A backhand sweeps to the server's right. Measure the
                # same arc and speed limits from the striking rubber,
                # independently of the final wrist rotation. Older
                # traces contain only the pendulum service drill.
                side = int(row.get("strike_side", "1"))
                if side not in (-1, 1):
                    raise ValueError(f"Service has no striking side at {frame}")
                back = max(side * tip_heading(t) for t in range(start, frame))
                impact = side * tip_heading(frame)
                windups.append(back)
                if not (95. < back < 175. and 5. < impact < 95. and back - impact > 30.):
                    errors.append(f"frame {frame}, P{player + 1} service tip {back:.1f}° to {impact:.1f}°")
                # The blade reverses its depth at full draw, but it should
                # still sweep to the side. Measure displacement across the
                # turn so an out-and-back twitch cannot pass on speed alone.
                pivot = min(range(start, frame), key=lambda t: facing * pos(t, "blade")[0])
                first = min(pivot - 1, nearest_frame(times[pivot] - .022))
                last = max(pivot + 1, nearest_frame(times[pivot] + .022))
                if first >= start and last < frame and max(intervals[first + 1:last + 1]) <= .04:
                    across = .01 * dist(pos(first, "blade"), pos(last, "blade")) / (times[last] - times[first])
                    draw_speeds.append(across)
                    begin = max(start + 1, nearest_frame(times[pivot] - .17))
                    peak = max(.01 * dist(pos(t, "blade"), pos(t - 1, "blade")) / intervals[t]
                               for t in range(begin, pivot + 1))
                    if across < max(.80, .40 * peak):
                        errors.append(f"frame {pivot}, P{player + 1} service checked at full draw "
                                      f"({across:.2f} m/s across the turn after {peak:.2f} m/s)")
                # Turning the face inwards can mask the centre of the
                # racket kicking outwards. Check the stroke on both sides
                # of the swept hit, in each player's local coordinates.
                for t in range(frame, min(frame + 2, len(rows))):
                    if intervals[t] > .04 or rows[t]["phase"] != "2":
                        break
                    x, y, _ = pos(t, "blade")
                    px, py, _ = pos(t - 1, "blade")
                    forward, across = facing * (x - px), side * facing * (py - y)
                    if forward <= 0. or across <= 0.:
                        errors.append(f"frame {t}, P{player + 1} service changed direction at contact "
                                      f"({forward:.1f} cm forward, {across:.1f} cm across)")
                        break
                # Allow the tip to change direction at the back of the swing.
                # During the final approach it must not park while input
                # catches up. Measure the rendered rubber, independent of
                # the clip clock, and exclude the actual impact interval.
                approach = []
                for t in range(frame, start, -1):
                    elapsed = times[frame] - times[t]
                    if elapsed > .215:
                        break
                    speed = .01 * dist(pos(t, "blade"), pos(t - 1, "blade")) / intervals[t]
                    approach.append((t, elapsed, speed))
                peak = 0.
                for t, before, speed in reversed(approach):
                    if .025 - 1.e-6 <= before <= .135 + 1.e-6:
                        approach_speeds.append(speed)
                        # A smooth looking curve can still halve its speed
                        # here and then rush the last few centimetres.
                        if speed < max(.65, .50 * peak):
                            errors.append(f"frame {t}, P{player + 1} service stalled at {speed:.2f} m/s "
                                          f"after {peak:.2f} m/s, {before * 1000:.0f} ms before contact")
                            break
                    peak = max(peak, speed)
                if f"wrist{player}" in row:
                    bend = float(row[f"wrist{player}"])
                    service_wrists.append(bend)
                    if not 0. <= bend < 45.:
                        errors.append(f"frame {frame}, P{player + 1} wrist bent {bend:.1f}° at service contact")
                slope = side * pos(frame, "normal")[2]
                lift = pos(frame, "shaft")[2]
                if slope > .95:
                    brushes.append(impact)
                    if impact < 39. or abs(lift) > .30:
                        errors.append(f"frame {frame}, P{player + 1} cut tip {impact:.1f}°, shaft Z {lift:.2f}")
                elif slope < .65:
                    drives.append(impact)
                    if lift > -.07:
                        errors.append(f"frame {frame}, P{player + 1} fast serve head failed to drop ({lift:.2f})")
            leads.append(facing * (toe(start, "l")[0] - toe(start, "r")[0]))
            turns.append(remainder(yaw(start) - yaw(frame), 360))
            drift.append(max(dist(toe(start, side), toe(t, side))
                             for side in "lr" for t in range(start, frame + 1)))
            # From either server's point of view the left shoe is at the
            # corner, the right shoe farther out past the backhand sideline.
            width = facing * (toe(start, "l")[1] - toe(start, "r")[1])
            widths.append(width)
            rises.append(ankle_height(frame) - ankle_height(start))
            if not 42 < leads[-1] < 65 or not 18 < width < 38:
                errors.append(f"frame {start}, P{player + 1} service lead {leads[-1]:.1f}, width {width:.1f} cm")
            # Check each shoe against the net as well as the line between
            # the two contacts. The lead toe points well into the court.
            front, back = yaw(start, "l"), yaw(start)
            headings.append((front, back))
            if not (30 < front < 57 and 96 < back < 119 and 50 < back - front < 78):
                errors.append(f"frame {start}, P{player + 1} service heading left {front:.1f}°, right {back:.1f}°")
            if drift[-1] > 0.3 or turns[-1] < 5:
                errors.append(f"frame {frame}, P{player + 1} service movement {drift[-1]:.2f} cm, turn {turns[-1]:.1f} deg")
            if not .5 < rises[-1] < 5.:
                errors.append(f"frame {frame}, P{player + 1} rear ankle rise {rises[-1]:.2f} cm")
            # Test the order of the two landings as well as the pose at
            # contact. A point that ended early can interrupt recovery.
            stop = nearest_frame(times[frame] + .59)
            if stop < len(rows) and all(r["phase"] == "2" and r["hitter"] == row["hitter"]
                                        for r in rows[frame:stop + 1]):
                steps = [[t for t in range(frame, stop + 1) if float(rows[t][f"raise{s}{player}"]) > .05]
                         for s in "RL"]
                right, left = steps
                if not right or not left or right[-1] >= left[0] or left[-1] == stop:
                    errors.append(f"frame {frame}, P{player + 1} failed to recover right foot then left")
                else:
                    support = max(dist(toe(frame, "l"), toe(t, "l")) for t in right)
                    if support > .3 or times[right[0]] - times[frame] > .16:
                        errors.append(f"frame {frame}, P{player + 1} late or sliding first recovery step")
                    recoveries.append(times[left[-1] + 1] - times[frame])
            # Project pelvis travel onto the line between the two forefeet.
            # Both servers should move out of the load toward the lead leg.
            rear = toe(start, "r")
            axis = tuple(a - b for a, b in zip(toe(start, "l")[:2], rear[:2]))
            span = hypot(*axis)
            if span > 0. and f"pelvis{player}.x" in row:
                along = [sum((a - b) * d for a, b, d in zip(pos(t, "pelvis"), rear, axis)) / span
                         for t in range(start, frame + 1)]
                transfers.append(along[-1] - min(along))
                if transfers[-1] < 4. or not .5 < along[-1] / span < 1.:
                    errors.append(f"frame {frame}, P{player + 1} off balance, pelvis travelled {transfers[-1]:.1f} cm "
                                  f"to {along[-1] / span:.1%} of stance")
        if both and not turns:
            errors.append(f"No complete service for P{player + 1}")
        print(f"P{player + 1}   {count} hits   worst grip error {max(gaps, default=0):.3f} cm")
        if contacts:
            print(f"     {len(contacts)} contacts   max distance outside rubber {max(contacts):.3f} cm")
        if lifts:
            print(f"     max ball offset on open palm {max(lifts):.2f} cm")
        if max_curl:
            print(f"     open finger tilt from level up to {max_curl:.1f}°")
        if max_turn:
            print(f"     largest upper arm turn in a frame {max_turn:.1f}°")
        for name, samples in sorted(wrist_motion.items()):
            approach, release = map(median, zip(*samples))
            print(f"     {name} ({len(samples)}) median wrist movement "
                  f"150 ms into contact {approach:.1f}°, 105 ms out {release:.1f}°")
        for name, (lo, hi) in ranges.items():
            print(f"     {name} {lo:.1f}–{hi:.1f}°")
        if max_blade_turn:
            print(f"     largest blade turn in a frame {max_blade_turn:.1f}°")
        if lowest < float("inf"):
            print(f"     minimum rally hip height {lowest:.1f} cm, peak vertical speed {fastest:.2f} m/s")
            print(f"     fastest horizontal forefoot speed {foot_speed:.2f} m/s")
        for message, frame in overlaps.items():
            motion = rows[frame][f"doing{player}"].split(" at ")[0]
            errors.append(f"frame {frame}, P{player + 1} {message} during {motion}")
        if nearest[2]:
            print(f"     minimum free wrist or middle knuckle clearance {nearest[0]:.2f} cm")
        if nearest[0] < 2.:
            errors.append(f"frame {nearest[1]}, P{player + 1} {nearest[2]} within {nearest[0]:.2f} cm of blade")
        if turns:
            print(f"     {len(leads)} serves   left lead {min(leads):.1f}–{max(leads):.1f} cm   "
                  f"rear pivot {min(turns):.1f}–{max(turns):.1f} deg   max plant drift {max(drift):.3f} cm")
            print(f"     stance width {min(widths):.1f}–{max(widths):.1f} cm   "
                  f"rear ankle rise {min(rises):.2f}–{max(rises):.2f} cm")
            front, back = zip(*headings)
            print(f"     from straight ahead   front {min(front):.1f}–{max(front):.1f}°   "
                  f"rear {min(back):.1f}–{max(back):.1f}°")
        if transfers:
            print(f"     pelvis travel toward front foot {min(transfers):.1f}–{max(transfers):.1f} cm")
        for label, angles in (("load", windups), ("underside brush", brushes), ("faster serve", drives)):
            if angles:
                print(f"     service tip from above at {label} {min(angles):.1f}–{max(angles):.1f}°")
        if service_wrists:
            print(f"     service wrist at contact {min(service_wrists):.1f}–{max(service_wrists):.1f}°")
        if draw_speeds:
            print(f"     minimum racket speed across full draw {min(draw_speeds):.2f} m/s")
        if approach_speeds:
            print(f"     minimum racket speed into service contact {min(approach_speeds):.2f} m/s")
        if recoveries:
            print(f"     {len(recoveries)} right-then-left recoveries in "
                  f"{min(recoveries):.3f}–{max(recoveries):.3f} s")
        if receiving:
            print(f"     {len(hops)} unplanned hops across {receiving} incoming returns")
        if hops:
            errors.append(f"frame {hops[0]}, P{player + 1} both forefeet lifted without a step")
        if soles:
            print(f"     {len(soles)} shoe samples at toss or impact   clearance {min(soles):.3f} to {max(soles):.3f} mm")
    if not any(r["phase"] == "2" for r in rows):
        errors.append("No rally in the recording")
    if openers and not checked_openers:
        errors.append("No forehand opening loop in the recording")
    return errors


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path)
    parser.add_argument("--both", action="store_true", help="Require a full serve from each athlete")
    parser.add_argument("--openers", action="store_true", help="Check the full stroke on the long-cut drill")
    parser.add_argument("--wrists", action="store_true", help="Report wrist movement by player and stroke")
    args = parser.parse_args()
    issues = check(args.path, args.both, args.openers, args.wrists)
    if issues:
        raise SystemExit("\n".join(issues))
