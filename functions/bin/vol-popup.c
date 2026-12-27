#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/Xft/Xft.h>

#define WIN_W       260
#define WIN_H       146
#define BAR_H       22
#define SLIDER_X    16
#define SLIDER_W    (WIN_W - 32)
#define SLIDER_H    14
#define VOL_Y       44
#define MIC_Y       108

#define COL_BG      "#282a36"
#define COL_TRACK   "#44475a"
#define COL_ACCENT  "#bd93f9"
#define COL_MUTED   "#6272a4"
#define COL_FG      "#f8f8f2"
#define FONT_NAME   "Liberation Mono:size=10"

static void get_audio(const char *target, int *pct, int *muted) {
    char cmd[64];
    snprintf(cmd, sizeof(cmd), "wpctl get-volume %s", target);
    FILE *p = popen(cmd, "r");
    *pct = 0;
    *muted = 0;
    if (!p) return;
    char buf[128] = "";
    if (fgets(buf, sizeof(buf), p)) {
        double v = 0.0;
        if (sscanf(buf, "Volume: %lf", &v) == 1) *pct = (int)(v * 100.0 + 0.5);
        if (strstr(buf, "MUTED")) *muted = 1;
    }
    pclose(p);
    if (*pct < 0) *pct = 0;
    if (*pct > 100) *pct = 100;
}

static void set_audio(const char *target, int pct, int notify_bar) {
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    char cmd[128];
    if (notify_bar)
        snprintf(cmd, sizeof(cmd), "wpctl set-volume %s %d%% && pkill -RTMIN+10 dwmblocks", target, pct);
    else
        snprintf(cmd, sizeof(cmd), "wpctl set-volume %s %d%%", target, pct);
    if (system(cmd) == -1) {}
}

static void toggle_mute(const char *target, int notify_bar) {
    char cmd[128];
    if (notify_bar)
        snprintf(cmd, sizeof(cmd), "wpctl set-mute %s toggle && pkill -RTMIN+10 dwmblocks", target);
    else
        snprintf(cmd, sizeof(cmd), "wpctl set-mute %s toggle", target);
    if (system(cmd) == -1) {}
}

static void draw_slider(Display *dpy, Window win, GC gc, XftDraw *xd, XftFont *font,
                        XftColor *fg, XftColor *accent, XftColor *muted_c,
                        unsigned long track_px, unsigned long accent_px, unsigned long muted_px,
                        const char *label, int y_bar, int val, int is_muted) {
    char buf[64];
    XftDrawStringUtf8(xd, accent, font, 16, y_bar - 14, (FcChar8 *)label, strlen(label));

    if (is_muted)
        snprintf(buf, sizeof(buf), "MUTED");
    else
        snprintf(buf, sizeof(buf), "%3d%%", val);
    XftDrawStringUtf8(xd, is_muted ? muted_c : fg, font, WIN_W - 56, y_bar - 14, (FcChar8 *)buf, strlen(buf));

    XSetForeground(dpy, gc, track_px);
    XFillRectangle(dpy, win, gc, SLIDER_X, y_bar, SLIDER_W, SLIDER_H);

    int fill_w = (SLIDER_W * val) / 100;
    if (fill_w > 0) {
        XSetForeground(dpy, gc, is_muted ? muted_px : accent_px);
        XFillRectangle(dpy, win, gc, SLIDER_X, y_bar, fill_w, SLIDER_H);
    }
}

static void draw(Display *dpy, Window win, GC gc, XftDraw *xd, XftFont *font,
                 XftColor *fg, XftColor *accent, XftColor *muted_c,
                 unsigned long track_px, unsigned long accent_px, unsigned long muted_px,
                 int vol, int vol_m, int mic, int mic_m) {
    XClearWindow(dpy, win);
    draw_slider(dpy, win, gc, xd, font, fg, accent, muted_c, track_px, accent_px, muted_px,
                "VOLUME", VOL_Y, vol, vol_m);
    draw_slider(dpy, win, gc, xd, font, fg, accent, muted_c, track_px, accent_px, muted_px,
                "MICROPHONE", MIC_Y, mic, mic_m);
    XFlush(dpy);
}

