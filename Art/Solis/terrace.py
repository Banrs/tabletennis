"""Solis beach club. Cantilevered galleries, pool deck and shade structures."""
import random
from math import pi, cos, sin, tau
from geometry import X, Y, Z, V, Mesh, mix, shade, yaw
from park import APRICOT, POOL, MINT, JET, CLOUD
from equipment import BRIGHT, STEEL, CHALK

SHELL = "F7EBD9"
SAND = "DABFA2"
TEAK = "C68657"
DEEP = "0B4254"
GLAZE = "286777"
BRASS = "BD8550"


def plate(m, x, y, z, length, width, thick, radius, face, layer="Stone", opening=None):
    """A rounded rectangle with filleted top edges, in plan."""
    def contour(offset, h):
        return [V((x + dx * (length * .5 - radius) + (radius - offset) * cos(i * pi / 2 + k * pi / 24),
                   y + dy * (width * .5 - radius) + (radius - offset) * sin(i * pi / 2 + k * pi / 24), h))
                for i, (dx, dy) in enumerate(((1, 1), (-1, 1), (-1, -1), (1, -1))) for k in range(13)]
    edge = min(.026, thick * .28)
    rings = [contour(edge, z - thick * .5), contour(0., z - thick * .5 + edge),
             contour(0., z + thick * .5 - edge), contour(edge, z + thick * .5)]
    m.loft(rings, face, layer, True, caps=opening is None)
    if opening is None:
        return
    # Triangulate each rounded corner to the corresponding corner of the
    # opening. Neither slab may cap the pool, including its lower face.
    x0, x1, y0, y1 = opening
    inside = []
    for i, outer in enumerate((rings[0], rings[-1])):
        hole = [V((a, b, outer[0].z)) for a, b in ((x1, y1), (x0, y1), (x0, y0), (x1, y0))]
        inside.append(hole[::-1])
        n = len(outer)
        corners = n // 4
        faces = []
        for k in range(4):
            a = k * corners
            faces.extend((a + j, a + j + 1, n + k) for j in range(corners - 1))
            faces.append((a + corners - 1, (a + corners) % n, n + (k + 1) % 4, n + k))
        m.add(outer + hole, faces if i else [f[::-1] for f in faces], face, layer)
    m.loft(inside, face, layer, caps=False)


def facade(m, height, wide, x, center, sill, count, rng):
    # Reflect the sky toward the top of the panels, keep interiors dark.
    gap = wide / count
    for i in range(count):
        y = center - wide * .5 + gap * (i + .5)
        tint = shade(GLAZE, rng.uniform(.8, 1.24))
        lower, upper = shade(tint, .44), mix(tint, "8CD2DA", .44)
        corners = [V((x, y + s * gap * .5, sill + height * h))
                   for s, h in ((1, 0), (-1, 0), (-1, 1), (1, 1))]
        m.quad(*corners, tint, "Glaze", [lower, lower, upper, upper])
        m.box((x - .022, y - .5 * gap, sill + height * .5), (.09, .058, height), JET, "Anodised")
        if i % 3 == 1:
            m.pipe((x - .079, y - gap * .4, sill + .85), (x - .079, y - gap * .4, sill + 1.39),
                   .022, BRASS, "Anodised", n=7)


