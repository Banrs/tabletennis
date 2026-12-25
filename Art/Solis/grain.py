"""Generate periodic material fields from scratch. R tint, G roughness, B cavities."""
import struct
import zlib
from pathlib import Path

import numpy as np

DEST = Path(__file__).resolve().parent.parent / "Exports/Solis"
N = 512


def write(name, data):
    def chunk(tag, payload):
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", zlib.crc32(tag + payload))

    payload = (np.clip(data, 0, 1) * 255. + .5).astype(np.uint8)
    scanlines = b"".join(b"\x00" + row.tobytes() for row in payload)
    header = struct.pack(">2I5B", N, N, 8, 2, 0, 0, 0)
    (DEST / ("T_SP_" + name + ".png")).write_bytes(
        b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(scanlines)) + chunk(b"IEND", b""))


def build():
    DEST.mkdir(parents=True, exist_ok=True)
    rng = np.random.default_rng(3939)
    kx = np.fft.rfftfreq(N) * N
    ky = np.fft.fftfreq(N)[:, None] * N
    u = np.arange(N) * (np.pi * 2 / N)
    v = u[:, None]

    def field(horizontal, vertical=None):
        power = np.exp(-((kx / horizontal) ** 2 + (ky / (vertical or horizontal)) ** 2))
        signal = np.fft.irfft2(np.fft.rfft2(rng.standard_normal((N, N))) * power)
        return (signal - signal.mean()) / signal.std()

    def material(name, relief, tint, roughness, strength):
        def slope(axis):
            return (np.roll(relief, 1, axis) - np.roll(relief, -1, axis)) * .5
        x, y = slope(1), slope(0)
        s = strength / max(np.std(x), np.std(y))
        normals = np.stack((x * s, y * s, np.ones_like(x)), axis=-1)
        normals /= np.linalg.norm(normals, axis=-1, keepdims=True)
        write(name + "_N", normals * .5 + .5)
        cavity = np.minimum(0., relief - relief.mean()) / max(.001, relief.std())
        write(name + "_Pack", np.stack((.77 + tint, .71 + roughness, 1. + .031 * cavity), axis=-1))

    dust = field(228)
    fleck = field(97)
    sand = np.tanh(dust + .456 * fleck) + .427 * fleck
    material("Acrylic", sand, field(4) * .022 + dust * .087 + field(45) * .036, sand * .09, .115)
    material("Enamel", dust, dust * .029 + field(5) * .012, field(37) * .059, .032)
    wood = .74 * np.cos(37. * v + 1.35 * field(3, 8) + .427 * field(7, 52)) + field(9, 81)
    material("Slats", wood + sand * .373, wood * .099 + sand * .028, .062 * wood, .108)
    pits = np.minimum(0., fleck + 1.5)
    stone = field(6) + field(23) * .76 + sand * .778 + pits * 2.11
    material("Lime", stone, stone * .065, sand * .06, .125)
    fabric = np.sin(92 * u) * np.sin(92 * v) + .35 * np.cos(184 * v + 2. * np.cos(92 * u))
    material("Weave", fabric, fabric * .128 + dust * .017, fabric * .08, .184)
    sea = field(6, 21) + .47 * field(16, 37) + .088 * field(74, 113)
    material("Water", sea, field(19) * .043 - sea * .054, sea * .077, .212)
    print(f"Generated six periodic surface pairs at {N} x {N}")


if __name__ == "__main__":
    build()