int main(void) {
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

    XColor bg, track, accent, muted;
    XParseColor(dpy, cmap, COL_BG, &bg);         XAllocColor(dpy, cmap, &bg);
    XParseColor(dpy, cmap, COL_TRACK, &track);   XAllocColor(dpy, cmap, &track);
    XParseColor(dpy, cmap, COL_ACCENT, &accent); XAllocColor(dpy, cmap, &accent);
    XParseColor(dpy, cmap, COL_MUTED, &muted);   XAllocColor(dpy, cmap, &muted);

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
    XftColor fg_c, acc_c, mut_c;
    XftColorAllocName(dpy, vis, cmap, COL_FG, &fg_c);
    XftColorAllocName(dpy, vis, cmap, COL_ACCENT, &acc_c);
    XftColorAllocName(dpy, vis, cmap, COL_MUTED, &mut_c);

    int vol, vol_m, mic, mic_m;
    get_audio("@DEFAULT_AUDIO_SINK@", &vol, &vol_m);
    get_audio("@DEFAULT_AUDIO_SOURCE@", &mic, &mic_m);
    draw(dpy, win, gc, xd, font, &fg_c, &acc_c, &mut_c, track.pixel, accent.pixel, muted.pixel, vol, vol_m, mic, mic_m);

    int active_slider = 0; /* 0 = vol, 1 = mic */
    int running = 1;
    while (running) {
        XEvent ev;
        XNextEvent(dpy, &ev);
        if (ev.type == Expose) {
            draw(dpy, win, gc, xd, font, &fg_c, &acc_c, &mut_c, track.pixel, accent.pixel, muted.pixel, vol, vol_m, mic, mic_m);
        } else if (ev.type == ButtonPress) {
            int is_mic = (ev.xbutton.y > 75);
            active_slider = is_mic;
            if (ev.xbutton.button == 3) {
                running = 0;
            } else if (ev.xbutton.button == 2) {
                if (is_mic) { toggle_mute("@DEFAULT_AUDIO_SOURCE@", 0); mic_m = !mic_m; }
                else        { toggle_mute("@DEFAULT_AUDIO_SINK@", 1);   vol_m = !vol_m; }
                draw(dpy, win, gc, xd, font, &fg_c, &acc_c, &mut_c, track.pixel, accent.pixel, muted.pixel, vol, vol_m, mic, mic_m);
            } else if (ev.xbutton.button == 4 || ev.xbutton.button == 5) {
                int delta = (ev.xbutton.button == 4) ? 5 : -5;
                if (is_mic) {
                    mic = mic + delta; if (mic < 0) mic = 0; if (mic > 100) mic = 100;
                    set_audio("@DEFAULT_AUDIO_SOURCE@", mic, 0);
                } else {
                    vol = vol + delta; if (vol < 0) vol = 0; if (vol > 100) vol = 100;
                    set_audio("@DEFAULT_AUDIO_SINK@", vol, 1);
                }
                draw(dpy, win, gc, xd, font, &fg_c, &acc_c, &mut_c, track.pixel, accent.pixel, muted.pixel, vol, vol_m, mic, mic_m);
            } else if (ev.xbutton.button == 1) {
                int rel = ev.xbutton.x - SLIDER_X;
                int nv = (rel * 100) / SLIDER_W;
                if (nv < 0) nv = 0;
                if (nv > 100) nv = 100;
                if (is_mic) { mic = nv; set_audio("@DEFAULT_AUDIO_SOURCE@", mic, 0); }
                else        { vol = nv; set_audio("@DEFAULT_AUDIO_SINK@", vol, 1); }
                draw(dpy, win, gc, xd, font, &fg_c, &acc_c, &mut_c, track.pixel, accent.pixel, muted.pixel, vol, vol_m, mic, mic_m);
            }
        } else if (ev.type == MotionNotify) {
            int rel = ev.xmotion.x - SLIDER_X;
            int nv = (rel * 100) / SLIDER_W;
            if (nv < 0) nv = 0;
            if (nv > 100) nv = 100;
            if (active_slider && nv != mic) {
                mic = nv;
                set_audio("@DEFAULT_AUDIO_SOURCE@", mic, 0);
                draw(dpy, win, gc, xd, font, &fg_c, &acc_c, &mut_c, track.pixel, accent.pixel, muted.pixel, vol, vol_m, mic, mic_m);
            } else if (!active_slider && nv != vol) {
                vol = nv;
                set_audio("@DEFAULT_AUDIO_SINK@", vol, 1);
                draw(dpy, win, gc, xd, font, &fg_c, &acc_c, &mut_c, track.pixel, accent.pixel, muted.pixel, vol, vol_m, mic, mic_m);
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
