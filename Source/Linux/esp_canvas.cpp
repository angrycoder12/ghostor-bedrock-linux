#include "../Mod/src/integration/EspFrame.hpp"
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/Xrender.h>
#include <X11/extensions/shape.h>
#include <cairo/cairo-xlib.h>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {
using namespace utility::integration::esp;
using Clock = std::chrono::steady_clock;

class Canvas {
    Display* display_{};
    Window window_{};
    Colormap colors_{};
    Visual* visual_{};
    Pixmap buffer_{};
    GC copy_{};
    cairo_surface_t* surface_{};
    int x_{}, y_{}, width_{}, height_{};
    bool visible_{};
    std::uint32_t refresh_{};
    unsigned raises_left_{};
    Clock::time_point raise_at_{};

    void release_buffer() {
        if (surface_) cairo_surface_destroy(surface_);
        if (buffer_) XFreePixmap(display_, buffer_);
        surface_ = nullptr;
        buffer_ = 0;
    }

    static void exclude(cairo_t* cr, Rect r, int width, int height) {
        if (r.right <= r.left || r.bottom <= r.top || r.left < 0 || r.top < 0 ||
            r.right > width || r.bottom > height) return;
        cairo_rectangle(cr, 0, 0, width, height);
        cairo_rectangle(cr, r.left, r.top, r.right-r.left, r.bottom-r.top);
        cairo_clip(cr);
    }

public:
    ~Canvas() {
        if (!display_) return;
        release_buffer();
        if (copy_) XFreeGC(display_, copy_);
        if (window_) XDestroyWindow(display_, window_);
        if (colors_) XFreeColormap(display_, colors_);
        XCloseDisplay(display_);
    }
    bool open() {
        display_ = XOpenDisplay(nullptr);
        if (!display_) return false;
        const auto screen = DefaultScreen(display_);
        const auto root = RootWindow(display_, screen);
        char manager[64]{};
        std::snprintf(manager, sizeof(manager), "_NET_WM_CM_S%d", screen);
        // Xwayland delegates compositing to Wayland. On plain X11, do not
        // risk covering the game with an opaque window without a compositor.
        if (!std::getenv("WAYLAND_DISPLAY") &&
            !XGetSelectionOwner(display_, XInternAtom(display_, manager, False))) return false;
        int major{}, minor{};
        XVisualInfo info{};
        if (!XShapeQueryVersion(display_, &major, &minor) || major < 1 || (major == 1 && minor < 1) ||
            !XMatchVisualInfo(display_, screen, 32, TrueColor, &info)) return false;
        visual_ = info.visual;
        const auto format = XRenderFindVisualFormat(display_, visual_);
        if (!format || format->type != PictTypeDirect || !format->direct.alphaMask) return false;
        colors_ = XCreateColormap(display_, root, visual_, AllocNone);
        XSetWindowAttributes attributes{};
        attributes.colormap = colors_;
        attributes.override_redirect = True;
        window_ = XCreateWindow(display_, root, 0, 0, 1, 1, 0, 32, InputOutput, visual_,
            CWColormap | CWBorderPixel | CWBackPixel | CWOverrideRedirect, &attributes);
        XStoreName(display_, window_, "Ghostor PlayerESP");
        XGCValues gc{};
        gc.graphics_exposures = False;
        copy_ = XCreateGC(display_, window_, GCGraphicsExposures, &gc);
        XWMHints hints{};
        hints.flags = InputHint;
        hints.input = False;
        XSetWMHints(display_, window_, &hints);
        XShapeCombineRectangles(display_, window_, ShapeInput, 0, 0, nullptr, 0, ShapeSet, Unsorted);
        XSync(display_, False);
        return true;
    }

    void hide() {
        if (!visible_) return;
        XUnmapWindow(display_, window_);
        XFlush(display_);
        visible_ = false;
    }
    bool visible() const { return visible_; }

