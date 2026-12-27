#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <unistd.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/Xft/Xft.h>

#define WIN_W       220
#define WIN_H       210
#define BAR_H       22

#define COL_BG      "#282a36"
#define COL_CARD    "#44475a"
#define COL_ACCENT  "#bd93f9"
#define COL_FG      "#f8f8f2"
#define COL_MUTED   "#6272a4"
#define FONT_SM     "Liberation Mono:size=9"
#define FONT_MD     "Liberation Mono:size=10"

static void run_read(const char *cmd, char *out, size_t sz) {
    out[0] = '\0';
    FILE *p = popen(cmd, "r");
    if (!p) return;
    if (fgets(out, sz, p)) out[strcspn(out, "\n")] = '\0';
    pclose(p);
}

static void draw_play(Display *dpy, Window win, GC gc, int cx, int cy, int r) {
    XPoint pts[3] = {
        { (short)(cx - r + 2), (short)(cy - r) },
        { (short)(cx - r + 2), (short)(cy + r) },
        { (short)(cx + r + 2), (short)(cy) }
    };
    XFillPolygon(dpy, win, gc, pts, 3, Convex, CoordModeOrigin);
}

static void draw_pause(Display *dpy, Window win, GC gc, int cx, int cy, int r) {
    int w = r / 2;
    if (w < 3) w = 3;
    int gap = w;
    XFillRectangle(dpy, win, gc, cx - gap - w / 2, cy - r, w, r * 2);
    XFillRectangle(dpy, win, gc, cx + gap - w / 2, cy - r, w, r * 2);
}

static void draw_prev(Display *dpy, Window win, GC gc, int cx, int cy, int r) {
    XFillRectangle(dpy, win, gc, cx - r, cy - r, 3, r * 2);
    XPoint pts[3] = {
        { (short)(cx - r + 4), (short)(cy) },
        { (short)(cx + r),     (short)(cy - r) },
        { (short)(cx + r),     (short)(cy + r) }
    };
    XFillPolygon(dpy, win, gc, pts, 3, Convex, CoordModeOrigin);
}

static void draw_next(Display *dpy, Window win, GC gc, int cx, int cy, int r) {
    XPoint pts[3] = {
        { (short)(cx - r),     (short)(cy - r) },
        { (short)(cx - r),     (short)(cy + r) },
        { (short)(cx + r - 4), (short)(cy) }
    };
    XFillPolygon(dpy, win, gc, pts, 3, Convex, CoordModeOrigin);
    XFillRectangle(dpy, win, gc, cx + r - 3, cy - r, 3, r * 2);
}

