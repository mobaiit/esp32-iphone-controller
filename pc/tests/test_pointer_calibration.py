import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from pointer_calibration import (Calibration, CallbackFrameSource, calibrate,
                                 detect_pointer, fit_axis, fit_residual)


class FitTest(unittest.TestCase):
    def test_exact_line(self):
        ax = fit_axis([200, 400, 600], [210, 410, 610])
        self.assertAlmostEqual(ax.span, 1.0)
        self.assertAlmostEqual(ax.offset, 10.0)
        self.assertAlmostEqual(fit_residual(ax, [200, 400, 600], [210, 410, 610]), 0)

    def test_noisy_points(self):
        ax = fit_axis([200, 400, 600], [102, 198, 301])
        self.assertAlmostEqual(ax.span, 0.4975, places=4)
        self.assertLess(fit_residual(ax, [200, 400, 600], [102, 198, 301]), 2)

    def test_round_trip(self):
        cal = Calibration(fit_axis([200, 400, 600], [210, 410, 610]),
                          fit_axis([200, 400, 600], [105, 205, 305]), 480, 870)
        dx, dy = cal.counts_for_pixel(240, 435)
        self.assertAlmostEqual(cal.x.to_pixel(dx), 240, delta=1)
        self.assertAlmostEqual(cal.y.to_pixel(dy), 435, delta=1)

    def test_invalidate_and_json(self):
        cal = Calibration(fit_axis([200, 600], [210, 610]),
                          fit_axis([200, 600], [105, 305]), 480, 870)
        cal2 = Calibration.from_json(cal.to_json())
        self.assertEqual(cal.counts_for_pixel(240, 435),
                         cal2.counts_for_pixel(240, 435))
        cal.invalidate()
        with self.assertRaises(RuntimeError):
            cal.counts_for_pixel(1, 1)

    def test_bad_input(self):
        with self.assertRaises(ValueError):
            fit_axis([200], [210])
        with self.assertRaises(ValueError):
            fit_axis([200, 200], [1, 2])


def frame_with_dot(w, h, cx, cy, r=3, val=255):
    buf = bytearray(w * h)
    for yy in range(cy - r, cy + r + 1):
        for xx in range(cx - r, cx + r + 1):
            if 0 <= xx < w and 0 <= yy < h:
                buf[yy * w + xx] = val
    return w, h, bytes(buf)


class DetectTest(unittest.TestCase):
    def test_picks_new_position_cluster(self):
        p = detect_pointer(frame_with_dot(100, 100, 10, 10),
                           frame_with_dot(100, 100, 50, 10), direction=(1, 0))
        self.assertAlmostEqual(p[0], 50, delta=1)
        self.assertAlmostEqual(p[1], 10, delta=1)

    def test_no_change(self):
        f = frame_with_dot(50, 50, 10, 10)
        self.assertIsNone(detect_pointer(f, f))


class FakeChannel:
    """模拟固件：home 归零，move 累计 counts，真实落点 = 10 + counts（x）、5 + counts/2（y）。"""
    def __init__(self):
        self.cx = self.cy = 0
        self.commands = []

    def send(self, command):
        self.commands.append(command)
        parts = command.split()
        if parts[0] == "home":
            self.cx = self.cy = 0
        elif parts[0] == "move":
            self.cx += int(parts[1]); self.cy += int(parts[2])
        return "ok"


class CalibrateFlowTest(unittest.TestCase):
    def test_three_point_flow(self):
        ch = FakeChannel()
        frames = CallbackFrameSource(
            lambda: frame_with_dot(800, 400, 10 + ch.cx, 5 + ch.cy // 2))
        cal = calibrate(ch, frames, settle_s=0, sleep=lambda s: None)
        self.assertAlmostEqual(cal.x.span, 1.0, delta=0.05)
        self.assertAlmostEqual(cal.y.span, 0.5, delta=0.05)
        self.assertIn("home", ch.commands)
        self.assertIn("move 200 0", ch.commands)


if __name__ == "__main__":
    unittest.main()
