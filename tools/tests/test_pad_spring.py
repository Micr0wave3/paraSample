"""Force and strain of the pad's legs, calculated for the dimensions in case/common.scad.

Each leg is a pair of mirrored 45 degree zigzag strips on one flat foot. A strip is treated as a
chain of straight beams with bending, stretching and shear. Its top moves straight down with the
pad; its foot stays flat, and either grips the board or slides on it without friction.
"""
import math
import unittest

from tools.tests.test_case import fact, part_columns

SOFT, STIFF = 20.0, 50.0        # MPa: tensile modulus of printed 95A TPU
POISSON = 0.45
LEGS, STRIPS = 4, 2


def solve(matrix, values):
    rows = [row[:] + [v] for row, v in zip(matrix, values)]
    for i in range(len(rows)):
        p = max(range(i, len(rows)), key=lambda r: abs(rows[r][i]))
        rows[i], rows[p] = rows[p], rows[i]
        for r in range(len(rows)):
            if r != i:
                f = rows[r][i] / rows[i][i]
                rows[r] = [a - f * b for a, b in zip(rows[r], rows[i])]
    return [row[-1] / row[i] for i, row in enumerate(rows)]


def strip(path, thick, wide, modulus, travel, grips, steps=200):
    """(vertical force, largest strain) of one strip. path runs from the foot to the pad."""
    area, inertia = wide * thick, wide * thick ** 3 / 12
    shear = modulus / (2 * (1 + POISSON))
    (x0, z0), sections = path[0], []
    flex = [[0.0] * 3 for _ in range(3)]            # for a sideways force, an upward force, a moment
    for (xa, za), (xb, zb) in zip(path, path[1:]):
        length = math.hypot(xb - xa, zb - za)
        c, s = (xb - xa) / length, (zb - za) / length
        for k in range(steps):
            f = (k + 0.5) / steps
            bend = (-(za + f * (zb - za) - z0), xa + f * (xb - xa) - x0, 1.0)
            pull, cut = (c, s, 0.0), (-s, c, 0.0)
            sections.append((bend, pull))
            for i in range(3):
                for j in range(3):
                    flex[i][j] += length / steps * (
                        bend[i] * bend[j] / (modulus * inertia) + pull[i] * pull[j] / (modulus * area)
                        + 1.2 * cut[i] * cut[j] / (shear * area))
    if grips:
        load = solve(flex, [0, travel, 0])
    else:
        load = [0.0, *solve([row[1:] for row in flex[1:]], [travel, 0])]

    def dot(v):
        return abs(sum(a * b for a, b in zip(v, load)))
    strain = max(dot(m) * thick / 2 / (modulus * inertia) + dot(n) / (modulus * area) for m, n in sections)
    return load[1], strain


def leg_path():
    """Middle line of one strip, from the foot to the pad's tab."""
    a, z0, z1 = fact("leg_a"), fact("foot_t"), fact("leg_top")
    out = (z1 - z0) / 2
    return [(a, z0), (a + out, z0 + out), (a, z1)]


def pad_force(modulus, grips, path=None, thick=None):
    path = path or leg_path()
    force, strain = strip(path, thick or fact("leg_t"), fact("leg_w"), modulus, fact("pad_rest_gap"), grips)
    return LEGS * STRIPS * force, strain


class PadSpring(unittest.TestCase):
    def test_solver_against_a_known_beam(self):
        """A level beam, clamped and guided: F = 12 E I d / L^3; thin, so shear hardly counts."""
        force, _ = strip([(0, 0), (20, 0)], 0.5, 2, 30, 0.1, True)
        self.assertAlmostEqual(force, 12 * 30 * (2 * 0.5 ** 3 / 12) * 0.1 / 20 ** 3, delta=force * 0.01)

    def test_force_does_not_depend_on_friction(self):
        for modulus in (SOFT, STIFF):
            grips, slides = pad_force(modulus, True)[0], pad_force(modulus, False)[0]
            self.assertLess(abs(grips - slides) / slides, 0.3, (grips, slides))

    def test_a_straight_leaning_leg_would_be_noticed(self):
        """The first design: 24 degrees from upright. It locked when its feet could not slide."""
        old = [(13.7, 0), (11.7, 4.5)]
        self.assertGreater(pad_force(30, True, old)[0] / pad_force(30, False, old)[0], 3)

    def test_force_to_close_the_gap(self):
        self.assertGreaterEqual(pad_force(SOFT, False)[0], 0.3)
        self.assertLessEqual(pad_force(STIFF, True)[0], 1.0)

    def test_strain_is_low(self):
        """TPU stretches by several hundred percent before it breaks; stay far below."""
        for grips in (True, False):
            self.assertLess(pad_force(30, grips)[1], 0.04)

    def test_weight_is_carried_without_closing_the_gap(self):
        solid = sum(e - s for spans in part_columns("pad").values() for s, e in spans) * 0.4 ** 2
        weight = solid * 1.22e-6 * 9.81                                     # N, solid TPU
        self.assertLess(weight / pad_force(SOFT, False)[0], 0.5)

    def test_printed_legs_have_the_calculated_thickness(self):
        """Half way out a vertical ray meets both 45 degree halves of a strip."""
        (a, _), (peak, _), _ = leg_path()
        for part, foot in (("pad", fact("foot_r")), ("pad_sub", fact("sub_foot_r"))):
            seen = 0
            for (x, y), spans in part_columns(part).items():
                along, across = sorted((abs(x), abs(y)))
                if abs(across - foot) < 0.5 and abs(along - (a + peak) / 2) < 0.5:
                    seen += 1
                    self.assertEqual(len(spans), 3, "tab, upper and lower half")
                    for start, end in spans[1:]:
                        self.assertAlmostEqual((end - start) / math.sqrt(2), fact("leg_t"), delta=0.02)
            self.assertGreater(seen, 20, part)


if __name__ == "__main__":
    unittest.main()
