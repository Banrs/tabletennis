"""Infinity deck, anchored boats and eroded headlands beyond the club."""
import random
from math import sin, cos, tau, exp
from mathutils import noise
from geometry import Mesh, V, X, Y, Z, mix, shade
from park import MINT, APRICOT, CLOUD, JET, POOL
from terrace import SHELL, SAND, TEAK, DEEP, BRASS, plate


def deck():
    m = Mesh("PoolDeck")
    rng = random.Random(86)
    # The platform overhangs a pale limestone revetment. Coping flush
    # with the paving. Coordinates here are shared with the architect's plan.
    well = (10.5, 21., -15., 1.5)
    plate(m, -4., 0., -1.812, 52., 55., 3.196, 4., "B9A58F", opening=well)
    plate(m, -4., 0., -.117, 52.19, 55.17, .19, 4., "E7D2AD", opening=well)
    for i in range(-20, 14):
        for j in range(-17, 17):
            x, y = 1.50 * (i + .5), 1.5 * (j + .5)
            if (abs(x) < 8.75 and abs(y) < 6.25) or (10.5 < x < 21. and -15. < y < 1.5):
                continue
            tint = shade("E8D9C2", rng.uniform(.83, 1.082))
            m.box((x, y, -.019), (1.491, 1.491, .021), tint, "Stone")
    for s in (-1, 1):
        for i in range(-18, 14):
            m.box((i * 1.45, s * 25.89, .216), (1.442, .336, .491), SAND, "Stone", radius=.022)
    # Infinity pool facing the sea, lifelines at the entry.
    for y in (-15.03, 1.54):
        m.box((15.83, y, -.045), (10.87, .269, .164), SHELL, "Stone", radius=.011)
    for x in (10.51, 21.):
        m.box((x, -6.76, -.048), (.23, 16.58, .165), SHELL, "Stone", radius=.011)
    # Actual geometry beneath the surface is visible through refraction.
    m.box((15.75, -6.75, -1.515), (10.5, 16.5, .16), "79D1DD", "Mosaic")
    for y in (-14.97, 1.47):
        m.box((15.75, y, -.78), (10.5, .056, 1.4), "97E6E3", "Mosaic")
    for x in (10.53, 20.97):
        m.box((x, -6.75, -.78), (.056, 16.5, 1.4), "83DBD9", "Mosaic")
    for step in range(4):
        h = .25 * (4 - step)
        m.box((11.12 + .46 * step, -6.75, -1.435 + h * .5), (.46, 5.67, h), "BFEEE4", "Mosaic")
    m.box((10.738, -6.75, -.855), (.31, 5.67, 1.16), "BAF3EB", "Mosaic")
    for y in (-13.9, -1.103):
        for i in (0., .728):
            m.pipe((10.258, y + i, 0.), (10.258, y + i, .523), .035, "B5BFC1", "Anodised")
            m.pipe((10.258, y + i, .523), (10.965, y + i, .523), .035, "B5BFC1", "Anodised")
            m.pipe((10.965, y + i, .523), (10.965, y + i, -1.194), .035, "B5BFC1", "Anodised")
            m.pipe((10.965, y + i, -1.194), (10.54, y + i, -1.194), .035, "B5BFC1", "Anodised")
        for step in range(4):
            m.box((10.965, y + .364, -.221 - .264 * step), (.136, .727, .049), "D1D9D9", "Anodised", radius=.012)
    # Short cable rails around the pool and seaward promenade.
    for x, y, run in ((21.5, 3., 19), (21.5, -22., 6), (10.36, -15., 2), (10.36, -2., 4)):
        for i in range(run + 1):
            m.pipe((x, y + i, -.014), (x, y + i, .946), .029, "5F8588", "Anodised")
        for h in (.298, .583, .938):
            m.pipe((x, y, h), (x, y + run, h), .019 if h < .9 else .05, TEAK if h > .9 else JET)
    return m


def pool():
    m = Mesh("Pool")
    n, k = 42, 66
    vertices = [(10.5 + i * .25, -15. + j * .25, -.073) for i in range(n + 1) for j in range(k + 1)]
    faces = [(a, a + k + 1, a + k + 2, a + 1) for i in range(n) for j in range(k) for a in (i * (k + 1) + j,)]
    m.add(vertices, faces, MINT, "Pool", True)
    return m