def entrance(m):
    """Shaded reception behind the return court. Front of building is -X."""
    # The entry canopy carries the lettering on a solid fascia and the
    # brass sun on two risers, in front of the first balcony.
    m.box((-8.257, 0., 3.11), (.234, 5.76, .728), DEEP, radius=.061)
    m.box((-8.27, 0., 2.77), (.216, 5.68, .047), BRASS, "Anodised", radius=.014)
    m.label("S O L I S", (-8.379, 0., 3.107), -X, Z, .439, SHELL, layer="Lamp")
    for side in (-1, 1):
        m.box((-8.377, side * 1.936, 3.104), (.014, 1.26, .026), "D9A566", "Anodised")
        m.box((-8.006, side * .417, 4.141), (.057, .072, .604), DEEP, "Anodised")
    m.pipe((-8.14, 0., 4.51), (-8.005, 0., 4.51), .792, DEEP, n=48, smooth=False)
    m.crest((-8.144, 0., 4.514), -X, Z, 1.281, "FFD870", "Lamp")

    # Doors sit just inside the colonnade. Keep the lit pendants to the
    # sides so the ball crosses a quiet background in the second view.
    m.box((-5.24, 0., 1.72), (.116, 4.82, 3.51), "9E6644", "Timber")
    m.box((-5.356, 0., 1.68), (.139, 2.56, 3.41), "1B585C", "Paint", radius=.038)
    m.box((-5.796, 0., .462), (.591, 2.98, .974), TEAK, "Timber", radius=.04)
    m.box((-5.832, 0., .968), (.672, 3.04, .083), SAND, "Stone", radius=.029)
    for side in (-1, 1):
        for i in range(7):
            m.box((-5.36, side * (1.34 + .15 * i), 1.70), (.095, .064, 3.4), "DCA476", "Timber")
        m.box((-5.94, side * 2.3, 1.69), (1.52, .084, 3.47), TEAK, "Timber")
        for y, height in ((1.44, 2.27), (1.81, 2.56)):
            m.pipe((-5.887, side * y, height), (-5.887, side * y, 3.427), .013, BRASS, "Anodised")
            m.oval((-5.887, side * y, height), (.158, .158, .183), "FFC471", "Lamp")
        for y in (1.08, 2.29):
            m.box((-6.52, side * y, 1.69), (.112, .048, 3.45), BRASS, "Anodised")
        for y, width in ((.54, 1.043), (1.685, 1.163)):
            m.panel((-6.53, side * y, 1.693), -X, Z, width, 3.421, "68BFBD", "Glass")
        m.pipe((-6.645, .124 * side, .854), (-6.645, .124 * side, 1.546), .021, "F9D193", "Anodised")
        for z in (.902, 1.499):
            m.pipe((-6.647, .124 * side, z), (-6.523, .124 * side, z), .018, BRASS, "Anodised")
    m.box((-6.52, 0., 1.707), (.067, .033, 3.451), BRASS, "Anodised")
    m.box((-6.52, 0., 2.795), (.106, 4.63, .073), BRASS, "Anodised")
    m.box((-6.39, 0., .005), (2.27, 4.64, .054), SAND, "Stone", radius=.014)


def hotel():
    m = Mesh("Hotel")
    rng = random.Random(782)
    plate(m, 0, 0, 1.97, 10., 30., 4.34, 2., SAND)
    for floor in range(6):
        z = 4.17 + floor * 3.26
        # Deep cascading balconies with gently staggered ends.
        span = 30. - max(floor - 2, 0.) * 2.42
        shift = -.6 * max(floor - 2, 0.)
        plate(m, 0, shift, z - .05, 13.1, span + .51, .42, 2.28, SHELL)
        plate(m, 0, shift, z - .304, 12.87, span + .34, .115, 2.12, TEAK, "Timber")
        plate(m, 0, shift, z + 1.43, 8.92, span - 2.1, 3.06, .99, SAND)
        bays = int((span - 4.) / 4.1)
        for k in range(bays):
            w = (span - 3.8) / bays
            y = shift + (k - .5 * (bays - 1)) * w
            facade(m, 2.6, w - .17, -4.49, y, z + .19, 4, rng)
            m.box((-5.04, y + .5 * w, z + 1.57), (1.69, .175, 2.87), SHELL, "Stone", radius=.042)
            m.box((-6.225, y, z + .69), (.037, w - .06, .975), "71B6B5", "Glass")
            m.box((-6.252, y, z + 1.19), (.056, w, .065), SHELL, "Anodised", radius=.01)
            m.box((-6.22, y + w * .5, z + .687), (.07, .07, .994), "8EB6B9", "Anodised")
            if (floor + k * 3) % 4:
                for i in range(7):
                    m.box((-6.067, y + w * .5 - i * .14 - .12, z + 1.57),
                          (.22, .081, 2.897), shade(TEAK, rng.uniform(.72, 1.13)), "Timber", yaw(-22.))
        for side in (-1, 1):
            end = shift + side * (.5 * span - .58)
            for i in range(4):
                m.box(((i - 1.5) * 2.02, end, z + 1.47), (1.92, .04, 2.58), GLAZE, "Glaze")
                m.box(((i - 1.5) * 2.02 + .97, end, z + 1.48), (.088, .42, 2.612), SHELL)
            m.box((0, end + side * .466, z + .70), (8.4, .09, 1.06), "6FBAAF", "Glass")
    plate(m, 0, -1.8, 23.68, 13.64, 23.4, .48, 2., SHELL)
    plate(m, 0, -1.8, 23.98, 13.38, 23.19, .12, 2., TEAK, "Timber")
    plate(m, 0, -1.8, 24.76, 5., 7., 1.96, .57, SAND)
    facade(m, 3.74, 26., -5.051, 0., .03, 20, rng)
    for y in (-13., -7., -2.6, 2.6, 7., 13.):
        m.pipe((-6.55, y, -.08), (-6.55, y, 3.91), .254, SHELL, "Stone", n=18)
    plate(m, -5.76, 0, 3.56, 5.43, 11.6, .36, 1.39, TEAK, "Timber")
    plate(m, -5.81, 0, 3.73, 5.47, 11.65, .35, 1.44, SHELL)
    entrance(m)
    return m


