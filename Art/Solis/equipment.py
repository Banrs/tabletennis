"""The playing kit. Origin at the centre of the floor under the net."""
from math import sin, cos, tau, pi
from geometry import Mesh, X, Y, Z, V, shade

INK = "132438"
TRIM = "304862"
CHALK = "F4F6E8"
BRIGHT = "FFD857"
STEEL = "91A2AA"
BLACK = "12202A"
RED = "FF5434"


def table():
    m = Mesh("Competition")
    # Competition top, edge band and inlaid line tape.
    m.box((0, 0, .745), (2.740, 1.525, .030), "104A99", "Playing", radius=.0035)
    m.box((0, 0, .699), (2.691, 1.474, .065), INK, radius=.006)
    m.box((0, 0, .665), (2.68, 1.47, .006), "2B88A0")
    # The 3 mm centre line is woven into the enamel in the Playing shader.
    # A separate strip of geometry here disappears at game-camera distances.
    for s in (-1, 1):
        m.panel((s * 1.36, 0, .7605), Z, Y, .02, 1.525, CHALK, "Playing")
        m.panel((0, s * .7525, .7605), Z, Y, 2.70, .02, CHALK, "Playing")
        m.panel((1.371 * s, 0, .754), s * X, Z, 1.522, .0095, CHALK)
        m.panel((0, .763 * s, .754), s * Y, Z, 2.738, .0095, CHALK)
        m.panel((s * 1.346, 0, .706), s * X, Z, 1.44, .002, "558193")
        m.crest((s * 1.347, -s * .476, .688), s * X, Z, .052, BRIGHT)
        m.label("SOLIS", (s * 1.347, -s * .385, .689), s * X, Z, .022, CHALK, True)
        m.label("PRO    /    25", (s * 1.347, s * .543, .689), s * X, Z, .017, "AFD4D8")
        m.crest((.92 * s, -.738 * s, .694), -s * Y, Z, .068, BRIGHT)
        m.label("SOLIS", (1.04 * s, -.738 * s, .695), -s * Y, Z, .030, CHALK, True)
        # Powder-coated square section frame. End braces, bolts and a folding hinge.
        x = s * 1.061
        m.box((x, 0, .174), (.071, 1.214, .06), TRIM, radius=.007)
        m.box((1.026 * s, 0, .511), (.041, 1.056, .043), INK, radius=.004)
        m.box((.415 * s, 0, .223), (.046, 1.049, .042), TRIM, radius=.004)
        for v in (-1, 1):
            y = v * .544
            # Two offset scissor arms overlap on the same axle, each with
            # its own attachment lug on the underside and wheel frame.
            def pivot(px, z, radius=.012):
                m.pipe((s * px, v * .496, z), (s * px, v * .583, z), radius, TRIM, "Anodised", 12)
                m.pipe((s * px, v * .58, z), (s * px, v * .589, z), radius * 1.05, STEEL, "Anodised", 6, smooth=False)

            m.beam((x + s * .035, y, .148), (x - s * .067, y, .656), .054, .055, TRIM, radius=.005)
            m.box((1.075 * s, y, .258), (.083, .068, .048), "1C3242", radius=.004)
            m.box((1.118 * s, y, .257), (.004, .069, .021), BRIGHT)
            m.beam((s * .18, v * .508, .634), (s * .658, v * .508, .192), .035, .036, STEEL, "Anodised", radius=.003)
            m.beam((s * .999, y, .639), (s * .415, y, .220), .035, .047, "36526A", radius=.005)
            m.beam((x, y, .181), (.348 * s, y, .181), .044, .049, TRIM, radius=.005)
            for px, z in ((.180, .634), (.999, .639), (.415, .220), (.658, .192)):
                m.box((s * px, v * .539, z), (.076, .086, .073), INK, radius=.006)
                pivot(px, z)
            m.pipe((s * .535, v * .485, .306), (s * .535, v * .581, .306), .033, INK, n=20)
            m.pipe((s * .535, v * .58, .306), (s * .535, v * .582, .306), .021, BRIGHT, n=20)
            pivot(.535, .306, .014)
            pivot(1.061, .18)
            for xx in (x, .422 * s):
                # The curved tyre clears the fork bridge and just touches the floor.
                m.pipe((xx, y, .118), (xx, y, .161), .020, STEEL, "Anodised")
                m.box((xx, y, .116), (.084, .084, .019), TRIM, radius=.005)
                m.pipe((xx, y - .026, .051), (xx, y + .026, .051), .051, BLACK, "Rubber", 24)
                for a in (-1, 1):
                    m.pipe((xx, y + a * .025, .051), (xx, y + a * .029, .051), .036, TRIM, "Anodised", 16)
                    m.box((xx, y + a * .034, .081), (.028, .009, .08), STEEL, "Anodised", radius=.002)
                    m.pipe((xx, y + a * .022, .051), (xx, y + a * .041, .051), .011, INK, "Anodised", 10)
                m.box((xx + .049 * s, y, .119), (.044, .053, .012), RED, radius=.003)
    return m


