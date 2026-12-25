"""Court markings, powder-coated backstops and timber spectator terraces."""
import random
from math import sin, cos, pi
from geometry import V, X, Y, Z, Mesh, shade, mix
from equipment import STEEL, BRIGHT, CHALK, BLACK

FIR = "135054"
POOL = "2A9C96"
MINT = "78DBC1"
APRICOT = "FE723C"
CLOUD = "E9EADE"
OAK = "B57B4E"
JET = "243844"
CEMENT = "A39F95"
# The terracotta run-off is slightly lower than the teal playing area.
APRON = -.0035


def hardcourt():
    m = Mesh("Hardcourt")
    m.box((0, 0, APRON - .1475), (19., 14., .295), "C97655", "Court", radius=.04)
    m.box((0, 0, -.014), (11.1, 6.2, .028), "16878D", "Court", radius=.002)
    # A quiet playing field, darker inside the perimeter. The line breaks echo
    # the meeting of the two halves without drawing another table on the floor.
    m.panel((0, 0, .0004), Z, Y, 9.60, 5.18, "095E74", "Court")
    for s in (-1, 1):
        m.panel((0, 3.09 * s, .001), Z, Y, 11.10, .04, CLOUD, "Court")
        m.panel((5.54 * s, 0, .001), Z, Y, .04, 6.15, CLOUD, "Court")
        for v in (-1, 1):
            m.panel((s * 2.49, v * 2.59, .0009), Z, Y, 4.62, .022, "80C6B5", "Court")
            m.panel((s * 4.8, v * 1.77, .0009), Z, Y, .022, 1.62, "98C4B4", "Court")
            m.panel((s * 4.79, v * 2.25, .001), Z, Y, .044, .68, CHALK, "Court")
            m.panel((s * 4.54, v * 2.58, .001), Z, Y, .46, .044, CHALK, "Court")
            for i in range(4):
                x = s * (4.43 - .14 * i)
                y = v * 2.84
                m.quad((x - .04, y - .12, .001), (x + .04, y - .12, .001),
                       (x + .18, y + .12, .001), (x + .10, y + .12, .001),
                       BRIGHT if i == 0 else MINT, "Court")
        m.panel((0, s * 2.70, .001), Z, Y, .045, .78, CHALK, "Court")
        m.crest((4.8 * s, 0, .001), Z, X * s, .84, MINT, "Court")
        m.crest((-1.21 * s, 2.82 * s, .0013), Z, s * Y, .36, MINT, "Court")
        m.label("S O L I S", (s * 1.25, s * 2.82, .0013), Z, Y * s, .18, "A4DBC7", True, "Court")
        # Perimeter drain and the cast curb.
        m.box((0, s * 4.345, .012), (13.98, .158, .047), "455D60", "Anodised")
        for k in range(-83, 84):
            m.panel((k * .082, s * 4.345, .036), Z, Y, .037, .12, "202D34", "Paint")
        m.box((0, s * 4.56, .067), (14.28, .225, .17), CEMENT, "Stone", radius=.018)
    return m


def surf(m, front, length, base, height, seed):
    """A continuous two-colour wave woven around the barrier skirts."""
    def level(t, layer):
        roll = sin(t * 2.58 * pi + seed) + .28 * cos(t * 5.35 * pi + .38)
        return base + height * (.205 + .088 * roll + layer * (.23 + .118 * sin(t * 2 * pi - .71)))

    count = round(length * 18.)
    for k in range(count):
        a, b = k / count, (k + 1) / count
        ya, yb = (.5 - a) * length, (.5 - b) * length
        for layer, colour in enumerate(("136371", "0D465B")):
            h0, h1 = level(a, layer), level(b, layer)
            l0 = level(a, 0) if layer else base
            l1 = level(b, 0) if layer else base
            rim = mix(colour, "29838B", .33 * (1. - layer))
            m.quad((front, ya, l0), (front, yb, l1), (front, yb, h1), (front, ya, h0),
                   colour, "Cloth", [colour, colour, rim, rim])
            if layer:
                m.quad((front, ya, h0), (front, yb, h1), (front, yb, h1 + .006), (front, ya, h0 + .006),
                       "277382", "Cloth")


def ballast(m, y):
    """Weighted socket for the fixed end screen. -X is the playing side."""
    first = len(m.points)
    w, x = .167, .045
    length = .286
    m.box((x, y, APRON + .011), (length, w, .022), "111E27", "Rubber", radius=.007)
    m.box((x, y, APRON + .030), (length - .009, w - .007, .023), "213545", "Anodised", radius=.007)
    m.box((-.008, y, .049), (.151, w - .009, .067), "183642", "Rubber", radius=.009)
    m.box((-.007, y, .081), (.137, w - .024, .017), "347279", "Anodised", radius=.005)
    m.beam((.017, y, .139), (x + .108, y, .029), .027, .024, JET, radius=.005)
    if abs(min(p[2] for p in m.points[first:]) - APRON) > .0001:
        raise ValueError(f"{m.name} pedestal at {y} is off the apron")


