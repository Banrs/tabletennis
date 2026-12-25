"""Compare moving grain in matched Solis overhead captures.

Each directory contains Trace.csv and either FrameNNNNNN.png or a Review
folder containing those images. See Docs/Research/PlayAndLight.md for the
capture settings. Requires NumPy and Pillow.
"""
import argparse
import csv
from pathlib import Path

import numpy as np
from PIL import Image


# Rectangles in the 1440 by 900 overhead view. Stay clear of players, their
# shadows, ball and trail over the measured interval of seed 7.
PATCHES = {
    "Sunlit court": (385, 75, 495, 310),
    "Table shadow": (558, 284, 591, 352),
    "Shadow edge": (532, 220, 555, 335),
    "Apron": (1150, 120, 1226, 415),
    "Palm": (864, 560, 1050, 697),
    "Tabletop": (750, 302, 816, 390),
}
FRAMES = range(111, 181, 3)
CAMERA = {"eye.x": 0, "eye.y": 0, "eye.z": 1016, "aim.x": 0, "aim.y": 0, "aim.z": -100, "hfov": 55}


def measure(folder):
    with (folder / "Trace.csv").open(encoding="utf-8-sig") as stream:
        rows = list(csv.DictReader(stream))
    if len(rows) < FRAMES[-1]:
        raise ValueError(f"Incomplete capture in {folder}")
    images = folder if (folder / "Frame000111.png").is_file() else folder / "Review"
    events = []
    samples = {name: [] for name in PATCHES}
    for frame in FRAMES:
        row = rows[frame - 1]
        if any(float(row[k]) != value for k, value in CAMERA.items()):
            raise ValueError(f"{folder} frame {frame} needs the Solis overhead camera, Rally.Inspect 6")
        if abs(float(row["time"]) - (frame - 1) / 60.) > .001:
            raise ValueError(f"{folder} frame {frame} needs a fixed 60 Hz simulation")
        events.append(tuple(row[key] for key in ("phase", "hitter", "ball.x", "ball.y", "ball.z")))
        with Image.open(images / f"Frame{frame:06d}.png") as image:
            if image.size != (1440, 900):
                raise ValueError(f"{folder} frame {frame} needs a 1440 × 900 capture")
            for name, bounds in PATCHES.items():
                samples[name].append(np.asarray(image.crop(bounds).convert("L"), dtype=np.float32))
    # Compute signed differences before squaring. A static fabric texture or
    # gradient contributes zero even if adjacent pixels are very different.
    rms = {name: np.sqrt(np.mean(np.diff(stack, axis=0) ** 2)) for name, stack in samples.items()}
    return events, rms


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    args = parser.parse_args()
    old_events, old = measure(args.reference)
    new_events, new = measure(args.candidate)
    if old_events != new_events:
        raise SystemExit("Ball trajectories differ. Replay the same seed, pace and camera.")
    print("RMS change between samples, on the 0–255 luma scale")
    for area in PATCHES:
        difference = f"{new[area] / old[area] - 1:+.1%}" if old[area] else "–"
        print(f"{area:16} {old[area]:5.2f} → {new[area]:5.2f}   {difference}")
