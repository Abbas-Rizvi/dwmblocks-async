#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <time.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/Xft/Xft.h>

#define WIN_W       236
#define WIN_H       218
#define BAR_H       22

#define COL_BG      "#282a36"
#define COL_ACCENT  "#bd93f9"
#define COL_FG      "#f8f8f2"
#define COL_MUTED   "#6272a4"
#define FONT_NAME   "Liberation Mono:size=10"

static int days_in_month(int m, int y) {
    static const int d[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    if (m == 1 && ((y % 4 == 0 && y % 100 != 0) || (y % 400 == 0))) return 29;
    return d[m];
}

static void draw(Display *dpy, Window win, XftDraw *xd, XftFont *font,
                 XftColor *fg, XftColor *accent, XftColor *muted) {
    XClearWindow(dpy, win);

    time_t now = time(NULL);
    struct tm lt = *localtime(&now);

    char buf[64];
    strftime(buf, sizeof(buf), "%I:%M:%S %p", &lt);
    XftDrawStringUtf8(xd, accent, font, 14, 24, (FcChar8 *)buf, strlen(buf));

    strftime(buf, sizeof(buf), "%A, %b %d %Y", &lt);
    XftDrawStringUtf8(xd, fg, font, 14, 44, (FcChar8 *)buf, strlen(buf));

    const char *hdr = "Su Mo Tu We Th Fr Sa";
    XftDrawStringUtf8(xd, muted, font, 14, 72, (FcChar8 *)hdr, strlen(hdr));

    struct tm first = lt;
    first.tm_mday = 1;
    mktime(&first);
    int start_wday = first.tm_wday;
    int total_days = days_in_month(lt.tm_mon, lt.tm_year + 1900);

    int col = start_wday;
    int row = 0;
    for (int d = 1; d <= total_days; d++) {
        snprintf(buf, sizeof(buf), "%2d", d);
        int x = 14 + col * 30;
        int y = 94 + row * 20;
        XftColor *c = (d == lt.tm_mday) ? accent : fg;
        XftDrawStringUtf8(xd, c, font, x, y, (FcChar8 *)buf, strlen(buf));
        if (++col == 7) {
            col = 0;
            row++;
        }
    }

    XFlush(dpy);
}

int main(void) {
    for (int fd = 3; fd < 256; fd++) close(fd);
    Display *dpy = XOpenDisplay(NULL);
    if (!dpy) return 1;

    int scr = DefaultScreen(dpy);
    Window root = RootWindow(dpy, scr);
    Visual *vis = DefaultVisual(dpy, scr);
    Colormap cmap = DefaultColormap(dpy, scr);

    Window r_ret, c_ret;
    int rx = 0, ry = 0, wx, wy;
    unsigned int mask;
    XQueryPointer(dpy, root, &r_ret, &c_ret, &rx, &ry, &wx, &wy, &mask);

    int sw = DisplayWidth(dpy, scr);
    int x = rx - WIN_W / 2;
    if (x < 4) x = 4;
    if (x + WIN_W > sw - 4) x = sw - WIN_W - 4;

    XColor bg, border;
    XParseColor(dpy, cmap, COL_BG, &bg);         XAllocColor(dpy, cmap, &bg);
    XParseColor(dpy, cmap, COL_ACCENT, &border); XAllocColor(dpy, cmap, &border);

    XSetWindowAttributes swa = {0};
    swa.override_redirect = True;
    swa.background_pixel = bg.pixel;
    swa.border_pixel = border.pixel;
    swa.event_mask = ExposureMask | ButtonPressMask | KeyPressMask;

    Window win = XCreateWindow(dpy, root, x, BAR_H, WIN_W, WIN_H, 1,
                               DefaultDepth(dpy, scr), InputOutput, vis,
                               CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWEventMask,
                               &swa);
    XMapRaised(dpy, win);
    XSetInputFocus(dpy, win, RevertToPointerRoot, CurrentTime);

    XftFont *font = XftFontOpenName(dpy, scr, FONT_NAME);
    XftDraw *xd = XftDrawCreate(dpy, win, vis, cmap);
    XftColor fg, accent, muted;
    XftColorAllocName(dpy, vis, cmap, COL_FG, &fg);
    XftColorAllocName(dpy, vis, cmap, COL_ACCENT, &accent);
    XftColorAllocName(dpy, vis, cmap, COL_MUTED, &muted);

    draw(dpy, win, xd, font, &fg, &accent, &muted);

    int xfd = ConnectionNumber(dpy);
    int running = 1;
    while (running) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(xfd, &fds);
        struct timeval tv = { .tv_sec = 1, .tv_usec = 0 };
        int ret = select(xfd + 1, &fds, NULL, NULL, &tv);
        if (ret == 0) {
            draw(dpy, win, xd, font, &fg, &accent, &muted);
        } else if (ret > 0) {
            while (XPending(dpy)) {
                XEvent ev;
                XNextEvent(dpy, &ev);
                if (ev.type == Expose) draw(dpy, win, xd, font, &fg, &accent, &muted);
                else if (ev.type == ButtonPress) running = 0;
                else if (ev.type == KeyPress) {
                    KeySym ks = XLookupKeysym(&ev.xkey, 0);
                    if (ks == XK_Escape || ks == XK_q) running = 0;
                }
            }
        }
    }

    XftDrawDestroy(xd);
    XftFontClose(dpy, font);
    XDestroyWindow(dpy, win);
    XCloseDisplay(dpy);
    return 0;
}
