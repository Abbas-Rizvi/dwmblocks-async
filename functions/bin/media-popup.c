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

static void draw_play(Display *dpy, Drawable d, GC gc, int cx, int cy, int r) {
    XPoint pts[3] = {
        { (short)(cx - r + 2), (short)(cy - r) },
        { (short)(cx - r + 2), (short)(cy + r) },
        { (short)(cx + r + 2), (short)(cy) }
    };
    XFillPolygon(dpy, d, gc, pts, 3, Convex, CoordModeOrigin);
}

static void draw_pause(Display *dpy, Drawable d, GC gc, int cx, int cy, int r) {
    int w = r / 2;
    if (w < 3) w = 3;
    XFillRectangle(dpy, d, gc, cx - w - w / 2, cy - r, w, r * 2);
    XFillRectangle(dpy, d, gc, cx + w - w / 2, cy - r, w, r * 2);
}

static void draw_prev(Display *dpy, Drawable d, GC gc, int cx, int cy, int r) {
    XFillRectangle(dpy, d, gc, cx - r, cy - r, 3, r * 2);
    XPoint pts[3] = {
        { (short)(cx - r + 4), (short)(cy) },
        { (short)(cx + r),     (short)(cy - r) },
        { (short)(cx + r),     (short)(cy + r) }
    };
    XFillPolygon(dpy, d, gc, pts, 3, Convex, CoordModeOrigin);
}

static void draw_next(Display *dpy, Drawable d, GC gc, int cx, int cy, int r) {
    XPoint pts[3] = {
        { (short)(cx - r),     (short)(cy - r) },
        { (short)(cx - r),     (short)(cy + r) },
        { (short)(cx + r - 4), (short)(cy) }
    };
    XFillPolygon(dpy, d, gc, pts, 3, Convex, CoordModeOrigin);
    XFillRectangle(dpy, d, gc, cx + r - 3, cy - r, 3, r * 2);
}

static void fetch_media(char *status, size_t ssz, char *title, size_t tsz,
                        char *artist, size_t asz, double *pos, double *len) {
    status[0] = title[0] = artist[0] = '\0';
    *pos = 0.0; *len = 0.0;

    /* Single fork fetches all 5 fields separated by ASCII Unit Separator (0x1f) */
    FILE *p = popen("playerctl metadata --format '{{status}}\x1f{{title}}\x1f{{artist}}\x1f{{position}}\x1f{{mpris:length}}' 2>/dev/null", "r");
    if (!p) return;
    char line[512] = "";
    if (fgets(line, sizeof(line), p)) {
        line[strcspn(line, "\n")] = '\0';
        char *f1 = line;
        char *f2 = strchr(f1, '\x1f'); if (f2) *f2++ = '\0';
        char *f3 = f2 ? strchr(f2, '\x1f') : NULL; if (f3) *f3++ = '\0';
        char *f4 = f3 ? strchr(f3, '\x1f') : NULL; if (f4) *f4++ = '\0';
        char *f5 = f4 ? strchr(f4, '\x1f') : NULL; if (f5) *f5++ = '\0';

        if (f1) snprintf(status, ssz, "%s", f1);
        if (f2) snprintf(title,  tsz, "%s", f2);
        if (f3) snprintf(artist, asz, "%s", f3);
        if (f4) *pos = atof(f4);
        if (f5) *len = atof(f5);
    }
    pclose(p);
}

