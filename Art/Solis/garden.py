"""Bent coconut palms and coastal planting, modelled as real silhouettes."""
import random
from math import sin, cos, tau, pi
from mathutils import noise
from geometry import V, X, Y, Z, Mesh, shade, mix, yaw
from terrace import plate
from park import MINT, CLOUD, APRICOT

def radial(angle):
    return V((cos(angle), sin(angle), 0))


def palm(index):
    m = Mesh("Palm" + str(index))
    rng = random.Random(18 + 21 * index)
    height, lean = ((7.45, 1.63), (5.26, .62), (9.78, 2.33))[index]
    # Tapered, slightly crooked trunk with raised old leaf scars.
    def spine(t):
        return V((lean * (t * (1.22 - .22 * t)), .166 * sin(6 * t), height * t))
    def girth(t):
        return .23 - .094 * t + .20 * max(0., 1 - 8 * t) ** 2 + .049 * max(0., 9 * t - 8.)
    count = round(height / .127)
    for j in range(-1, count):
        start, end = j / count, (j + 1) / count
        r = girth(start)
        m.pipe(spine(start), spine(end), r, shade("986E4B", rng.uniform(.76, 1.22)),
               "Timber", n=10, top=r - .012, smooth=False, caps=False)
        m.pipe(spine(start), spine(start + .0028), r + .0031, "735240", "Timber", n=10,
               top=r + .009, caps=False)
    origin = spine(1.)
    for i in range(9):
        m.oval(origin + radial(2.41 * i) * .21 + Z * rng.uniform(-.31, .04), (.138, .152, .179),
               rng.choice(("6E7B2B", "BC8C36", "C09235", "895029")), "Foliage", 8, 5)
    # Long quills, feathered and slightly ragged. Successively steeper leaves
    # in the crown make each tree readable both from above and at court level.
    for i in range(19):
        direction = radial(i * 2.4 + rng.uniform(-.16, .16))
        normal = Z.cross(direction)
        t = i / 18.
        length = (3.04 + 1.09 * sin(pi * t) - 1.37 * t * t) * rng.uniform(.86, 1.07)
        arch = rng.uniform(1.47, 2.06)
        rise = rng.uniform(-.14, .30) + t * 3.54
        twist = rng.uniform(-.57, .57)
        base = mix("126447", "80B333", t ** 1.7)
        light = mix("49A047", "D3D846", t ** 1.37)
        def branch(u):
            return origin + direction * (u * length) + Z * (u * (rise - arch * u)) + normal * (twist * u * u)
        for j in range(11):
            u = j / 11.
            m.pipe(branch(u), branch(u + 1. / 11.), .037 - u * .026, "9B9D44", "Foliage",
                   n=5, top=.034 - u * .026, caps=False)
        for s in (-1., 1.):
            for j in range(28):
                u = .041 + j * .0332 + rng.uniform(0., .009)
                width = (.143 + (.58 - .29 * u ** 2) * sin(u * pi) ** .6) * rng.uniform(.75, 1.24)
                bend = normal * s * width + direction * (.19 + u * .259) - Z * width * rng.uniform(.34, 1.27)
                a, b = branch(u), branch(min(u + .042, 1.))
                c = (a + b) * .5
                d = bend * .526 + Z * (.147 * sin(pi * u) + .05)
                tint = shade(mix(base, light, rng.uniform(.12, .54)), rng.uniform(.82, 1.24))
                vertices = [a, b, c + d - (b - a) * .467, c + d + (b - a) * .369,
                            c + bend, c + d + Z * .042]
                m.add(vertices, [(0, 1, 5), (5, 1, 3), (2, 0, 5), (2, 5, 4), (4, 5, 3)], base, "Foliage",
                      shades=[shade(base, .53), base, tint, tint, mix(light, tint, .42), shade(tint, 1.19)])
    return m


