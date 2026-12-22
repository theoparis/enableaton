#include "vst/editor_x11.h"
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/shape.h>
#include <algorithm>
#include <utility>
#include <chrono>
#include <poll.h>
#include <print>
#include <vector>

using namespace Steinberg;
using Clock = std::chrono::steady_clock;

namespace vst {

struct EditorWindow::Impl final : IPlugFrame, Linux::IRunLoop {
    ::Display* dpy = nullptr;
    ::Window win = 0;
    Atom wmDelete = 0;
    IPtr<IPlugView> view;
    bool closed = false, attached = false;
    ::Window parent = 0; // set when embedded
    int w = 0, h = 0, wantW = 0, wantH = 0, x = INT32_MIN, y = 0;
    bool placed = true, fresh = true, clicked = false, guarded = false;
    PxRect shown{};
    std::vector<PxRect> cut;
    struct Fd { IPtr<Linux::IEventHandler> h; int fd; };
    struct Timer { IPtr<Linux::ITimerHandler> h; std::chrono::milliseconds every; Clock::time_point next; };
    std::vector<Fd> fds;
    std::vector<Timer> timers;

    tresult PLUGIN_API resizeView(IPlugView* v, ViewRect* r) override {
        if (!r || r->getWidth() <= 0 || r->getHeight() <= 0) return kInvalidArgument;
        size(r->getWidth(), r->getHeight());
        return v->onSize(r);
    }
    void size(int nw, int nh) {
        w = nw; h = nh;
        fresh = true;
        if (parent) { XResizeWindow(dpy, win, unsigned(w), unsigned(h)); XFlush(dpy); return; }
        XSizeHints* sh = XAllocSizeHints();
        if (view->canResize() != kResultTrue) {
            sh->flags = PMinSize | PMaxSize;
            sh->min_width = sh->max_width = w;
            sh->min_height = sh->max_height = h;
        }
        XSetWMNormalHints(dpy, win, sh);
        XFree(sh);
        XResizeWindow(dpy, win, unsigned(w), unsigned(h));
        XFlush(dpy);
    }
    tresult PLUGIN_API registerEventHandler(Linux::IEventHandler* h, Linux::FileDescriptor fd) override {
        if (!h) return kInvalidArgument;
        fds.push_back({h, fd});
        return kResultTrue;
    }
    tresult PLUGIN_API unregisterEventHandler(Linux::IEventHandler* h) override {
        return std::erase_if(fds, [&](auto& f) { return f.h.get() == h; }) ? kResultTrue : kResultFalse;
    }
    tresult PLUGIN_API registerTimer(Linux::ITimerHandler* h, Linux::TimerInterval ms) override {
        if (!h || !ms) return kInvalidArgument;
        std::chrono::milliseconds e(ms);
        timers.push_back({h, e, Clock::now() + e});
        return kResultTrue;
    }
    tresult PLUGIN_API unregisterTimer(Linux::ITimerHandler* h) override {
        return std::erase_if(timers, [&](auto& t) { return t.h.get() == h; }) ? kResultTrue : kResultFalse;
    }
    tresult PLUGIN_API queryInterface(const TUID iid, void** obj) override {
        QUERY_INTERFACE(iid, obj, FUnknown::iid, IPlugFrame)
        QUERY_INTERFACE(iid, obj, IPlugFrame::iid, IPlugFrame)
        QUERY_INTERFACE(iid, obj, Linux::IRunLoop::iid, Linux::IRunLoop)
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return 1000; } // owned by EditorWindow
    uint32 PLUGIN_API release() override { return 1000; }