def scrim():
    # A low padded 6.7 m module facing -X. Leave gaps at the ends for the entrances.
    m = Mesh("Windbreak")
    for k in (-3.36, -1.68, 0., 1.68, 3.36):
        m.pipe((0., k, .039), (0., k, 1.255), .037, JET, "Anodised", n=10)
        m.pipe((0., k, 1.25), (0., k, 1.265), .042, "42616B", "Anodised", n=12)
        for h in (.15, 1.22):
            m.pipe((0., k, h), (0., k, h + .038), .041, "7E9994", "Anodised", n=8)
    m.box((-.043, 0, .64), (.039, 6.72, 1.13), "0B344B", "Cloth", radius=.015)
    surf(m, -.064, 6.60, .13, .97, .032)
    m.box((-.049, 0, 1.196), (.042, 6.72, .047), "145A6B", "Cloth", radius=.009)
    m.box((-.052, 0, .104), (.03, 6.72, .06), "123846", "Cloth", radius=.006)
    for i in range(-11, 12):
        for z in (.122, 1.187):
            m.pipe((-.075, i * .3, z), (-.068, i * .3, z), .011, STEEL, "Anodised", n=7)
    for s in (-1., 1.):
        for i in range(2):
            at = V((-.066, s * (3.16 - .13 * i), .65))
            offset = Y * (-s * .34)
            m.quad(at - Z * .511, at - Z * .511 - Y * .067,
                   at + Z * .511 - Y * .067 + offset, at + Z * .511 + offset, (MINT, POOL)[i], "Cloth")
        m.box((-.024, s * 3.354, .672), (.109, .126, 1.26), "183B4A", "Rubber", radius=.03)
        m.box((-.025, s * 3.354, 1.27), (.115, .129, .061), APRICOT, "Rubber", radius=.018)
    m.crest((-.068, 2.31, .662), -X, Z, .48, BRIGHT, "Cloth")
    m.label("SOLIS", (-.068, 1.64, .723), -X, Z, .201, "D5F2DF", True, "Cloth")
    m.label("R A C Q U E T   C L U B", (-.068, 1.64, .499), -X, Z, .064, "A6D3CA", False, "Cloth")
    m.label("C O U R T", (-.068, -1.49, .72), -X, Z, .116, "94CDC3", False, "Cloth")
    m.panel((-.068, -1.98, .674), -X, Z, .018, .414, POOL, "Cloth")
    m.label("01", (-.068, -2.34, .69), -X, Z, .367, "CDDED6", True, "Cloth")
    m.points = [V((x, y, .726 * z)) for x, y, z in m.points]
    for k in (-3.354, -1.68, 0., 1.68, 3.354):
        ballast(m, k)
    return m


def trestle(m, y):
    """Portable board, 403 mm transverse rail with rubber end stops.

    The post is welded into the rail. The fabric starts above the joint so
    there is a visible length of round tube between the hem and the foot.
    """
    inner, outer = -.133, .270
    z = APRON + .021
    first = len(m.points)
    m.beam((inner, y, z), (outer, y, z), .039, .035, "263D49", "Paint", radius=.005)
    rail_top = max(p[2] for p in m.points[first:])
    for end in (inner, outer):
        m.box((end, y, z), (.031, .046, .042), "142530", "Rubber", radius=.005)
    if abs(min(p[2] for p in m.points[first:]) - APRON) > .0001:
        raise ValueError(f"{m.name} rail at {y} is off the apron")
    start = len(m.points)
    m.pipe((0, y, z), (0, y, .81), .0165, JET, "Anodised", n=14)
    if rail_top - min(p[2] for p in m.points[start:]) < .012:
        raise ValueError(f"{m.name} pole at {y} is not seated in its rail")
    m.pipe((0., y, z + .012), (0., y, z + .032), .023, "172F39", "Rubber", n=14, top=.019)
    m.beam((.005, y, .116), (.103, y, z + .01), .014, .014, JET, radius=.003)
    m.pipe((0, y, .794), (0, y, .825), .020, APRICOT, "Rubber", n=12)


