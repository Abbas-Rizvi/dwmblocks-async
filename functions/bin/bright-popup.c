#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/Xft/Xft.h>

#define WIN_W       260
#define WIN_H       82
#define BAR_H       22
#define SLIDER_X    16
#define SLIDER_Y    48
#define SLIDER_W    (WIN_W - 32)
#define SLIDER_H    14

#define COL_BG      "#282a36"
#define COL_TRACK   "#44475a"
#define COL_ACCENT  "#bd93f9"
#define COL_FG      "#f8f8f2"
#define FONT_NAME   "Liberation Mono:size=10"

static int get_brightness(void) {
    FILE *p = popen("light -G", "r");
    if (!p) return 50;
    double val = 50.0;
    if (fscanf(p, "%lf", &val) != 1) val = 50.0;
    pclose(p);
    int v = (int)(val + 0.5);
    return v < 1 ? 1 : (v > 100 ? 100 : v);
}

static void set_brightness(int val) {
    if (val < 1) val = 1;
    if (val > 100) val = 100;
    char cmd[64];
    snprintf(cmd, sizeof(cmd), "light -S %d && pkill -RTMIN+11 dwmblocks", val);
    if (system(cmd) == -1) {}
}

static void draw(Display *dpy, Window win, GC gc, XftDraw *xd, XftFont *font,
                 XftColor *fg, XftColor *accent, unsigned long track_px,
                 unsigned long accent_px, int val) {
    XClearWindow(dpy, win);

    char buf[64];
    snprintf(buf, sizeof(buf), "BRIGHTNESS");
    XftDrawStringUtf8(xd, accent, font, 16, 26, (FcChar8 *)buf, strlen(buf));

    snprintf(buf, sizeof(buf), "%3d%%", val);
    XftDrawStringUtf8(xd, fg, font, WIN_W - 48, 26, (FcChar8 *)buf, strlen(buf));

    /* Track */
    XSetForeground(dpy, gc, track_px);
    XFillRectangle(dpy, win, gc, SLIDER_X, SLIDER_Y, SLIDER_W, SLIDER_H);

    /* Fill */
    int fill_w = (SLIDER_W * val) / 100;
    if (fill_w < 2) fill_w = 2;
    XSetForeground(dpy, gc, accent_px);
    XFillRectangle(dpy, win, gc, SLIDER_X, SLIDER_Y, fill_w, SLIDER_H);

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

    XColor bg, track, accent;
    XParseColor(dpy, cmap, COL_BG, &bg);         XAllocColor(dpy, cmap, &bg);
    XParseColor(dpy, cmap, COL_TRACK, &track);   XAllocColor(dpy, cmap, &track);
    XParseColor(dpy, cmap, COL_ACCENT, &accent); XAllocColor(dpy, cmap, &accent);

    XSetWindowAttributes swa = {0};
    swa.override_redirect = True;
    swa.background_pixel = bg.pixel;
    swa.border_pixel = accent.pixel;
    swa.event_mask = ExposureMask | ButtonPressMask | Button1MotionMask | KeyPressMask;

    Window win = XCreateWindow(dpy, root, x, BAR_H, WIN_W, WIN_H, 1,
                               DefaultDepth(dpy, scr), InputOutput, vis,
                               CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWEventMask,
                               &swa);
    XMapRaised(dpy, win);
    XSetInputFocus(dpy, win, RevertToPointerRoot, CurrentTime);

    GC gc = XCreateGC(dpy, win, 0, NULL);
    XftFont *font = XftFontOpenName(dpy, scr, FONT_NAME);
    XftDraw *xd = XftDrawCreate(dpy, win, vis, cmap);
    XftColor fg_c, acc_c;
    XftColorAllocName(dpy, vis, cmap, COL_FG, &fg_c);
    XftColorAllocName(dpy, vis, cmap, COL_ACCENT, &acc_c);

    int val = get_brightness();
    draw(dpy, win, gc, xd, font, &fg_c, &acc_c, track.pixel, accent.pixel, val);

    int running = 1;
    while (running) {
        XEvent ev;
        XNextEvent(dpy, &ev);
        if (ev.type == Expose) {
            draw(dpy, win, gc, xd, font, &fg_c, &acc_c, track.pixel, accent.pixel, val);
        } else if (ev.type == ButtonPress) {
            if (ev.xbutton.button == 3) {
                running = 0;
            } else if (ev.xbutton.button == 4) {
                val = val + 5 > 100 ? 100 : val + 5;
                set_brightness(val);
                draw(dpy, win, gc, xd, font, &fg_c, &acc_c, track.pixel, accent.pixel, val);
            } else if (ev.xbutton.button == 5) {
                val = val - 5 < 1 ? 1 : val - 5;
                set_brightness(val);
                draw(dpy, win, gc, xd, font, &fg_c, &acc_c, track.pixel, accent.pixel, val);
            } else if (ev.xbutton.button == 1) {
                int rel = ev.xbutton.x - SLIDER_X;
                int nv = (rel * 100) / SLIDER_W;
                if (nv < 1) nv = 1;
                if (nv > 100) nv = 100;
                val = nv;
                set_brightness(val);
                draw(dpy, win, gc, xd, font, &fg_c, &acc_c, track.pixel, accent.pixel, val);
            }
        } else if (ev.type == MotionNotify) {
            int rel = ev.xmotion.x - SLIDER_X;
            int nv = (rel * 100) / SLIDER_W;
            if (nv < 1) nv = 1;
            if (nv > 100) nv = 100;
            if (nv != val) {
                val = nv;
                set_brightness(val);
                draw(dpy, win, gc, xd, font, &fg_c, &acc_c, track.pixel, accent.pixel, val);
            }
        } else if (ev.type == KeyPress) {
            KeySym ks = XLookupKeysym(&ev.xkey, 0);
            if (ks == XK_Escape || ks == XK_q) running = 0;
        }
    }

    XftDrawDestroy(xd);
    XftFontClose(dpy, font);
    XFreeGC(dpy, gc);
    XDestroyWindow(dpy, win);
    XCloseDisplay(dpy);
    return 0;
}