static void draw(Display *dpy, Window win, Pixmap pm, GC gc, XftDraw *xd,
                 XftFont *fsm, XftFont *fmd,
                 XftColor *fg, XftColor *accent, XftColor *muted,
                 unsigned long bg_px, unsigned long card_px, unsigned long accent_px, unsigned long fg_px) {
    XSetForeground(dpy, gc, bg_px);
    XFillRectangle(dpy, pm, gc, 0, 0, WIN_W, WIN_H);

    char status[32], title[128], artist[128];
    double pos = 0.0, len = 0.0;
    fetch_media(status, sizeof(status), title, sizeof(title), artist, sizeof(artist), &pos, &len);

    int playing = (!strcmp(status, "Playing"));
    if (title[0] == '\0') strcpy(title, "Nothing Playing");

    const char *hdr = playing ? "PLAYING" : "PAUSED";
    XftDrawStringUtf8(xd, playing ? accent : muted, fsm, 14, 20, (FcChar8 *)hdr, strlen(hdr));

    int tile_x = 68, tile_y = 30, tile_s = 84;
    XSetForeground(dpy, gc, card_px);
    XFillRectangle(dpy, pm, gc, tile_x, tile_y, tile_s, tile_s);
    XSetForeground(dpy, gc, accent_px);
    XDrawRectangle(dpy, pm, gc, tile_x, tile_y, tile_s, tile_s);

    XSetForeground(dpy, gc, fg_px);
    if (playing) draw_pause(dpy, pm, gc, tile_x + tile_s / 2, tile_y + tile_s / 2, 16);
    else         draw_play(dpy, pm, gc, tile_x + tile_s / 2, tile_y + tile_s / 2, 16);

    char buf[128];
    snprintf(buf, sizeof(buf), "%.22s", title);
    XftDrawStringUtf8(xd, fg, fmd, 14, 136, (FcChar8 *)buf, strlen(buf));

    snprintf(buf, sizeof(buf), "%.24s", artist[0] ? artist : "-");
    XftDrawStringUtf8(xd, muted, fsm, 14, 153, (FcChar8 *)buf, strlen(buf));

    int bar_x = 14, bar_y = 164, bar_w = WIN_W - 28;
    XSetForeground(dpy, gc, card_px);
    XFillRectangle(dpy, pm, gc, bar_x, bar_y, bar_w, 4);
    if (len > 0 && pos >= 0) {
        int fill = (int)((pos / len) * bar_w);
        if (fill > bar_w) fill = bar_w;
        if (fill > 0) {
            XSetForeground(dpy, gc, accent_px);
            XFillRectangle(dpy, pm, gc, bar_x, bar_y, fill, 4);
        }
    }

    XSetForeground(dpy, gc, accent_px);
    draw_prev(dpy, pm, gc, 42, 189, 7);
    draw_next(dpy, pm, gc, 178, 189, 7);

    XSetForeground(dpy, gc, fg_px);
    if (playing) draw_pause(dpy, pm, gc, 110, 189, 7);
    else         draw_play(dpy, pm, gc, 110, 189, 7);

    XCopyArea(dpy, pm, win, gc, 0, 0, WIN_W, WIN_H, 0, 0);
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

    Pixmap pm = XCreatePixmap(dpy, win, WIN_W, WIN_H, DefaultDepth(dpy, scr));
    GC gc = XCreateGC(dpy, win, 0, NULL);
    XftFont *fsm = XftFontOpenName(dpy, scr, FONT_SM);
    XftFont *fmd = XftFontOpenName(dpy, scr, FONT_MD);
    XftDraw *xd = XftDrawCreate(dpy, pm, vis, cmap);
    XftColor fg_c, acc_c, mut_c;
    XftColorAllocName(dpy, vis, cmap, COL_FG, &fg_c);
    XftColorAllocName(dpy, vis, cmap, COL_ACCENT, &acc_c);
    XftColorAllocName(dpy, vis, cmap, COL_MUTED, &mut_c);

    draw(dpy, win, pm, gc, xd, fsm, fmd, &fg_c, &acc_c, &mut_c, bg.pixel, card.pixel, accent.pixel, fg_x.pixel);

    int xfd = ConnectionNumber(dpy);
    int running = 1;
    while (running) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(xfd, &fds);
        struct timeval tv = { .tv_sec = 1, .tv_usec = 0 };
        int ret = select(xfd + 1, &fds, NULL, NULL, &tv);
        if (ret == 0) {
            draw(dpy, win, pm, gc, xd, fsm, fmd, &fg_c, &acc_c, &mut_c, bg.pixel, card.pixel, accent.pixel, fg_x.pixel);
        } else if (ret > 0) {
            while (XPending(dpy)) {
                XEvent ev;
                XNextEvent(dpy, &ev);
                if (ev.type == Expose) {
                    draw(dpy, win, pm, gc, xd, fsm, fmd, &fg_c, &acc_c, &mut_c, bg.pixel, card.pixel, accent.pixel, fg_x.pixel);
                } else if (ev.type == ButtonPress) {
                    if (ev.xbutton.button == 3) {
                        running = 0;
                    } else if (ev.xbutton.button == 1) {
                        int bx = ev.xbutton.x, by = ev.xbutton.y;
                        if (by >= 30 && by <= 114 && bx >= 68 && bx <= 152) {
                            if (system("(playerctl play-pause && pkill -RTMIN+7 dwmblocks) >/dev/null 2>&1 &") == -1) {}
                        } else if (by >= 172) {
                            if (bx < 73) {
                                if (system("(playerctl previous && pkill -RTMIN+7 dwmblocks) >/dev/null 2>&1 &") == -1) {}
                            } else if (bx < 147) {
                                if (system("(playerctl play-pause && pkill -RTMIN+7 dwmblocks) >/dev/null 2>&1 &") == -1) {}
                            } else {
                                if (system("(playerctl next && pkill -RTMIN+7 dwmblocks) >/dev/null 2>&1 &") == -1) {}
                            }
                        }
                        usleep(60000);
                        draw(dpy, win, pm, gc, xd, fsm, fmd, &fg_c, &acc_c, &mut_c, bg.pixel, card.pixel, accent.pixel, fg_x.pixel);
                    }
                } else if (ev.type == KeyPress) {
                    KeySym ks = XLookupKeysym(&ev.xkey, 0);
                    if (ks == XK_Escape || ks == XK_q) running = 0;
                    else if (ks == XK_space) {
                        if (system("(playerctl play-pause && pkill -RTMIN+7 dwmblocks) >/dev/null 2>&1 &") == -1) {}
                        usleep(60000);
                        draw(dpy, win, pm, gc, xd, fsm, fmd, &fg_c, &acc_c, &mut_c, bg.pixel, card.pixel, accent.pixel, fg_x.pixel);
                    }
                }
            }
        }
    }

    XftDrawDestroy(xd);
    XftFontClose(dpy, fsm); XftFontClose(dpy, fmd);
    XFreeGC(dpy, gc);
    XFreePixmap(dpy, pm);
    XDestroyWindow(dpy, win);
    XCloseDisplay(dpy);
    return 0;
}
