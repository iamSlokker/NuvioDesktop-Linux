// foreground_probe.h on a real X server, with this test playing the window manager: it writes _NET_SUPPORTED and
// _NET_ACTIVE_WINDOW on the root as KWin and Mutter do.
#include "foreground_probe.h"
#include <iostream>

namespace {
int failures = 0;
void check(bool actual, bool expected, const char *what) {
    if (actual == expected) return;
    ++failures;
    std::cerr << "FAIL " << what << ": in front = " << actual << '\n';
}
}

int main() {
    Display *display = XOpenDisplay(nullptr);
    if (!display) { std::cerr << "no X display\n"; return 2; }
    const Window root = DefaultRootWindow(display);
    const Atom supported = XInternAtom(display, "_NET_SUPPORTED", False);
    const Atom activeWindow = XInternAtom(display, "_NET_ACTIVE_WINDOW", False);
    const Atom wmPid = XInternAtom(display, "_NET_WM_PID", False);
    const auto window = [&](Window parent, bool overrideRedirect, unsigned long pid) {
        XSetWindowAttributes attributes{};
        attributes.override_redirect = overrideRedirect;
        const Window created = XCreateWindow(display, parent, -100, -100, 1, 1, 0, CopyFromParent, InputOutput,
                                             nullptr, CWOverrideRedirect, &attributes);
        if (pid) XChangeProperty(display, created, wmPid, XA_CARDINAL, 32, PropModeReplace,
                                 reinterpret_cast<unsigned char *>(&pid), 1);
        return created;
    };
    const auto activate = [&](Window active) {
        unsigned long value = active;
        XChangeProperty(display, root, activeWindow, XA_WINDOW, 32, PropModeReplace,
                        reinterpret_cast<unsigned char *>(&value), 1);
        XSync(display, False);
    };
    const unsigned long self = static_cast<unsigned long>(getpid());

    XDeleteProperty(display, root, supported);
    XDeleteProperty(display, root, activeWindow);
    XSync(display, False);
    check(LinuxForegroundProbe().inFront(), true, "a window manager without _NET_ACTIVE_WINDOW");

    unsigned long atoms[] = {activeWindow};
    XChangeProperty(display, root, supported, XA_ATOM, 32, PropModeReplace,
                    reinterpret_cast<unsigned char *>(atoms), 1);
    XSync(display, False);
    LinuxForegroundProbe probe;
    check(probe.inFront(), true, "_NET_ACTIVE_WINDOW not set yet");
    activate(window(root, false, self));
    check(probe.inFront(), true, "a window of this process");
    activate(window(root, false, self + 1));
    check(probe.inFront(), false, "another process's window");
    activate(None);
    check(probe.inFront(), false, "None (KWin with a Wayland window in front)");
    activate(window(root, true, 0));
    check(probe.inFront(), false, "Mutter's no-focus window (a Wayland window in front)");
    activate(window(root, true, self));
    check(probe.inFront(), true, "an override-redirect window of this process (the controls)");
    activate(window(window(root, false, self), false, 0));
    check(probe.inFront(), true, "a child without a pid under this process's frame (mpv's video)");
    activate(window(root, false, 0));
    check(probe.inFront(), true, "a managed window that names no process");
    XDeleteProperty(display, root, supported);
    XDeleteProperty(display, root, activeWindow);
    XCloseDisplay(display);
    std::cout << (failures ? "FOREGROUND_PROBE_FAIL\n" : "FOREGROUND_PROBE_PASS\n");
    return failures ? 1 : 0;
}
