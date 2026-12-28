"""Local WebKit views. Only the launcher has an action bridge."""
from pathlib import Path
import json
import math
import os
import struct
import sys
import time
import gi

gi.require_version('Gtk', '3.0')
gi.require_version('Gdk', '3.0')
gi.require_version('WebKit2', '4.1')
from gi.repository import Gdk, GLib, Gtk, WebKit2 as WebKit

ROOT = Path(__file__).resolve().parent.parent


def page(name, handler=None):
    manager = WebKit.UserContentManager()
    uri = (ROOT/'web'/name).as_uri()
    if handler:
        manager.connect('script-message-received::ghostor',
                        lambda _, msg: handler(msg.get_js_value().to_string()))
        if not manager.register_script_message_handler('ghostor'):
            raise RuntimeError('Could not connect launcher controls.')
    view = WebKit.WebView.new_with_user_content_manager(manager)
    settings = view.get_settings()
    settings.set_enable_html5_local_storage(False)
    settings.set_enable_page_cache(False)
    settings.set_allow_universal_access_from_file_urls(False)
    settings.set_hardware_acceleration_policy(WebKit.HardwareAccelerationPolicy.NEVER)
    view.connect('context-menu', lambda *_: True)

    def policy(_, decision, kind):
        if kind == WebKit.PolicyDecisionType.NAVIGATION_ACTION:
            if decision.get_navigation_action().get_request().get_uri() == uri:
                return False
        elif kind == WebKit.PolicyDecisionType.RESPONSE:
            return False
        decision.ignore()
        return True

    view.connect('decide-policy', policy)
    return view, uri


def send(view, data, callback=None):
    script = 'window.render(' + json.dumps(data, ensure_ascii=True, allow_nan=False) + ')'
    view.evaluate_javascript(script, -1, None, None, None, callback, None)