def pavilion():
    m = Mesh("Lounge")
    rng = random.Random(91)
    plate(m, 0, 0, .114, 8.4, 13.6, .262, 1., SAND)
    plate(m, .72, .4, 1.78, 4.91, 10., 3.3, 1.04, DEEP)
    plate(m, 0, 0, 3.96, 8.81, 14.36, .34, 2.09, SHELL)
    plate(m, 0, 0, 3.61, 8.76, 14.29, .26, 2.04, SHELL)
    plate(m, 0, 0, 3.76, 8.67, 14.18, .247, 1.97, BRASS, "Anodised")
    plate(m, 0, 0, 3.425, 8.49, 14.03, .12, 1.94, TEAK, "Timber")
    facade(m, 2.95, 8.37, -1.78, .4, .251, 8, rng)
    for s in (-1., 1.):
        for x in (-2.84, 2.87):
            m.pipe((x, s * 5.11, .24), (x, s * 5.11, 3.486), .155, SHELL, "Stone", n=20)
        for i in range(38):
            x = -1.143 + .104 * i
            m.box((x, .4 + s * 4.996, 1.791), (.067, .174, 3.09),
                  shade(TEAK, rng.uniform(.73, 1.28)), "Timber", yaw(-15))
        for i in range(14):
            m.box((-3.31, s * (5.068 - i * .117), 1.787), (.22, .059, 3.09),
                  shade(TEAK, rng.uniform(.69, 1.26)), "Timber", yaw(-25))
        m.crest((.83, .4 + s * 5.138, 1.902), Y * s, Z, 1.78, SHELL)
    # Fluted bar with stone counter and drop lights.
    plate(m, -2.259, 0., .764, 1.25, 6.42, 1.04, .32, DEEP)
    plate(m, -2.314, 0., 1.327, 1.38, 6.65, .112, .329, SHELL)
    for k in range(-31, 32):
        m.pipe((-2.885, k * .091, .25), (-2.885, k * .091, 1.275), .036, "24847C", "Paint", n=8)
    for i in range(25):
        h, y = rng.uniform(.18, .32), rng.uniform(-2.93, 2.93)
        c = rng.choice((DEEP, CHALK, "CD4131", "F59F3A", "1A646A"))
        m.pipe((-2.179, y, 1.39), (-2.179, y, 1.39 + h), .047, c, "Glaze", top=.031)
    for y in (-2.5, -1.25, 0., 1.25, 2.5):
        m.pipe((-2.4, y, 2.42), (-2.4, y, 3.44), .012, JET)
        m.oval((-2.4, y, 2.438), (.183, .183, .241), "FFCC7B", "Lamp")
        m.pipe((-3.427, y, .25), (-3.427, y, .96), .045, BRASS, "Anodised", n=10)
        m.pipe((-3.427, y, .25), (-3.427, y, .31), .19, JET, n=16)
        m.pipe((-3.427, y, .91), (-3.427, y, 1.013), .223, APRICOT, "Cloth", n=22)
    # Halo letters on spacers, visible above the bar.
    m.box((-3.802, 0., 3.269), (.11, 4.41, .665), DEEP, "Paint", radius=.052)
    m.crest((-3.865, 1.62, 3.27), -X, Z, .724, BRIGHT)
    m.label("S O L I S   /   B A R", (-3.865, -.378, 3.27), -X, Z, .30, SHELL)
    return m


