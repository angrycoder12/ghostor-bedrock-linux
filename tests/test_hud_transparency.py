"""Check the HUD alpha channel in memory without a game or desktop window."""
import importlib.util
from pathlib import Path
import unittest


class HudTransparencyTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        path = Path(__file__).resolve().parents[1] / 'tools/web_views.py'
        spec = importlib.util.spec_from_file_location('web_views', path)
        module = importlib.util.module_from_spec(spec)
        try:
            import cairo
            spec.loader.exec_module(module)
        except (ImportError, ValueError) as error:
            raise unittest.SkipTest(f'GTK HUD dependencies unavailable: {error}') from error
        cls.cairo = cairo
        cls.Hud = module.Hud

    def setUp(self):
        # No Gtk.Window here. Updating the geometry must never need an X11
        # bounding shape, even for the temporary viewport on resume.
        self.hud = self.Hud.__new__(self.Hud)
        self.hud.geometry = (0, 0, 1920, 1080)
        self.hud.bounds = self.hud.ink = None
        self.surface = self.cairo.ImageSurface(self.cairo.FORMAT_A8, 1920, 1080)

    def paint(self, bounds):
        valid = self.hud.update_bounds([*bounds, 'rgba(16, 22, 29, .94)'])
        cr = self.cairo.Context(self.surface)
        cr.set_source_rgba(0, 0, 0, 1)
        cr.paint()  # Worst case, a completely opaque backing surface.
        self.hud.finish_hud(None, cr)
        self.surface.flush()
        return valid

    def alpha(self, x, y):
        return self.surface.get_data()[y * self.surface.get_stride() + x]

    def test_menu_and_list_leave_game_visible(self):
        # Two rows overlap at y=35 after rounding their CSS extents.
        bounds = [1920, 1080, 11, [12, 12, 266, 246],
                  [[1803, 12, 1908, 36], [1812, 35, 1908, 59]]]
        self.assertTrue(self.paint(bounds))
        for x, y in ((960, 540), (911, 15), (1805, 45), (12, 12), (265, 12),
                     (12, 245), (265, 245), (109, 246)):
            self.assertEqual(self.alpha(x, y), 0, (x, y))
        for x, y in ((109, 12), (109, 245), (13, 120), (1805, 20), (1850, 35)):
            self.assertEqual(self.alpha(x, y), 255, (x, y))

    def test_missing_background_and_stale_corners(self):
        bounds = [1920, 1080, 11, [12, 12, 266, 246], []]
        # Reproduce both failing WebKit tiles, transparent margins after a
        # refresh and opaque corners from an earlier layout after resizing.
        for opaque in (False, True, False):
            self.assertTrue(self.hud.update_bounds([*bounds, 'rgba(16, 22, 29, .94)']))
            cr = self.cairo.Context(self.surface)
            cr.set_operator(self.cairo.OPERATOR_SOURCE)
            cr.set_source_rgba(0, 0, 0, int(opaque))
            cr.paint()
            self.hud.finish_hud(None, cr)
            self.surface.flush()
            for x, dx in ((12, 1), (265, -1)):
                for y in (12, 245):
                    self.assertEqual(self.alpha(x, y), 0)
                    self.assertTrue(0 < self.alpha(x + dx*9, y) < 240)
                    self.assertIn(self.alpha(x + dx*10, y), range(220, 241))
                    if not opaque:
                        self.assertIn(self.alpha(x + dx*24, y), (239, 240))
            self.assertEqual(self.alpha(960, 540), 0)

    def test_resume_resize_and_removing_list(self):
        original = [1920, 1080, 11, [12, 12, 266, 246], [[1803, 12, 1908, 36]]]
        self.assertTrue(self.paint(original))
        self.assertFalse(self.paint([1, 1, 11, [0, 0, 1, 1], []]))
        self.assertEqual(self.alpha(109, 120), 0)
        self.assertTrue(self.paint(original))
        self.assertEqual(self.alpha(109, 120), 255)
        self.assertTrue(self.paint([1920, 1080, 11, [12, 12, 266, 140], []]))
        self.assertEqual(self.alpha(109, 200), 0)
        self.assertEqual(self.alpha(1850, 20), 0)
        self.assertEqual(self.alpha(12, 139), 0)
        self.assertEqual(self.alpha(109, 139), 255)