class Hud:
    """Read only the bounded HUD area of the per-session frame, never game memory."""
    header = struct.Struct('<IIiiiiI')

    def __init__(self, fd, lifetime):
        import cairo
        self.fd = fd
        self.base = os.fstat(fd).st_size - 32768
        self.lifetime = lifetime
        os.set_inheritable(fd, False)
        os.set_inheritable(lifetime, False)
        GLib.io_add_watch(lifetime, GLib.IO_IN | GLib.IO_ERR | GLib.IO_HUP, self.stop)
        self.window = win = Gtk.Window(type=Gtk.WindowType.POPUP)
        self.window.connect('destroy', self.stop)
        win.set_title('Ghostor HUD')
        screen = win.get_screen()
        visual = screen.get_rgba_visual()
        if not visual or not (screen.is_composited() or os.environ.get('WAYLAND_DISPLAY')):
            raise RuntimeError('No transparent display. Keeping native HUD.')
        win.set_visual(visual)
        win.set_app_paintable(True)
        win.set_accept_focus(False)
        win.set_focus_on_map(False)
        win.set_decorated(False)
        win.set_keep_above(True)
        win.set_skip_taskbar_hint(True)
        win.set_skip_pager_hint(True)
        win.set_default_size(1, 1)
        self.bounds = self.ink = None

        def clear(_, cr):
            cr.save()
            cr.set_operator(cairo.OPERATOR_CLEAR)
            cr.paint()
            cr.restore()
            return False
        win.connect('draw', clear)
        win.connect_after('draw', self.finish_hud)
        self.view, uri = page('hud.html')
        self.view.set_background_color(Gdk.RGBA(0, 0, 0, 0))
        self.view.set_can_focus(False)
        win.add(self.view)
        win.realize()
        win.get_window().set_pass_through(True)
        # Only the input region is empty. A bounding shape would prevent
        # GTK from clearing pixels outside it in the XWayland backing store.
        win.input_shape_combine_region(cairo.Region())
        win.get_window().set_opaque_region(cairo.Region())
        self.view.show()
        self.view.connect('web-process-terminated', self.stop)
        self.view.connect('load-changed', self.loaded)
        self.ready = self.pending = False
        self.last = self.sent_sequence = 0
        self.session = None
        self.needs_paint = True
        self.ack_after_paint = 0
        win.get_frame_clock().connect('after-paint', self.after_paint)
        self.repaints = []
        self.seen = self.last_send = 0.0
        self.geometry = self.previous = self.navigation = None
        self.repaint = False
        self.view.load_uri(uri)
        GLib.timeout_add(16, self.poll_frame)

    def poll_frame(self):
        try:
            return self.poll()
        except (ValueError, GLib.Error, OSError, struct.error) as error:
            print(f'Web HUD unavailable: {error}', file=sys.stderr)
            return self.stop()

    def stop(self, *_):
        self.window.hide()
        Gtk.main_quit()
        return False

    def loaded(self, _, event):
        self.ready = event == WebKit.LoadEvent.FINISHED

    def after_paint(self, *_):
        # JavaScript completion alone doesn't mean a remapped window drew.
        if self.ack_after_paint and self.geometry is not None and self.window.get_mapped():
            os.pwrite(self.fd, struct.pack('<I', self.ack_after_paint), self.base+4)
            self.ack_after_paint = 0
            self.needs_paint = False

    def finish_hud(self, _, cr):
        """Paint the complete background independently of WebKit's dirty tiles."""
        import cairo
        cr.save()
        cr.set_operator(cairo.OPERATOR_CLEAR)
        if self.ink is None:
            # Wait for WebKit to report the correct viewport after remapping.
            cr.paint()
        else:
            # The outer rectangle and the non-overlapping HUD rectangles
            # cancel inside the panels. CLEAR only touches the gaps.
            cr.new_path()
            cr.set_fill_rule(cairo.FILL_RULE_EVEN_ODD)
            cr.rectangle(0, 0, *self.bounds[:2])
            Gdk.cairo_region(cr, self.ink)
            cr.fill()

            # A partial WebKit redraw can discard all background above the
            # header text and below the last row. Clipping alone cannot put
            # those pixels back. Draw the same full arc behind the foreground
            # on every GTK paint, retaining GTK's damage clip.
            x, y, right, bottom = self.bounds[3]
            r = self.radius
            cr.set_operator(cairo.OPERATOR_DEST_OVER)
            Gdk.cairo_set_source_rgba(cr, self.background)
            cr.new_path()
            cr.arc(right - r, y + r, r, -math.pi/2, 0)
            cr.arc(right - r, bottom - r, r, 0, math.pi/2)
            cr.arc(x + r, bottom - r, r, math.pi/2, math.pi)
            cr.arc(x + r, y + r, r, math.pi, 3*math.pi/2)
            cr.close_path()
            cr.fill()
        cr.restore()
        return False

    def update_bounds(self, bounds):
        import cairo
        width, height, radius, panel, entries, color = bounds
        x, y, right, bottom = panel
        w, h = right - x, bottom - y
        if (width, height) != self.geometry[2:] or w <= 0 or h <= 0:
            self.bounds = self.ink = None
            return False
        if bounds == self.bounds:
            return True
        self.background = Gdk.RGBA()
        if not self.background.parse(color):
            self.background = Gdk.RGBA(16/255, 22/255, 29/255, .94)
        self.radius = r = min(max(0, round(radius)), w // 2, h // 2)
        rect = cairo.RectangleInt
        # The four radius-sized squares are reserved for Cairo. Even if
        # WebKit leaves a stale opaque tile there on resize, discard it
        # before drawing the arcs. Header and footer text have this inset.
        boxes = []
        if h > 2*r:
            boxes.append(rect(x, y + r, w, h - 2*r))
        if r and w > 2*r:
            boxes.append(rect(x + r, y, w - 2*r, r))
            boxes.append(rect(x + r, bottom - r, w - 2*r, r))
        # Build a single union first. Neighboring fractional CSS rows can
        # overlap by a pixel when rounded out to physical rectangles.
        boxes.extend(rect(left, top, end - left, base - top)
                     for left, top, end, base in entries if end > left and base > top)
        self.ink = cairo.Region(boxes)
        self.bounds = bounds
        self.repaint = True
        return True

    def applied(self, view, result, *_):
        self.pending = False
        try:
            bounds = json.loads(view.evaluate_javascript_finish(result).to_string())
        except (GLib.Error, ValueError, TypeError):
            return self.stop()
        if self.geometry is not None and time.monotonic()-self.seen < .25:
            valid = self.update_bounds(bounds)
            if not self.window.is_visible():
                self.window.show()
                self.repaint = True
            if not valid or not self.window.get_mapped():
                self.window.queue_draw()
                self.previous = None
                self.ack_after_paint = 0
                self.needs_paint = True
                return False
            if self.needs_paint:
                self.ack_after_paint = self.sent_sequence
                self.repaint = True
            else:
                os.pwrite(self.fd, struct.pack('<I', self.sent_sequence), self.base+4)
            # In software WebKit a partial menu update can leave the opposite
            # corner clear. Invalidate both regions once after navigation.
            if self.repaint:
                self.window.get_window().raise_()
                self.window.queue_draw()
                view.queue_draw()
                self.repaint = False
        return False

    def poll(self):
        now = time.monotonic()
        if now-self.seen > .25 or (self.pending and now-self.last_send > .4):
            self.window.hide()
            self.geometry = None
        buf = os.pread(self.fd, self.header.size, self.base)
        seq, _, x, y, w, h, size = self.header.unpack(buf)
        if seq & 1 or not seq or seq == self.last:
            return True
        if size > 32768-self.header.size:
            return True
        payload = os.pread(self.fd, size, self.base+self.header.size)
        if os.pread(self.fd, 4, self.base) != buf[:4]:
            return True
        self.last = seq
        if w == -1:
            return self.stop()
        if not self.ready or not size or not (0 < w <= 32767 and 0 < h <= 32767):
            self.window.hide()
            self.geometry = None
            return True
        self.seen = now
        if self.pending:
            return True
        remapped = self.geometry != (x, y, w, h)
        if remapped:
            self.window.move(x, y)
            self.window.resize(w, h)
            self.geometry = (x, y, w, h)
            self.previous = self.navigation = None
        retry = bool(self.repaints) and now >= self.repaints[0]
        if self.previous != payload or retry or now-self.last_send >= .14:
            self.last_send = now
            self.sent_sequence = seq
            data = json.loads(payload) if self.previous != payload or retry else None
            if data is not None:
                # Even if the short hidden frame was skipped, the session
                # changes on Resume. Rebuild both widgets after remapping.
                if remapped or data['session'] != self.session:
                    self.needs_paint = True
                    self.ack_after_paint = 0
                    self.bounds = self.ink = None
                    self.session = data['session']
                    self.repaints = [now + .25, now + .9]
                    data['refresh'] = True
                elif retry:
                    # Restack the finished HUD without tearing down unchanged
                    # WebKit rows at 250 ms and 900 ms after a remap.
                    self.repaints.pop(0)
                data['nativeBackground'] = True
                navigation = (data['title'], data['selected'], data['left'], data['active'],
                              data.get('revision'), data.get('armor'))
                self.repaint = retry or data.get('refresh', False) or navigation != self.navigation
                self.navigation = navigation
            self.previous = payload
            self.pending = True
            send(self.view, data, self.applied)
        return True


if __name__ == '__main__':
    hud = Hud(int(sys.argv[1]), int(sys.argv[2]))
    Gtk.main()