def shade_sail():
    m = Mesh("SunSail")
    def corner(u, v):
        a, b = (u - .5) * 2, (v - .5) * 2
        return V((a * (2.8 + .368 * (b * b - 1)), b * (3.6 + .454 * (a * a - 1)),
                  3.91 - .744 * a * b + .2 * a + .13 * b))
    n = 16
    for i in range(n):
        for j in range(n):
            m.quad(*(corner(a / n, b / n) for a, b in ((i, j), (i + 1, j), (i + 1, j + 1), (i, j + 1))),
                   "F8E2B5", "Cloth")
    for a in (0, 1):
        for b in (0, 1):
            tip = corner(a, b)
            pole = tip + V((.292 * (2 * a - 1), .292 * (2 * b - 1), .166))
            m.pipe((pole.x, pole.y, -.09), pole, .083, SHELL, "Anodised", 12)
            m.pipe(pole + .11 * Z, pole - .311 * Z, .092, "4794A1", "Anodised")
            m.pipe(tip, pole, .024, JET, "Anodised")
        for i in range(n):
            m.pipe(corner(a, i / n), corner(a, (i + 1) / n), .022, APRICOT, n=6)
            m.pipe(corner(i / n, a), corner((i + 1) / n, a), .022, APRICOT, n=6)
    return m


def sunbed():
    m = Mesh("Lounger")
    for y in (-.312, .312):
        m.box((0., y, .295), (2.05, .061, .092), TEAK, "Timber", radius=.01)
        for x in (-.845, .845):
            m.beam((x, y, .025), (x * .786, y, .296), .035, .065, JET, radius=.009)
        m.beam((.24, y, .328), (.909, y, .928), .051, .055, TEAK, "Timber", radius=.014)
    m.box((-.397, 0., .391), (1.268, .737, .14), SHELL, "Cloth", radius=.066)
    m.beam((.199, 0., .416), (.82, 0., .983), .734, .141, SHELL, "Cloth", radius=.061)
    m.beam((.602, 0., .936), (.768, 0., 1.081), .561, .105, POOL, "Cloth", radius=.045)
    m.box((-.612, .124, .48), (.449, .62, .04), POOL, "Cloth", radius=.016)
    for d in (-.792, -.731, -.486):
        m.box((d, .124, .505), (.028, .623, .01), MINT, "Cloth")
    return m


def umbrella():
    m = Mesh("Parasol")
    m.pipe((0, 0, .01), (0, 0, .126), .36, "DDD0BF", "Stone", 24)
    m.pipe((0, 0, .12), (0, 0, 2.644), .038, TEAK, "Timber", 12)
    def rim(i):
        return V((cos(i * tau / 10.), sin(i * tau / 10.), 0)) * 1.86 + Z * 2.053
    for i in range(10):
        a, b = rim(i), rim(i + 1)
        tip = 2.649 * Z
        mid = .5 * (a + b) + .058 * Z
        m.add([tip, a, mid, b], [(0, 1, 2), (0, 2, 3)], "FFAD63" if i % 2 == 0 else "F97A46", "Cloth")
        m.pipe(tip, a, .018, SHELL, "Cloth", n=7)
        m.pipe(Z * 1.817, a * .54 + tip * .46, .015, TEAK, "Timber", n=7)
        m.quad(a, mid, mid - Z * .058, a - Z * .058, SHELL, "Cloth")
        m.quad(mid, b, b - Z * .058, mid - Z * .058, SHELL, "Cloth")
    m.pipe((0., 0., 2.62), (0., 0., 2.73), .061, BRASS, "Anodised")
    return m