def planter():
    m = Mesh("Planter")
    plate(m, 0, 0, .324, 1.21, 4.18, .708, .53, "EAD9BA")
    plate(m, 0, 0, .09, 1.228, 4.23, .132, .55, "64797B", "Anodised")
    plate(m, 0, 0, .683, 1.29, 4.26, .12, .557, CLOUD)
    plate(m, 0, 0, .739, 1.04, 4.04, .041, .46, "593D2C")
    rng = random.Random(37)
    for i in range(9):
        leaves(m, V((rng.uniform(-.26, .26), -1.62 + i * .405 + rng.uniform(-.09, .09), .76)), rng.uniform(1.02, 1.42), rng)
    for i in range(14):
        bird(m, V((rng.uniform(-.40, .40), -1.74 + i * .268 + rng.uniform(-.07, .07), .757)), rng.uniform(.86, 1.22), rng)
    return m


def leaves(m, at, size, rng):
    """A clump of broad, arching blades. Each one is a single smooth curve with a paler tip."""
    fresh = rng.choice(("3E9E48", "2F9558", "57AC45", "2A9468"))
    for i in range(13):
        t = i / 13.
        heading = radial(i * 2.4 + at.y * 7.)
        side = Z.cross(heading)
        length = size * rng.uniform(.74, 1.08)
        rise, out = length * (.30 + t * .80), length * (.86 - t * .56)
        tint = shade(mix(fresh, "8CC94A", t * .45), rng.uniform(.90, 1.10))
        middle, across, normals, dyes = [], [], [], []
        for k in range(9):
            u = k / 8.
            # Up on the stalk, then over and down under its own weight.
            c = at + heading * out * (u + .16 * u * u) + Z * (rise * (1.75 * u - 1.02 * u * u))
            middle.append(c)
            across.append(side * length * (.012 + .150 * sin(pi * u ** .82) ** .72 if k < 8 else .001))
            slope = heading * out * (1. + .32 * u) + Z * rise * (1.75 - 2.04 * u)
            normals.append(slope.cross(side).normalized() * .75 + Z * .5 + heading * .2)
            dyes.append(mix(shade("1B5A3C", .9), tint, min(1., .10 + 1.25 * u)) if u < .8 else shade(tint, 1. + .55 * (u - .8)))
        if normals[2].z < 0.:
            normals = [-n for n in normals]
        m.blade(middle, across, normals, dyes)


def bird(m, start, size, rng):
    """Bird of paradise. A beak, a fan of warm petals and one blue tongue, big enough to read as a flower."""
    direction = radial(rng.uniform(0., tau))
    side = Z.cross(direction)
    knee = start + size * (.10 * direction + .55 * Z)
    bud = start + size * (.26 * direction + Z)
    m.pipe(start, knee, .017, "4F8A3A", "Foliage", 7, top=.014)
    m.pipe(knee, bud, .014, "5C9440", "Foliage", 7, top=.013)
    def petal(reach, wide, colour, lift, roll=0.):
        tip = bud + reach * size
        middle = [bud.lerp(tip, u) + Z * lift * size * sin(pi * u) for u in (0., .2, .45, .7, .9, 1.)]
        flat = side * cos(roll) + (tip - bud).normalized().cross(side) * sin(roll)
        across = [flat * wide * size * w for w in (.30, .82, 1., .74, .34, .02)]
        face = (tip - bud).cross(flat).normalized()
        face = face if face.z >= 0. else -face
        dyes = [shade(colour, .74 + .34 * u) for u in (0., .2, .45, .7, .9, 1.)]
        m.blade(middle, across, [face * .8 + Z * .4] * 6, dyes)
    # The beak is solid. The petals each roll a different way, so some of them always show their face.
    beak = direction * .31 + Z * .03
    m.pipe(bud - beak * size * .06, bud + beak * size * .38, .022 * size, "9FAE3F", "Foliage", 8, top=.026 * size)
    m.pipe(bud + beak * size * .38, bud + beak * size, .026 * size, "D2485C", "Foliage", 8, top=.002)
    for j, c in enumerate(("FF7426", "FF8E2E", "FFA436", "FFBE42")):
        petal(direction * (.17 - .09 * j) + side * rng.uniform(-.05, .05) + Z * (.18 + .035 * j), .046, c, .02, (.75, -.75, .55, -.55)[j])
    petal(direction * .25 + Z * .11, .026, "5557C6", .03, .5)


