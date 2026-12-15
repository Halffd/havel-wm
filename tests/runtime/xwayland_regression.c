// XWayland native regression fixture.
// The harness expects: key press delivery, redraw at a resized geometry,
// and clean teardown through WM_DELETE_WINDOW. Output is line-buffered so
// the parent can wait for actual client events instead of fixed sleeps.
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <stdio.h>
#include <string.h>

static const unsigned int INITIAL_WIDTH = 300;
static const unsigned int INITIAL_HEIGHT = 200;

static void redraw(Display *display, Window window) {
    XWindowAttributes attrs;
    if (!XGetWindowAttributes(display, window, &attrs)) return;
    XSetForeground(display, DefaultGC(display, DefaultScreen(display)), 0x00ff0000);
    XFillRectangle(display, window, DefaultGC(display, DefaultScreen(display)),
                   0, 0, attrs.width, attrs.height);
    XImage *image = NULL;
    if (attrs.map_state == IsViewable) {
        image = XGetImage(display, window, 0, 0, attrs.width, attrs.height,
                          AllPlanes, ZPixmap);
    }
    if (image) {
        printf("DRAW %d %d corner=0x%lx\n", attrs.width, attrs.height,
               XGetPixel(image, attrs.width - 1, attrs.height - 1));
        XDestroyImage(image);
    }
    XFlush(display);
}

int main(void) {
    Display *display = XOpenDisplay(NULL);
    if (!display) return 1;

    Window window = XCreateSimpleWindow(
        display, DefaultRootWindow(display), 40, 40,
        INITIAL_WIDTH, INITIAL_HEIGHT, 0, 0, 0x00ff0000);
    XStoreName(display, window, "xwayland-native-regression");
    XSelectInput(display, window,
                 KeyPressMask | KeyReleaseMask | ExposureMask |
                 StructureNotifyMask | FocusChangeMask);

    Atom protocols = XInternAtom(display, "WM_PROTOCOLS", False);
    Atom wm_delete = XInternAtom(display, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(display, window, &wm_delete, 1);

    XMapWindow(display, window);
    XFlush(display);
    printf("READY\n");
    fflush(stdout);

    for (;;) {
        XEvent event;
        XNextEvent(display, &event);
        if (event.type == Expose) {
            redraw(display, window);
        } else if (event.type == ConfigureNotify) {
            // Do not depend on an Expose event arriving after resize: the
            // client must redraw its new backing store before the compositor
            // can be expected to import it.
            redraw(display, window);
            printf("CONFIGURE %d %d\n",
                   event.xconfigure.width, event.xconfigure.height);
            fflush(stdout);
        } else if (event.type == FocusIn || event.type == FocusOut) {
            printf("%s\n", event.type == FocusIn ? "FOCUSIN" : "FOCUSOUT");
            fflush(stdout);
        } else if (event.type == KeyPress || event.type == KeyRelease) {
            printf("%s %u state=%u\n", event.type == KeyPress ? "KEY" : "KEYUP",
                   event.xkey.keycode, event.xkey.state);
            fflush(stdout);
        } else if (event.type == ClientMessage &&
                   (Atom)event.xclient.message_type == protocols &&
                   (Atom)event.xclient.data.l[0] == wm_delete) {
            break;
        }
    }

    XDestroyWindow(display, window);
    XCloseDisplay(display);
    printf("CLOSED\n");
    fflush(stdout);
    return 0;
}