def net():
    m = Mesh("Net")
    for side in (-1, 1):
        y = side * .912
        # A 25.5 mm lip is all the space between the frame and the outer
        # edge of the top. The whole pad fits inside it, under the upper jaw.
        stud = side * .7495
        m.box((0, side * .83, .765), (.046, .19, .010), BLACK, radius=.002)
        m.box((0, side * .842, .715), (.042, .044, .102), INK, radius=.004)
        m.box((0, side * .802, .671), (.046, .122, .013), TRIM, radius=.003)
        m.pipe((0, stud, .616), (0, stud, .722), .005, STEEL, "Anodised", n=12)
        m.pipe((0, stud, .661), (0, stud, .682), .009, INK, "Anodised", n=6, smooth=False)
        m.pipe((0, stud, .716), (0, stud, .724), .006, STEEL, "Anodised", top=.011)
        m.pipe((0, stud, .723), (0, stud, .7305), .011, BLACK, "Rubber", n=16)
        m.pipe((-.027, stud, .623), (.027, stud, .623), .003, "CBD6DA", "Anodised")
        for end in (-1, 1):
            m.pipe((.022 * end, stud, .623), (.027 * end, stud, .623), .0046, INK)
        m.pipe((0, y, .727), (0, y, .916), .0145, INK, "Anodised", 14)
        m.pipe((0, y, .907), (0, y, .92), .0157, BRIGHT, n=14)
        m.box((0, side * .889, .833), (.017, .024, .15), "263B51", "Cloth", radius=.0025)
        for z in (.787, .884):
            m.pipe((0, y - .023, z), (0, y + .023, z), .0041, "B9CBD0", "Anodised", 7)
        m.box((side * .015, y, .811), (.006, .035, .044), "264D72", radius=.002)
        m.crest((side * .019, y, .811), X * side, Z, .025, CHALK)
    m.box((0, 0, .9055), (.004, 1.799, .014), CHALK, "Cloth", radius=.001)
    m.pipe((0, -.899, .912), (0, .899, .912), .001, CHALK, "Cloth", n=6)
    m.box((0, 0, .763), (.004, 1.8, .004), INK, "Cloth")
    # The translucent weave integrates the coverage of each strand in screen
    # space. Thin opaque tubes crawl across the picture during a camera pan.
    m.panel((0., 0., .8315), X, Z, 1.76, .137, "142E43", "Mesh")
    return m


def paddle():
    m = Mesh("MatchPaddle")
    # Rigid grip about local zero. Forehand normal +X, blade up +Z.
    axis = Z * .149
    def disc(left, right, r, tint, look):
        m.pipe(axis + left * X, axis + right * X, r, tint, look, 80, smooth=False)
    disc(-.003, .003, .094, "E6BE81", "Timber")
    for s in (-1, 1):
        disc(.0012 * s, .00195 * s, .0941, "613623", "Timber")
        disc(.003 * s, .0048 * s, .0939, "EFB463", "Rubber")
        disc(.0048 * s, .0075 * s, .0938, "D72139" if s == 1 else "171B25", "Rubber")
        m.label("S P", (.00765 * s, 0, .215), X * s, Z, .007, "902239" if s == 1 else "333741", True, "Rubber")
    # Veneer flares from the wooden handle to the throat.
    def ring(z, wide, depth):
        return [V((depth * cos(i * tau / 20.), wide * sin(i * tau / 20.), z)) for i in range(20)]
    m.loft([ring(.023, .014, .005), ring(.043, .020, .004),
            ring(.056, .037, .0035), ring(.077, .055, .003)], "E7B670", "Timber")
    m.loft([ring(z, w, d) for z, w, d in [(-.055, .014, .0119), (-.052, .0157, .0133), (-.046, .0156, .0132),
            (-.020, .0137, .0129), (.018, .0135, .0123), (.044, .0151, .0128), (.054, .0155, .009)]],
           "885836", "Timber", True)
    for side in (-1, 1):
        for a in (-1, 1):
            m.beam((side * .0117, a * .007, -.05), (side * .0116, a * .006, .046), .0028, .0023, "E5BA78", "Timber")
        m.box((.0127 * side, 0., -.002), (.0022, .0062, .096), "222A40", "Timber", radius=.0008)
        m.crest((.0139 * side, 0., -.029), X * side, Z, .006, BRIGHT)
    m.pipe(-Z * .056, -Z * .055, .0116, INK, n=18)
    return m


def ball():
    m = Mesh("MatchBall")
    m.oval((0, 0, 0), (.027, .027, .027), "FFFCED", "Pearl", n=44, rows=24)
    # A tiny registration mark makes spin visible in the hand.
    m.crest((.0271, 0, 0), X, Z, .007, "3E5367")
    for x in (-.0025, 0, .0025):
        m.oval((.02692, x, -.0032), (.00025, .00064, .0007), "F87D34", n=7, rows=4)
    return m