def side_barrier(mark=False):
    m = Mesh("Sideline" if not mark else "SidelineSun")
    for y in (-1.407, 1.407):
        trestle(m, y)
    m.box((0., 0., .452), (.034, 2.805, .706), "0B344B", "Cloth", radius=.016)
    surf(m, -.018, 2.77, .118, .58, 2.1 if mark else 0.)
    m.panel((-.018, 0, .785), -X, Z, 2.74, .019, POOL, "Cloth")
    if mark:
        m.crest((-.020, 0., .471), -X, Z, .653, BRIGHT, "Cloth")
    else:
        m.label("S O L I S", (-.020, 0., .476), -X, Z, .255, "C8E7DB", True, "Cloth")
    return m


def stands():
    m = Mesh("Bleachers")
    rng = random.Random(18)
    # Sun-bleached glulam planks above ventilated steel risers.
    for i in range(4):
        x, z = i * .78, .35 + i * .377
        m.box((x, 0, .5 * z), (.777, 6.36, z), "556669", "Stone", radius=.022)
        for j in range(6):
            m.box((x - .324 + j * .129, 0., z + .024), (.121, 6.38, .047),
                  shade(OAK, rng.uniform(.84, 1.22)), "Timber", radius=.007)
        m.box((x - .4, 0., z - .044), (.023, 6.36, .038), "BFD2C4")
        for j in range(12):
            y = (j - 5.5) * .51
            if j in (2, 3):
                continue
            m.beam((x + .09, y, z + .053), (x + .11, y, z + .335), .1, .177, JET)
            c = shade(("2B7F82", "F08852", "275972", "365D69")[(j // 4 + i // 2) % 4], rng.uniform(.88, 1.19))
            m.box((x + .04, y, z + .342), (.417, .463, .084), c, radius=.035)
            m.beam((x + .227, y, z + .325), (x + .316, y, z + .69), .467, .066, c, radius=.03)
            m.box((x + .256, y, z + .645), (.012, .244, .039), shade(c, 1.28), radius=.005)
    for s in (-1, 1):
        for j in range(5):
            x = j * .78 - .38
            z = j * .377 + .32
            m.pipe((x, s * 3.24, z - .25), (x, s * 3.24, z + .86), .023, JET, "Anodised")
        for h in (.65, 1.17):
            m.pipe((-.38, s * 3.24, h), (2.76, s * 3.24, h + 1.515), .027, STEEL, "Anodised")
    for y in range(-3, 4):
        m.box((2.755, y, 2.05), (.055, .055, 1.08), JET, radius=.006)
    for h in (1.94, 2.51):
        m.pipe((2.754, -3.25, h), (2.754, 3.25, h), .029, STEEL, "Anodised")
    return m


def mast():
    m = Mesh("Floodlight")
    m.box((0, 0, .23), (.404, .404, .475), "B2ABA3", "Stone", radius=.045)
    m.pipe((0, 0, .42), (0, 0, 6.84), .105, "536974", "Anodised", 14, top=.067)
    m.pipe((0, 0, .42), (0, 0, 2.22), .125, "24585A", "Rubber", 12)
    for h in (1.963, 2.058, 2.156):
        m.pipe((0, 0, h), (0, 0, h + .042), .127, BRIGHT, "Cloth", 12)
    m.box((0., 0, 6.762), (.119, 1.694, .088), JET, "Anodised", radius=.016)
    for y in (-.611, 0., .611):
        m.box((0., y, 6.967), (.256, .516, .38), JET, radius=.041)
        m.box((-.126, y, 6.967), (.041, .469, .331), STEEL, "Anodised", radius=.009)
        for dy in (-.15, -.05, .05, .15):
            for dh in (-.1, 0, .1):
                m.pipe((-.153, y + dy, 6.967 + dh), (-.16, y + dy, 6.967 + dh), .041, CLOUD, "Lamp", 8)
    return m


def banner(tint, index):
    m = Mesh("ClubFlag" + str(index))
    m.box((0., 0, .093), (.462, .462, .18), JET, "Rubber", radius=.04)
    m.pipe((0., 0, .134), (0., 0, 4.462), .027, STEEL, "Anodised", 12)
    m.pipe((0., 0., 4.437), (0., .967, 4.437), .021, BLACK, "Anodised")
    # Woven pennant attached along the top with a tensioned inner edge.
    def point(i, j):
        u, v = i / 13., j / 8.
        return V((-.025 + .053 * u * sin(6. * u + 1.4 * v), .027 + .902 * u, .775 + 3.65 * v + .31 * u * (1 - v)))
    for i in range(13):
        for j in range(8):
            m.quad(point(i + 1, j), point(i, j), point(i, j + 1), point(i + 1, j + 1),
                   CHALK if j == 0 else tint, "Pennant")
    m.crest((-.09, .495, 3.93), -X, Z, .658, CHALK, "Pennant")
    m.label("SOLIS", (-.09, .481, 2.47), -X, -Y, .424, CHALK, True, "Pennant")
    return m