def seabed():
    m = Mesh("Sandbank")
    n = 52
    pts, shades, faces = [], [], []
    for i in range(-n, n + 1):
        for j in range(-n, n + 1):
            x, y = i * (1.4 + (i / 27.) ** 2), j * (1.4 + (j / 27.) ** 2)
            mottling = noise.fractal(V((x * .057, y * .059, 12.1)), 1., 2., 3)
            shelf = max(0., (x * x + y * y) ** .5 - 34. + 11. * mottling)
            depth = 1.65 + .51 * mottling + min(29., .0041 * shelf * shelf)
            pts.append((x, y, -depth))
            shades.append(mix("F6E2B7", "426F69", max(0., min(1., .12 + .74 * mottling))))
            if i > -n and j > -n:
                a, stride = len(pts) - 1, 2 * n + 1
                faces.append((a - stride - 1, a - 1, a, a - stride))
    m.add(pts, faces, SAND, "Stone", True, shades)
    return m


def island(variant):
    rng = random.Random(431 + variant)
    m = Mesh("Headland" + str(variant))
    row, count = 66, 163
    peaks = [(rng.uniform(-.63, .63), rng.uniform(-.25, .25),
              rng.uniform(.19, .514), rng.uniform(3.73, 12.213)) for _ in range(7)]
    points, colors, faces = [], [], []
    for i in range(row):
        d = (i + .056) / (row - 1)
        for j in range(count):
            a = tau * j / count
            radius = d * (1 + .088 * cos(a * 5 - .28) + .16 * sin(a * 3 + .68 + variant) + .041 * cos(a * 13))
            x, y = cos(a) * radius, sin(a) * radius
            rough = noise.fractal(V((x * 2.46, y * 2.385, variant + .283)), 1., 2., 4)
            crags = noise.noise(V((x * 15.67, y * 16.327, variant + .456)))
            h = max(ht * exp(-falloff * ((x - u) ** 2 + (y - v) ** 2)) for u, v, ht, falloff in peaks)
            h += .087 * rough - .014 * abs(crags) + .035
            h *= min(1., (1. - d) * 4.631)
            h -= max(0., d - .9233) * .417
            points.append((x * 111., y * 68., h * 74.))
            if h < .025 + .016 * rough:
                tint = "E7C893"
            elif crags + rough * .631 > .469 or (h < .083 and rough < -.278):
                tint = mix("776254", "C4AD8F", min(.98, h + .221))
            else:
                tint = mix("0E544C", "8CB448", min(.94, max(0., .37 + .52 * rough + .20 * crags)))
            colors.append(shade(tint, rng.uniform(.91, 1.08)))
            if i:
                last = (i - 1) * count
                b, c = last + j, last + (j + 1) % count
                faces.extend([(b, b + count, c), (c, b + count, c + count)])
    faces.append(tuple(range(count)))
    m.add(points, faces, "496843", "Meadow", True, colors)
    # Small, overlapping crowns grow from the bank. Clusters follow the same
    # local slope as the ground, with the sun catching only the upper leaves.
    for _ in range(220):
        j = rng.randrange(count, len(points) - count)
        if 2.2 < points[j][2] < 24.:
            crown = rng.choice(("598D35", "92AE3B", "24905B", "3E995A"))
            for v in (j, j + 1, j - 1, j + count):
                c = V(points[v])
                w = rng.uniform(.96, 2.71)
                m.oval(c - .13 * w * Z, (w, w * .92, w * 1.02), "10503D", "Meadow",
                       11, 7, variance=.08, tint=crown)
    return m


def beacon():
    """Limestone breakwater and a small working harbour light."""
    m = Mesh("Beacon")
    rng = random.Random(230)
    for i in range(42):
        p = V((rng.uniform(-3.2, 2.8), rng.uniform(-15., 14.), -.41))
        radius = rng.uniform(1.3, 2.77)
        m.oval(p, (radius * .88, radius, radius * .71), "565A62", "Meadow",
               9, 5, variance=.33, tint=rng.choice(("C5B5A1", "B29E8A", "948F85")))
    def drum(a, b, r, colour, r2=None):
        m.pipe(a * Z, b * Z, r, colour, "Paint", 18, top=r2)
    drum(-.6, 1.88, 3., "857971")
    drum(1.78, 2.18, 3.08, SAND)
    drum(2.18, 6.23, 2.18, SHELL, 1.78)
    drum(6.23, 8.09, 1.78, "FF6233", 1.59)
    drum(8.09, 11.76, 1.59, SHELL, 1.25)
    drum(11.76, 12.33, 1.25, DEEP, 1.86)
    drum(12.33, 12.58, 1.94, SHELL)
    drum(12.58, 13.18, 1.22, "F45632")
    drum(13.18, 14.63, 1.15, "286074")
    drum(14.63, 15.05, 1.39, "F45632")
    drum(15.05, 15.87, 1.41, "E64826", .15)
    drum(15.7, 16.75, .07, DEEP)
    for i in range(12):
        a = V((cos(i * tau / 12), sin(i * tau / 12), 0.))
        b = V((cos((i+1) * tau / 12), sin((i+1) * tau / 12), 0.))
        m.pipe(a * 1.84 + Z * 12.56, a * 1.84 + Z * 13.59, .047, DEEP, n=5)
        m.pipe(a * 1.84 + Z * 13.59, b * 1.84 + Z * 13.59, .055, DEEP, n=6)
        m.pipe(a * 1.16 + Z * 13.15, a * 1.16 + Z * 14.66, .05, BRASS, n=5)
    return m