    bool draw(const Frame& frame, const std::vector<Line>& lines) {
        const int w = frame.width, h = frame.height;
        if (lines.empty() || w <= 0 || h <= 0 || w > 32767 || h > 32767 ||
            frame.x < -32768 || frame.x > 32767 || frame.y < -32768 || frame.y > 32767) {
            hide();
            return true;
        }
        const bool resize = w != width_ || h != height_;
        if (resize) {
            release_buffer();
            buffer_ = XCreatePixmap(display_, window_, w, h, 32);
            surface_ = cairo_xlib_surface_create(display_, buffer_, visual_, w, h);
            if (cairo_surface_status(surface_) != CAIRO_STATUS_SUCCESS) return false;
            width_ = w;
            height_ = h;
        }
        auto* cr = cairo_create(surface_);
        cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
        cairo_paint(cr);
        cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
        cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
        exclude(cr, frame.navigation, w, h);
        exclude(cr, frame.list, w, h);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        for (const auto& line : lines) {
            if (!(line.x1>=0 && line.x1<=w && line.x2>=0 && line.x2<=w &&
                  line.y1>=0 && line.y1<=h && line.y2>=0 && line.y2<=h)) continue;
            cairo_move_to(cr, line.x1, line.y1);
            cairo_line_to(cr, line.x2, line.y2);
        }
        const double stroke = std::clamp(h / 650., 1.5, 3.);
        cairo_set_line_width(cr, stroke + 1.7);
        cairo_set_source_rgba(cr, .01, .05, .08, .8);
        cairo_stroke_preserve(cr);
        cairo_set_line_width(cr, stroke);
        cairo_set_source_rgb(cr, .28, .92, 1.);
        cairo_stroke(cr);
        const auto ok = cairo_status(cr) == CAIRO_STATUS_SUCCESS;
        cairo_destroy(cr);
        if (!ok) return false;

        // Only present the finished pixmap. No edge has its own X window or
        // independently scheduled move, erase or paint operation.
        cairo_surface_flush(surface_);
        if (resize || x_ != frame.x || y_ != frame.y) {
            x_ = frame.x;
            y_ = frame.y;
            XMoveResizeWindow(display_, window_, x_, y_, w, h);
        }
        // A world transition or teleport can raise the game over a mapped
        // canvas without changing its geometry. Restack once with fresh data
        // and twice while the loading screen settles, without taking focus.
        const auto now = Clock::now();
        if (!visible_ || refresh_ != frame.refresh) {
            if (visible_) XRaiseWindow(display_, window_);
            else XMapRaised(display_, window_);
            refresh_ = frame.refresh;
            raises_left_ = 2;
            raise_at_ = now + std::chrono::milliseconds(300);
        } else if (raises_left_ && now >= raise_at_) {
            XRaiseWindow(display_, window_);
            --raises_left_;
            raise_at_ = now + std::chrono::milliseconds(900);
        }
        XCopyArea(display_, buffer_, window_, copy_, 0, 0, w, h, 0, 0);
        visible_ = true;
        XFlush(display_);
        return true;
    }
};

int run(Header* shared, int lifetime) {
    Canvas canvas;
    if (!canvas.open()) {
        std::fputs("PlayerESP needs composited X11/XWayland, a 32-bit alpha visual and Shape 1.1.\n", stderr);
        return 1;
    }
    if (write(STDOUT_FILENO, "1", 1) != 1) return 1;
    close(STDOUT_FILENO);
    std::atomic_ref sequence(shared->sequence);
    std::uint32_t last{};
    auto updated = Clock::now();
    std::vector<Line> lines;
    pollfd game{lifetime, POLLIN, 0};
    for (;;) {
        const int status = poll(&game, 1, canvas.visible() ? 4 : 32);
        if (status < 0 && errno == EINTR) continue;
        if (status != 0) return status < 0 ? 1 : 0;
        if (Clock::now() - updated > std::chrono::milliseconds(200)) canvas.hide();
        const auto before = sequence.load(std::memory_order_acquire);
        if (before == last || (before & 1)) continue;
        const auto frame = shared->frame;
        if (frame.count > max_lines) continue;
        lines.resize(frame.count);
        if (frame.count) std::memcpy(lines.data(), shared+1, frame.count*sizeof(Line));
        std::atomic_thread_fence(std::memory_order_acquire);
        if (sequence.load(std::memory_order_relaxed) != before) continue;
        if (!frame.count && frame.width == -1) return 0; // Client shutdown.
        last = before;
        updated = Clock::now();
        if (!canvas.draw(frame, lines)) {
            std::fputs("PlayerESP could not draw the X11 back buffer.\n", stderr);
            return 1;
        }
    }
}
}

int main(int argc, char** argv) {
    if (argc != 3) return 1;
    const int fd = std::atoi(argv[1]), lifetime = std::atoi(argv[2]);
    struct stat st{};
    if (fd < 3 || lifetime < 3 || fstat(fd, &st) != 0 || st.st_size != bytes) return 1;
    void* mapping = mmap(nullptr, bytes, PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (mapping == MAP_FAILED) return 1;
    const int status = run(static_cast<Header*>(mapping), lifetime);
    munmap(mapping, bytes);
    return status;
}
