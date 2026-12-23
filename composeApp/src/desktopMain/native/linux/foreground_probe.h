#pragma once
// Whether Nuvio is the application in front (fork:linux).
//
// Windows' isForegroundProcess (93ddc8c4) asks which process owns the foreground window. Nuvio is an X11 client (under
// XWayland on a Wayland desktop), so here it is the window manager's _NET_ACTIVE_WINDOW and that window's _NET_WM_PID.
// Every window the app shows is this process's: AWT's frames and dialogs, the controls' WebKitGTK HUD (GTK sets the
// pid on its toplevels) and mpv's video window, a child of the player's Canvas that the walk up reaches the frame from.
// Under XWayland a native Wayland window in front leaves no X window active, which counts as another application.
// KWin says so with None; Mutter names a 1x1 override-redirect window of its own that has no properties at all.
// Fails open (in front) whenever it cannot tell, so trailers never stop wrongly: no X display, a window manager
// without _NET_ACTIVE_WINDOW, or a lost X connection.
//
// Its own connection, opened once and kept: polled every 400 ms (DesktopForegroundWatcher), a few round trips each.
// Like every connection the process makes, it gets the lost-display exit as it opens (xlib_threads.cpp), and an X error
// on it (a window gone between two reads) goes to the process's handler, which the guard keeps from being Xlib's fatal
// default (x11_error_handler_guard.cpp); file_chooser_portal's managedAncestor reads windows the same way.
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <unistd.h>
#include <chrono>
#include <cstdio>
#include <mutex>
#include "x11_io_exit.h"

class LinuxForegroundProbe {
public:
    bool inFront() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (linuxX11IoExits().load() > 0) return true; // a lost display: nothing more to ask it
        if (!open()) return true;
        const Window root = DefaultRootWindow(display_);
        const auto now = std::chrono::steady_clock::now();
        if (now >= supportCheckedUntil_) {
            // The window manager may be replaced (a desktop restart); its support is re-read now and then.
            supportCheckedUntil_ = now + std::chrono::seconds(10);
            supported_ = listsActiveWindow(root);
            if (!supported_ && !reportedUnsupported_) {
                reportedUnsupported_ = true;
                std::fprintf(stderr, "Linux foreground: the window manager has no _NET_ACTIVE_WINDOW; "
                                     "Nuvio counts as in front\n");
            }
        }
        if (!supported_) return true;
        unsigned long active = None;
        if (!item(root, activeWindow_, XA_WINDOW, active)) return true; // not set yet: unknown
        if (active == None) return false; // nothing of X's in front (a Wayland window, the desktop)
        return ours(static_cast<Window>(active), root);
    }

private:
    std::mutex mutex_;
    Display *display_ = nullptr;
    bool openFailed_ = false;
    bool supported_ = false;
    bool reportedUnsupported_ = false;
    std::chrono::steady_clock::time_point supportCheckedUntil_{};
    Atom supportedAtom_ = None, activeWindow_ = None, wmPid_ = None, clientLeader_ = None;

    bool open() {
        if (display_) return true;
        if (openFailed_) return false;
        display_ = XOpenDisplay(nullptr);
        if (!display_) {
            openFailed_ = true;
            std::fprintf(stderr, "Linux foreground: no X display; Nuvio counts as in front\n");
            return false;
        }
        supportedAtom_ = XInternAtom(display_, "_NET_SUPPORTED", False);
        activeWindow_ = XInternAtom(display_, "_NET_ACTIVE_WINDOW", False);
        wmPid_ = XInternAtom(display_, "_NET_WM_PID", False);
        clientLeader_ = XInternAtom(display_, "WM_CLIENT_LEADER", False);
        return true;
    }

    // The first format-32 item of [property] on [window], when it is there with [type].
    bool item(Window window, Atom property, Atom type, unsigned long &value) {
        Atom actualType = None;
        int format = 0;
        unsigned long count = 0, remaining = 0;
        unsigned char *data = nullptr;
        const int status = XGetWindowProperty(display_, window, property, 0, 1, False, type,
                                              &actualType, &format, &count, &remaining, &data);
        const bool found = status == Success && actualType == type && format == 32 && count >= 1 && data;
        if (found) value = reinterpret_cast<const unsigned long *>(data)[0]; // Xlib hands format-32 items as longs.
        if (data) XFree(data);
        return found;
    }

    bool listsActiveWindow(Window root) {
        Atom actualType = None;
        int format = 0;
        unsigned long count = 0, remaining = 0;
        unsigned char *data = nullptr;
        const int status = XGetWindowProperty(display_, root, supportedAtom_, 0, 4096, False, XA_ATOM,
                                              &actualType, &format, &count, &remaining, &data);
        bool listed = false;
        if (status == Success && actualType == XA_ATOM && format == 32 && data) {
            const auto *atoms = reinterpret_cast<const unsigned long *>(data);
            for (unsigned long index = 0; index < count && !listed; ++index) listed = atoms[index] == activeWindow_;
        }
        if (data) XFree(data);
        return listed;
    }

    // The first pid found from [active] up to its top-level, on the window itself or on its client leader, decides.
    // A window with none anywhere can't be told, so it counts as ours (fail open, as everywhere here), unless the
    // window manager put it there itself (placeholder). Not every X client sets _NET_WM_PID, and if AWT's frames were
    // among them a "not ours" here would hold the trailers while Nuvio is in front; the cost the other way is only a
    // trailer that keeps playing behind such an app.
    bool ours(Window active, Window root) {
        const unsigned long self = static_cast<unsigned long>(getpid());
        Window window = active;
        // Bounded: an X11 window tree is shallow, and reparenting window managers add a level or two.
        for (int depth = 0; window != None && window != root && depth < 16; ++depth) {
            unsigned long pid = 0;
            if (item(window, wmPid_, XA_CARDINAL, pid)) return pid == self;
            unsigned long leader = None;
            if (item(window, clientLeader_, XA_WINDOW, leader) && leader != None && leader != window &&
                item(static_cast<Window>(leader), wmPid_, XA_CARDINAL, pid)) return pid == self;
            Window rootReturn = None, parent = None, *children = nullptr;
            unsigned int childCount = 0;
            const int valid = XQueryTree(display_, window, &rootReturn, &parent, &children, &childCount);
            if (children) XFree(children);
            if (!valid) break;
            window = parent;
        }
        return !placeholder(active);
    }

    // An override-redirect window is one the window manager does not manage, so it never names a client's as active;
    // with no pid either, it is the manager's own stand-in for "no X window has the focus".
    bool placeholder(Window active) {
        XWindowAttributes attributes{};
        return XGetWindowAttributes(display_, active, &attributes) && attributes.override_redirect;
    }
};