    void detach() {
        if (!attached) return;
        attached = false;
        view->removed();
        view->setFrame(nullptr);
    }
    void run() {
        while (XPending(dpy)) {
            XEvent e;
            XNextEvent(dpy, &e);
            if (e.type == ClientMessage && Atom(e.xclient.data.l[0]) == wmDelete) closed = true;
            else if (e.type == ButtonPress) {
                XAllowEvents(dpy, ReplayPointer, e.xbutton.time); // the plugin still gets the click
                XFlush(dpy);
                clicked = true;
            } else if (!parent && e.type == ConfigureNotify && e.xconfigure.window == win) {
                ViewRect cur, now(0, 0, e.xconfigure.width, e.xconfigure.height);
                if (view->getSize(&cur) == kResultOk && (cur.getWidth() != now.getWidth() || cur.getHeight() != now.getHeight()) &&
                    view->canResize() == kResultTrue)
                    view->onSize(&now);
            }
        }
        if (parent && !std::exchange(placed, false)) closed = true; // its sub-window is gone
        if (closed) { detach(); XUnmapWindow(dpy, win); XFlush(dpy); return; }
        // Handlers may (un)register from inside callbacks: iterate over copies.
        for (auto f : std::vector(fds)) {
            pollfd p{f.fd, POLLIN, 0};
            if (poll(&p, 1, 0) > 0 && (p.revents & (POLLIN | POLLERR | POLLHUP))) f.h->onFDIsSet(f.fd);
        }
        auto now = Clock::now();
        std::vector<IPtr<Linux::ITimerHandler>> due;
        for (auto& t : timers) if (now >= t.next) { t.next = now + t.every; due.push_back(t.h); }
        for (auto& h : due) h->onTimer();
    }
};

static std::vector<EditorWindow*> gOpen;

std::unique_ptr<EditorWindow> EditorWindow::open(IPtr<IPlugView> view, const std::string& title, unsigned long parent, std::string& err) {
    if (view->isPlatformTypeSupported(kPlatformTypeX11EmbedWindowID) != kResultTrue) { err = title + " has no X11 editor"; return nullptr; }
    ::Display* dpy = XOpenDisplay(nullptr);
    if (!dpy) { err = "no X11 display for the plugin window"; return nullptr; }
    // Plugins routinely trigger harmless X errors; Xlib's default is to exit.
    XSetErrorHandler([](::Display* q, XErrorEvent* e) {
        char b[128];
        XGetErrorText(q, e->error_code, b, sizeof b);
        std::println(stderr, "x11: {} (request {})", b, int(e->request_code));
        return 0;
    });
    std::unique_ptr<EditorWindow> w(new EditorWindow);
    w->d = std::make_unique<Impl>();
    auto& d = *w->d;
    d.dpy = dpy;
    d.view = view;
    ViewRect r;
    if (view->getSize(&r) != kResultOk || r.getWidth() <= 0 || r.getHeight() <= 0) r = {0, 0, 640, 480};
    d.parent = parent;
    if (parent) {
        // Default visual: the DAW window's may have an alpha channel plugins don't expect.
        XSetWindowAttributes a{};
        a.background_pixel = 0x28353e;
        a.colormap = DefaultColormap(dpy, DefaultScreen(dpy));
        a.event_mask = StructureNotifyMask;
        d.win = XCreateWindow(dpy, parent, 0, 0, unsigned(r.getWidth()), unsigned(r.getHeight()), 0, DefaultDepth(dpy, DefaultScreen(dpy)), InputOutput,
                              DefaultVisual(dpy, DefaultScreen(dpy)), CWBackPixel | CWBorderPixel | CWColormap | CWEventMask, &a);
        XShapeCombineRectangles(dpy, d.win, ShapeBounding, 0, 0, nullptr, 0, ShapeSet, Unsorted); // invisible until placed
    } else d.win = XCreateSimpleWindow(dpy, DefaultRootWindow(dpy), 0, 0, unsigned(r.getWidth()), unsigned(r.getHeight()), 0, 0, 0x28353e);
    XStoreName(dpy, d.win, title.c_str());
    if (!parent) XSelectInput(dpy, d.win, StructureNotifyMask);
    d.wmDelete = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(dpy, d.win, &d.wmDelete, 1);
    d.size(r.getWidth(), r.getHeight());
    XMapRaised(dpy, d.win);
    XSync(dpy, False);
    view->setFrame(&d);
    if (view->attached(reinterpret_cast<void*>(d.win), kPlatformTypeX11EmbedWindowID) != kResultOk) {
        view->setFrame(nullptr);
        err = title + " refused to open its editor";
        return nullptr;
    }
    d.attached = true;
    gOpen.push_back(w.get());
    return w;
}

EditorWindow::~EditorWindow() {
    std::erase(gOpen, this);
    d->detach();
    d->view = nullptr;
    XDestroyWindow(d->dpy, d->win);
    XCloseDisplay(d->dpy);
}

bool EditorWindow::place(int x, int y, PxRect vis, const std::vector<PxRect>& holes) {
    d->placed = true;
    if (x != d->x || y != d->y) { XMoveWindow(d->dpy, d->win, d->x = x, d->y = y); d->shown = {-1, -1, -1, -1}; }
    if (vis != d->shown || holes != d->cut) {
        d->shown = vis;
        d->cut = holes;
        auto rel = [&](PxRect r) { return XRectangle{short(r.x - x), short(r.y - y), static_cast<unsigned short>(std::max(0, r.w)), static_cast<unsigned short>(std::max(0, r.h))}; };
        XRectangle v = rel(vis);
        std::vector<XRectangle> c;
        for (auto& r : holes) c.push_back(rel(r));
        XShapeCombineRectangles(d->dpy, d->win, ShapeBounding, 0, 0, &v, vis.w > 0 && vis.h > 0, ShapeSet, Unsorted);
        if (!c.empty()) XShapeCombineRectangles(d->dpy, d->win, ShapeBounding, 0, 0, c.data(), int(c.size()), ShapeSubtract, Unsorted);
    }
    // While something overlaps it, see clicks first so they can raise the sub-window.
    if (bool g = !holes.empty(); g != d->guarded) {
        d->guarded = g;
        if (g) XGrabButton(d->dpy, AnyButton, AnyModifier, d->win, False, ButtonPressMask, GrabModeSync, GrabModeAsync, None, None);
        else XUngrabButton(d->dpy, AnyButton, AnyModifier, d->win);
    }
    XFlush(d->dpy);
    return std::exchange(d->clicked, false);
}
void EditorWindow::size(int& w, int& h) const { w = d->w; h = d->h; }
bool EditorWindow::resized() { return std::exchange(d->fresh, false); }
bool EditorWindow::resizable() const { return d->view->canResize() == kResultTrue; }
void EditorWindow::request(int w, int h) {
    if ((w == d->w && h == d->h) || (w == d->wantW && h == d->wantH)) return;
    d->wantW = w; d->wantH = h;
    ViewRect r(0, 0, w, h);
    d->view->checkSizeConstraint(&r);
    if (r.getWidth() <= 0 || r.getHeight() <= 0) return;
    d->size(r.getWidth(), r.getHeight());
    d->view->onSize(&r);
}
bool EditorWindow::embedded() { return std::ranges::any_of(gOpen, [](auto* w) { return w->d->parent && !w->d->closed; }); }
void EditorWindow::focusHost() {
    for (auto* w : gOpen)
        if (w->d->parent && !w->d->closed) { XSetInputFocus(w->d->dpy, w->d->parent, RevertToParent, CurrentTime); XFlush(w->d->dpy); return; }
}

bool EditorWindow::alive() const { return !d->closed; }
void EditorWindow::raise() { XRaiseWindow(d->dpy, d->win); XFlush(d->dpy); }
void EditorWindow::pump() { for (auto* w : std::vector(gOpen)) if (!w->d->closed) w->d->run(); }

} // namespace vst