def sea():
    m = Mesh("Lagoon")
    n = 93
    surf = "128996"
    pts, shades, faces = [], [], []
    for i in range(-n, n + 1):
        for j in range(-n, n + 1):
            x, y = i * (1 + abs(i / 31.) ** 2), j * (1 + abs(j / 31.) ** 2)
            depth = min(1., max(0., .0136 * ((x * x + y * y) ** .5 - 23.)))
            tint = mix("27D3B5", "144B83", depth)
            wash = noise.fractal(V((x * .049, y * .08, .428)), 1., 2., 5)
            # The water shader supplies the swell. Retain only the slow,
            # irregular component under the moving surface.
            pts.append((x, y, .047 * wash))
            shades.append(shade(tint, 1. + wash * .58))
            if i > -n and j > -n:
                a, stride = len(pts) - 1, 2 * n + 1
                faces.append((a - stride - 1, a - 1, a, a - stride))
    m.add(pts, faces, surf, "Sea", True, shades)
    return m


def yacht():
    m = Mesh("Catamaran")
    skin = "Catamaran"
    for y in (-1.71, 1.71):
        rows = []
        for z, radius in ((-.41, .116), (.114, .323), (.24, .375), (.65, .534), (.924, .634)):
            rows.append([V((cos(i * tau / 28) * (5.83 + z), y + radius * sin(i * tau / 28), z))
                         for i in range(28)])
        m.loft(rows[:3], DEEP, skin, True)
        m.loft(rows[2:], SHELL, skin, True)
        out = 1. if y > 0 else -1.
        for x in (-3., -2.46, -1.92, 2.09, 2.63, 3.17):
            m.pipe((x, y, .601), (x, y + out * .541, .601), .12, DEEP, skin, n=10)
        for x in (-4.42, -2.63, -.77, 1.09, 2.96, 4.07):
            m.pipe((x, y * 1.21, 1.13), (x, y * 1.21, 1.825), .029, SHELL, skin, n=6)
        m.pipe((-4.42, y * 1.21, 1.825), (4.07, y * 1.21, 1.825), .039, SHELL, skin, n=6)
        for x in (-2., -.68, .64, 1.4):
            m.box((x, y * 1.14, 1.711), (.104, .067, 1.13), SHELL, skin)
    plate(m, -.58, 0., 1.058, 9.56, 4.43, .355, 1.25, SHELL, skin)
    plate(m, -.58, 0., 1.704, 5.91, 3.93, 1.081, 1.35, "174B67", skin)
    plate(m, -.749, 0., 2.36, 6.83, 4.27, .214, 1.5, SHELL, skin)
    m.pipe((.348, 0., .91), (.348, 0., 13.977), .11, SHELL, skin, top=.044)
    m.pipe((.348, 0., 2.815), (-5.43, 0., 3.24), .082, SHELL, skin)
    m.pipe((.348, 0., 10.78), (6.54, 0., .92), .029, SHELL, skin, n=6)
    for direction in (-1, 1):
        h = 13.64 if direction < 0 else 10.53
        def sail(u, v):
            return V((.348 + direction * (.207 + 5.49 * (1 - v) * u), .693 * sin(u * 3.) * (1 - v),
                      2.816 + v * (h - 2.816) + u * .424 * (1 - v)))
        for i in range(8):
            for j in range(11):
                m.quad(*(sail(a / 8., b / 11.05) for a, b in
                         ((i, j), (i + 1, j), (i + 1, j + 1), (i, j + 1))),
                       SHELL if j not in (3, 4, 8) else (APRICOT if direction < 0. else POOL), skin)
    return m