static void draw(Display *dpy, Window win, GC gc, XftDraw *xd,
                 XftFont *fsm, XftFont *fmd,
                 XftColor *fg, XftColor *accent, XftColor *muted,
                 unsigned long card_px, unsigned long accent_px, unsigned long fg_px) {
    XClearWindow(dpy, win);

    char title[128], artist[128], status[32], pos_s[32], len_s[32];
    run_read("playerctl metadata title 2>/dev/null", title, sizeof(title));
    run_read("playerctl metadata artist 2>/dev/null", artist, sizeof(artist));
    run_read("playerctl status 2>/dev/null", status, sizeof(status));
    run_read("playerctl position 2>/dev/null", pos_s, sizeof(pos_s));
    run_read("playerctl metadata mpris:length 2>/dev/null", len_s, sizeof(len_s));

    int playing = (!strcmp(status, "Playing"));
    if (title[0] == '\0') strcpy(title, "Nothing Playing");

    /* Top header */
    const char *hdr = playing ? "PLAYING" : "PAUSED";
    XftDrawStringUtf8(xd, playing ? accent : muted, fsm, 14, 20, (FcChar8 *)hdr, strlen(hdr));

    /* Centered squarish play/pause tile */
    int tile_x = 68, tile_y = 30, tile_s = 84;
    XSetForeground(dpy, gc, card_px);
    XFillRectangle(dpy, win, gc, tile_x, tile_y, tile_s, tile_s);
    XSetForeground(dpy, gc, accent_px);
    XDrawRectangle(dpy, win, gc, tile_x, tile_y, tile_s, tile_s);

    XSetForeground(dpy, gc, fg_px);
    if (playing) draw_pause(dpy, win, gc, tile_x + tile_s / 2, tile_y + tile_s / 2, 16);
    else         draw_play(dpy, win, gc, tile_x + tile_s / 2, tile_y + tile_s / 2, 16);

    /* Title & Artist */
    char buf[128];
    snprintf(buf, sizeof(buf), "%.22s", title);
    XftDrawStringUtf8(xd, fg, fmd, 14, 136, (FcChar8 *)buf, strlen(buf));

    snprintf(buf, sizeof(buf), "%.24s", artist[0] ? artist : "-");
    XftDrawStringUtf8(xd, muted, fsm, 14, 153, (FcChar8 *)buf, strlen(buf));

    /* Progress bar */
    double pos = atof(pos_s);
    double len = atof(len_s) / 1000000.0;
    int bar_x = 14, bar_y = 164, bar_w = WIN_W - 28;
    XSetForeground(dpy, gc, card_px);
    XFillRectangle(dpy, win, gc, bar_x, bar_y, bar_w, 4);
    if (len > 0 && pos >= 0) {
        int fill = (int)((pos / len) * bar_w);
        if (fill > bar_w) fill = bar_w;
        if (fill > 0) {
            XSetForeground(dpy, gc, accent_px);
            XFillRectangle(dpy, win, gc, bar_x, bar_y, fill, 4);
        }
    }

    /* Bottom vector controls: Prev | Play/Pause | Next */
    XSetForeground(dpy, gc, accent_px);
    draw_prev(dpy, win, gc, 42, 189, 7);
    draw_next(dpy, win, gc, 178, 189, 7);

    XSetForeground(dpy, gc, fg_px);
    if (playing) draw_pause(dpy, win, gc, 110, 189, 7);
    else         draw_play(dpy, win, gc, 110, 189, 7);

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

    XColor bg, card, accent, fg_x;
    XParseColor(dpy, cmap, COL_BG, &bg);         XAllocColor(dpy, cmap, &bg);
    XParseColor(dpy, cmap, COL_CARD, &card);     XAllocColor(dpy, cmap, &card);
    XParseColor(dpy, cmap, COL_ACCENT, &accent); XAllocColor(dpy, cmap, &accent);
    XParseColor(dpy, cmap, COL_FG, &fg_x);       XAllocColor(dpy, cmap, &fg_x);

    XSetWindowAttributes swa = {0};
    swa.override_redirect = True;
    swa.background_pixel = bg.pixel;
    swa.border_pixel = accent.pixel;
    swa.event_mask = ExposureMask | ButtonPressMask | KeyPressMask;

    Window win = XCreateWindow(dpy, root, x, BAR_H, WIN_W, WIN_H, 1,
                               DefaultDepth(dpy, scr), InputOutput, vis,
                               CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWEventMask,
                               &swa);
    XMapRaised(dpy, win);
    XSetInputFocus(dpy, win, RevertToPointerRoot, CurrentTime);

    GC gc = XCreateGC(dpy, win, 0, NULL);
    XftFont *fsm = XftFontOpenName(dpy, scr, FONT_SM);
    XftFont *fmd = XftFontOpenName(dpy, scr, FONT_MD);
    XftDraw *xd = XftDrawCreate(dpy, win, vis, cmap);
    XftColor fg_c, acc_c, mut_c;
    XftColorAllocName(dpy, vis, cmap, COL_FG, &fg_c);
    XftColorAllocName(dpy, vis, cmap, COL_ACCENT, &acc_c);
    XftColorAllocName(dpy, vis, cmap, COL_MUTED, &mut_c);

    draw(dpy, win, gc, xd, fsm, fmd, &fg_c, &acc_c, &mut_c, card.pixel, accent.pixel, fg_x.pixel);

    int xfd = ConnectionNumber(dpy);
    int running = 1;
    while (running) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(xfd, &fds);
        struct timeval tv = { .tv_sec = 1, .tv_usec = 0 };
        int ret = select(xfd + 1, &fds, NULL, NULL, &tv);
        if (ret == 0) {
            draw(dpy, win, gc, xd, fsm, fmd, &fg_c, &acc_c, &mut_c, card.pixel, accent.pixel, fg_x.pixel);
        } else if (ret > 0) {
            while (XPending(dpy)) {
                XEvent ev;
                XNextEvent(dpy, &ev);
                if (ev.type == Expose) {
                    draw(dpy, win, gc, xd, fsm, fmd, &fg_c, &acc_c, &mut_c, card.pixel, accent.pixel, fg_x.pixel);
                } else if (ev.type == ButtonPress) {
                    if (ev.xbutton.button == 3) {
                        running = 0;
                    } else if (ev.xbutton.button == 1) {
                        int bx = ev.xbutton.x, by = ev.xbutton.y;
                        if (by >= 30 && by <= 114 && bx >= 68 && bx <= 152) {
                            if (system("playerctl play-pause && pkill -RTMIN+7 dwmblocks") == -1) {}
                        } else if (by >= 172) {
                            if (bx < 73) {
                                if (system("playerctl previous && pkill -RTMIN+7 dwmblocks") == -1) {}
                            } else if (bx < 147) {
                                if (system("playerctl play-pause && pkill -RTMIN+7 dwmblocks") == -1) {}
                            } else {
                                if (system("playerctl next && pkill -RTMIN+7 dwmblocks") == -1) {}
                            }
                        }
                        draw(dpy, win, gc, xd, fsm, fmd, &fg_c, &acc_c, &mut_c, card.pixel, accent.pixel, fg_x.pixel);
                    }
                } else if (ev.type == KeyPress) {
                    KeySym ks = XLookupKeysym(&ev.xkey, 0);
                    if (ks == XK_Escape || ks == XK_q) running = 0;
                    else if (ks == XK_space) {
                        if (system("playerctl play-pause && pkill -RTMIN+7 dwmblocks") == -1) {}
                        draw(dpy, win, gc, xd, fsm, fmd, &fg_c, &acc_c, &mut_c, card.pixel, accent.pixel, fg_x.pixel);
                    }
                }
            }
        }
    }

    XftDrawDestroy(xd);
    XftFontClose(dpy, fsm); XftFontClose(dpy, fmd);
    XFreeGC(dpy, gc);
    XDestroyWindow(dpy, win);
    XCloseDisplay(dpy);
    return 0;
}
