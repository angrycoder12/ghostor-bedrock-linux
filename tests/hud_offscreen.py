"""Replay HUD frames on a private Xvfb display, without Wine or Minecraft.

xvfb-run -a -s '-screen 0 2048x1200x24 -nolisten tcp' env GHOSTOR_VIRTUAL_DISPLAY=yes python3 -B tests/hud_offscreen.py
"""
from collections import Counter
import json
import os
from pathlib import Path
import struct
import sys
import time

if os.environ.get('GHOSTOR_VIRTUAL_DISPLAY') != 'yes' or os.environ.get('DISPLAY') in (None, ':0', ':0.0'):
    raise SystemExit('Run only under xvfb-run.')
os.environ.update(GDK_BACKEND='x11', GDK_SCALE='1')
# No compositor is required to read alpha from the private 32-bit buffer.
os.environ['WAYLAND_DISPLAY'] = 'ghostor-offscreen'
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from web_views import GLib, Gtk, Hud, Gdk

fd = os.memfd_create('ghostor-hud-check')
os.ftruncate(fd, 32768)
read_end, lifetime = os.pipe()
hud = Hud(fd, read_end)
seq = 0
start = time.monotonic()
data = dict(session=1, title='Ghostor Client', selected=0,
            rows=[[k, '›', 0] for k in ['Combat', 'Visual', 'Movement', 'Player', 'World', 'Misc', 'Gui']],
            left=False, status=[], active=['EntityReach', 'autosprint', 'BlockReach', 'fullbright',
                                            'Ghost Hand', 'Triggerbot', 'ArrayList', 'PlayerESP', 'HideChat', 'Airjump'])
counts = Counter()
errors = []
painted = None


def feed():
    global seq
    seq += 2
    t = time.monotonic() - start
    msg = data.copy()
    w, h = 1920, 1080
    if t >= 2.4:
        msg['selected'] = 6
    if 2.9 <= t < 3.3:
        msg['status'] = ['Crit  Hit now']
    if 3.6 <= t < 3.9:
        w = h = 0
    if t >= 3.9:
        msg['session'] = 2
    if 5.2 <= t < 6.5:
        w, h = 860, 480
    if t >= 5.8:
        msg['left'] = True
    if t >= 7.1:
        msg.update(session=3, selected=12, title='Visual', rows=[['Row '+str(i), 'ON', 0] for i in range(23)])
        w, h = 860, 410
    if t >= 7.6:
        msg.update(selected=22, active=[])
    if t >= 8.2:
        w, h = 1920, 1080
        rows = [[label, 'OFF', 0, 1] for label in
                ('Speed', 'Phase', 'Airjump', 'autosprint', 'Jetpack', 'Speedometer')]
        rows[1][1], rows[3][1] = 'N/A', 'ON'
        msg.update(session=4, title='Movement', rows=rows, selected=4,
                   active=[['autosprint', 'F6'], 'ArrayList'])
        if 8.7 <= t < 9.75:
            rows[4][3] = 2
            rows[5:5] = [['Speed', '10.0 blocks/s', 1, 0], ['Keybind', 'None', 1, 0]]
            if t >= 9.25:
                rows[6][1] = 'Press a key'
                msg.update(selected=6, status=['Esc cancels · Backspace clears'])
    if t >= 10.35:
        # Keep the selection and category fixed as shortcuts change modules
        # elsewhere. Exercise both sides and a toggle with ArrayList hidden.
        step = min(7, int((t-10.35) / .38))
        active = ['ArrayList', ['EntityReach', 'F6'], 'Ghost Hand', 'PlayerESP']
        if step % 2:
            active.append(['Triggerbot', 'G'])
        if step >= 6:
            active = []
        msg.update(session=4, revision=step, rows=data['rows'], title='Ghostor Client',
                   selected=0, active=active, left=False, status=[])
    payload = json.dumps(msg).encode() if w else b''
    # As in Wine, only the reader ever writes the acknowledgement.
    os.pwrite(fd, struct.pack('<I', seq), 0)
    os.pwrite(fd, struct.pack('<iiiiI', 0, 0, w, h, len(payload)) + payload, 8)
    return True


def completed(*_):
    global painted
    painted = hud.bounds if hud.window.get_mapped() and not hud.needs_paint else None