def hedge():
    """Oleander. Rounded crowns under one layer of broad leaves, sunlit on top and deep green underneath."""
    m = Mesh("Oleander")
    rng = random.Random(246)
    crowns = []
    for i in range(8):
        r = rng.uniform(.53, .70)
        crowns.append((V((rng.uniform(-.24, .24), -1.72 + i * .49 + rng.uniform(-.08, .08), rng.uniform(.46, .74))), r))
    for i, (c, r) in enumerate(crowns):
        warm = rng.choice(("86BE43", "74B843", "9AC74A", "66B24C"))
        m.oval(c, (r * .90, r * .90, r * .88), "17513F", "Foliage", 16, 10, tint=mix("17513F", warm, .55))
        count = 250
        for k in range(count):
            z = 1. - 1.72 * (k + .5) / count
            d = (radial(2.39996 * k) * (1. - z * z) ** .5 + Z * z).normalized()
            p = c + d * r * rng.uniform(.86, .95)
            if p.z < .03 or any((p - o).length < q * .84 for j, (o, q) in enumerate(crowns) if j != i):
                continue
            wild = V((rng.uniform(-1., 1.), rng.uniform(-1., 1.), rng.uniform(-1., 1.))) * .34
            along = (d * .48 + Z * .62 + wild).normalized()
            across = along.cross(d).normalized()
            length = r * rng.uniform(.34, .46)
            sun = min(1., max(0., .5 + .5 * d.z + .22 * (p.z - .7))) * rng.uniform(.86, 1.10)
            tint = mix("1F7046", warm, min(1., sun))
            middle = [p + along * length * u + d * length * (.20 * sin(pi * u) + .10 * u) - Z * length * .20 * u * u for u in (0., .28, .60, .86, 1.)]
            wide = [across * length * w for w in (.05, .20, .25, .15, .006)]
            face = d * .86 + Z * .20
            m.blade(middle, wide, [face] * 5, [shade(tint, q) for q in (.62, .86, 1., 1.08, 1.13)])
        for k in range(6):
            d = (radial(rng.uniform(0., tau)) + Z * rng.uniform(.10, 1.1)).normalized()
            p = c + d * r * 1.13
            if any((p - o).length < q * 1.06 for j, (o, q) in enumerate(crowns) if j != i):
                continue
            blossom(m, p, d, rng.uniform(.088, .112), rng.choice(("FF5C74", "FF7C7A", "FF9C92")), rng)
    return m


def blossom(m, at, out, size, colour, rng):
    """Five round petals, cupped a little, round a yellow eye."""
    u = out.cross(Z if abs(out.z) < .9 else X).normalized()
    v = out.cross(u)
    spin = rng.uniform(0., tau)
    for j in range(5):
        a = spin + tau * j / 5.
        away, across = u * cos(a) + v * sin(a), v * cos(a) - u * sin(a)
        middle = [at + away * size * q + out * size * h for q, h in ((.08, 0.), (.45, .10), (.80, .24), (1., .27))]
        m.blade(middle, [across * size * w for w in (.10, .40, .44, .20)], [out - away * .25] * 4,
                [shade(colour, q) for q in (.72, .94, 1.06, 1.12)])
    m.oval(at + out * size * .10, (size * .17,) * 3, "F5A72C", "Foliage", 8, 5, tint="FFD75A")


def coastal_rock():
    m = Mesh("Shore")
    rng = random.Random(442)
    for i in range(23):
        c = V((rng.uniform(-1.4, 1.41), rng.uniform(-3.652, 3.657), rng.uniform(-.27, .33)))
        r = rng.uniform(.57, 1.289)
        m.oval(c, (r, r * .79, r * .86), "826955", "Stone", 9, 5, variance=.61, tint="C5B492")
    return m