def sample():
    t = time.monotonic() - start
    if t > 13.40:
        Gtk.main_quit()
        return False
    if not hud.window.get_mapped() or not painted or painted is not hud.bounds:
        return True
    w, h, r, panel, entries, *_ = painted
    x, y, right, bottom = panel
    image = Gdk.pixbuf_get_from_window(hud.window.get_window(), 0, 0, min(w, 360), min(h, 450))
    if image is None or not image.get_has_alpha():
        raise ValueError('Expected an ARGB window')
    buf = image.get_pixels()

    def alpha(i, j):
        return buf[image.get_rowstride()*j+i*4+3]

    # Empty outer pixel, blended arc and filled inner pixel on every corner.
    for col, step in ((x, 1), (right-1, -1)):
        for row in (y, bottom-1):
            profile = [alpha(col + step*dx, row) for dx in (0, r-2, r+1, r+13)]
            if not (profile[0] == 0 and 0 < profile[1] < 240 and min(profile[2:]) >= 235):
                errors.append((round(t, 2), 'edge', col, row, profile))
    if alpha(right+5, y+22) or alpha(0, 0):
        errors.append((round(t, 2), 'opaque gap'))
    counts['frames'] += 1
    if 1.3 < t < 2.3:
        counts['delayed repaint'] += 1
    if 2.95 < t < 3.3 and bottom == 273:
        counts['status'] += 1
    if 4.95 < t < 5.2 and hud.session == 2:
        counts['resume'] += 1
    if w == 860 and h == 480:
        counts['resized'] += 1
    if entries and entries[0][0] < right and entries[0][1] >= bottom:
        counts['stacked'] += 1
    if hud.session == 3 and bottom >= h - 12 and not entries:
        counts['scrolled'] += 1
    if hud.session == 4:
        for name, lower, upper, height in [('collapsed', 8.38, 8.7, 208), ('expanded', 8.88, 9.25, 260),
                                            ('binding', 9.43, 9.75, 287), ('closed', 9.93, 10.35, 208)]:
            if lower < t < upper and bottom - y == height:
                counts[name] += 1
                preview = os.environ.get('GHOSTOR_HUD_PREVIEW_DIR')
                if preview and counts[name] == 2:
                    image.savev(str(Path(preview) / ('ghostor-inline-' + name + '.png')), 'png', [], [])
    if 10.50 < t < 13.40:
        step = min(7, int((t-10.35) / .38))
        if (t-10.35) - .38*step > .14:
            stride = image.get_rowstride()
            def ink(left, top, width, height):
                # A dark Cairo background alone cannot pass this check.
                return sum(buf[j*stride+i*4+1] > 145
                           for j in range(top, top+height) for i in range(left, left+width))
            if ink(x+12, y+6, 115, 24) < 35 or ink(x+12, y+42, 95, 22) < 35:
                errors.append((round(t, 2), 'lost title or selection', step))
            expected = 4 + step%2 if step < 6 else 0
            if len(entries) != expected:
                errors.append((round(t, 2), 'stale list', len(entries), expected))
            # Independently check that each active name, the shaded
            # square, and its key text are actually present in the other corner.
            if expected:
                shot = Gdk.pixbuf_get_from_window(hud.window.get_window(), w-260, 0, 260, 160)
                pixels, pitch = shot.get_pixels(), shot.get_rowstride()
                def pixel(i, j):
                    pos = j*pitch + 4*(i-w+260)
                    return pixels[pos:pos+3]
                widths = []
                for index, (l, top, end, base) in enumerate(entries):
                    widths.append((top, end-l))
                    if not (w-260 <= l < end <= w-12 and 0 <= top < base <= 160):
                        errors.append((round(t, 2), 'list outside bounds', index))
                        continue
                    if sum(pixel(i, j)[1] > 145 for j in range(top+3, base-3)
                           for i in range(l+6, end-7)) < 24:
                        errors.append((round(t, 2), 'lost active label', index))
                    # EntityReach has F6, Triggerbot has G. Unbound entries
                    # must not have an empty box or a remnant of a previous one.
                    box = [pixel(i,j) for j in range(top+3,base-3) for i in range(end-23,end-8)]
                    shade = box.count(bytes((39,69,82)))
                    if index in (1,4):
                        if shade < 60 or sum(c[0] > 145 for c in box) < 6:
                            errors.append((round(t, 2), 'key box or text missing', index, shade))
                    elif shade:
                        errors.append((round(t, 2), 'unexpected key box', index))
                if [width for _, width in sorted(widths)] != sorted((width for _, width in widths),reverse=True):
                    errors.append((round(t, 2), 'list order', widths))
                preview = os.environ.get('GHOSTOR_HUD_PREVIEW_DIR')
                if preview and step == 3 and counts['shortcut 3'] == 1:
                    shot.savev(str(Path(preview) / 'ghostor-list-keys.png'), 'png', [], [])
            counts['shortcut '+str(step)] += 1
    return True


def fail_on_exception(*exc):
    sys.__excepthook__(*exc)
    errors.append('GTK callback failed')
    Gtk.main_quit()


sys.excepthook = fail_on_exception
hud.window.get_frame_clock().connect('after-paint', completed)
GLib.timeout_add(16, feed)
GLib.timeout_add(55, sample)
Gtk.main()
print(json.dumps({'samples': counts, 'failures': len(errors), 'examples': errors[:4]}))
if errors or not all(counts['shortcut '+str(i)] for i in range(8)) or counts['frames'] < 60 or not all(counts[k] for k in (
        'delayed repaint', 'status', 'resume', 'resized', 'stacked', 'scrolled',
        'collapsed', 'expanded', 'binding', 'closed')):
    raise SystemExit(1)

