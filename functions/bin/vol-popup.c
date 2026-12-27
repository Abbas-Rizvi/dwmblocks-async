#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/Xft/Xft.h>

#define WIN_W       280
#define BAR_H       22
#define SLIDER_X    16
#define SLIDER_W    (WIN_W - 32)
#define SLIDER_H    14
#define VOL_Y       40
#define MIC_Y       98
#define SINK_HDR_Y  140
#define SINK_LIST_Y 150
#define ROW_H       22
#define MAX_SINKS   6

#define COL_BG      "#282a36"
#define COL_TRACK   "#44475a"
#define COL_ACCENT  "#bd93f9"
#define COL_RED     "#ff5555"
#define COL_MUTED   "#6272a4"
#define COL_FG      "#f8f8f2"
#define FONT_NAME   "Liberation Mono:size=10"

typedef struct {
    int id;
    int is_default;
    char name[48];
} Sink;

static Sink sinks[MAX_SINKS];
static int sink_count = 0;

static long long now_ms(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (long long)tv.tv_sec * 1000LL + tv.tv_usec / 1000;
}

static void load_sinks(void) {
    sink_count = 0;
    FILE *p = popen("wpctl status", "r");
    if (!p) return;

    char line[256];
    int in_audio = 0, in_sinks = 0;
    while (fgets(line, sizeof(line), p) && sink_count < MAX_SINKS) {
        if (strstr(line, "Audio")) { in_audio = 1; continue; }
        if (in_audio && strstr(line, "Video")) break;
        if (in_audio && strstr(line, "Sinks:")) { in_sinks = 1; continue; }
        if (in_sinks && (strstr(line, "Sources:") || strstr(line, "Filters:") || strstr(line, "Streams:"))) {
            in_sinks = 0;
            continue;
        }
        if (!in_sinks) continue;

        char *dot = strchr(line, '.');
        if (!dot) continue;

        char *num = dot - 1;
        while (num > line && isdigit((unsigned char)*num)) num--;
        num++;
        int id = atoi(num);
        if (id <= 0) continue;

        int def = (strchr(line, '*') != NULL && strchr(line, '*') < dot);
        char *name = dot + 1;
        while (*name == ' ') name++;
        char *bracket = strstr(name, "[vol:");
        if (bracket) *bracket = '\0';
        size_t len = strlen(name);
        while (len > 0 && (name[len-1] == ' ' || name[len-1] == '\n')) name[--len] = '\0';

        sinks[sink_count].id = id;
        sinks[sink_count].is_default = def;
        snprintf(sinks[sink_count].name, sizeof(sinks[sink_count].name), "%s", name);
        sink_count++;
    }
    pclose(p);
}

static void get_audio(const char *target, int *pct, int *muted) {
    char cmd[64];
    snprintf(cmd, sizeof(cmd), "wpctl get-volume %s", target);
    FILE *p = popen(cmd, "r");
    *pct = 0; *muted = 0;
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

static void set_audio_async(const char *target, int pct, int notify_bar) {
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    char cmd[128];
    if (notify_bar)
        snprintf(cmd, sizeof(cmd), "(wpctl set-volume %s %d%% && pkill -RTMIN+10 dwmblocks) >/dev/null 2>&1 &", target, pct);
    else
        snprintf(cmd, sizeof(cmd), "wpctl set-volume %s %d%% >/dev/null 2>&1 &", target, pct);
    if (system(cmd) == -1) {}
}

static void toggle_mute_async(const char *target, int notify_bar) {
    char cmd[128];
    if (notify_bar)
        snprintf(cmd, sizeof(cmd), "(wpctl set-mute %s toggle && pkill -RTMIN+10 dwmblocks) >/dev/null 2>&1 &", target);
    else
        snprintf(cmd, sizeof(cmd), "wpctl set-mute %s toggle >/dev/null 2>&1 &", target);
    if (system(cmd) == -1) {}
}

static void draw_slider(Display *dpy, Pixmap pm, GC gc, XftDraw *xd, XftFont *font,
                        XftColor *fg, XftColor *accent, XftColor *red_c, XftColor *muted_c,
                        unsigned long track_px, unsigned long accent_px, unsigned long muted_px,
                        const char *label, int btn_x, int y_bar, int val, int is_muted) {
    char buf[64];
    XftDrawStringUtf8(xd, accent, font, 16, y_bar - 12, (FcChar8 *)label, strlen(label));

    const char *mbtn = is_muted ? "[MUTED]" : "[MUTE]";
    XftDrawStringUtf8(xd, is_muted ? red_c : muted_c, font, btn_x, y_bar - 12, (FcChar8 *)mbtn, strlen(mbtn));

    snprintf(buf, sizeof(buf), "%3d%%", val);
    XftDrawStringUtf8(xd, is_muted ? muted_c : fg, font, WIN_W - 48, y_bar - 12, (FcChar8 *)buf, strlen(buf));

    XSetForeground(dpy, gc, track_px);
    XFillRectangle(dpy, pm, gc, SLIDER_X, y_bar, SLIDER_W, SLIDER_H);

    int fill_w = (SLIDER_W * val) / 100;
    if (fill_w > 0) {
        XSetForeground(dpy, gc, is_muted ? muted_px : accent_px);
        XFillRectangle(dpy, pm, gc, SLIDER_X, y_bar, fill_w, SLIDER_H);
    }
}

static void draw(Display *dpy, Window win, Pixmap pm, int win_h, GC gc, XftDraw *xd, XftFont *font,
                 XftColor *fg, XftColor *accent, XftColor *red_c, XftColor *muted_c,
                 unsigned long bg_px, unsigned long track_px, unsigned long accent_px, unsigned long muted_px,
                 int vol, int vol_m, int mic, int mic_m, int hover_sink) {
    XSetForeground(dpy, gc, bg_px);
    XFillRectangle(dpy, pm, gc, 0, 0, WIN_W, win_h);

    draw_slider(dpy, pm, gc, xd, font, fg, accent, red_c, muted_c, track_px, accent_px, muted_px,
                "VOLUME", 80, VOL_Y, vol, vol_m);
    draw_slider(dpy, pm, gc, xd, font, fg, accent, red_c, muted_c, track_px, accent_px, muted_px,
                "MIC", 80, MIC_Y, mic, mic_m);

    const char *hdr = "OUTPUTS";
    XftDrawStringUtf8(xd, accent, font, 16, SINK_HDR_Y, (FcChar8 *)hdr, strlen(hdr));

    for (int i = 0; i < sink_count; i++) {
        int y = SINK_LIST_Y + i * ROW_H;
        if (i == hover_sink) {
            XSetForeground(dpy, gc, track_px);
            XFillRectangle(dpy, pm, gc, 6, y, WIN_W - 12, ROW_H);
        }
        char buf[64];
        snprintf(buf, sizeof(buf), "%c %.26s", sinks[i].is_default ? '*' : ' ', sinks[i].name);
        XftDrawStringUtf8(xd, sinks[i].is_default ? accent : fg, font, 12, y + 15, (FcChar8 *)buf, strlen(buf));
    }

    XCopyArea(dpy, pm, win, gc, 0, 0, WIN_W, win_h, 0, 0);
    XFlush(dpy);
}

int main(void) {
    for (int fd = 3; fd < 256; fd++) close(fd);

    Display *dpy = XOpenDisplay(NULL);
    if (!dpy) return 1;

    load_sinks();
    int win_h = SINK_LIST_Y + (sink_count > 0 ? sink_count : 1) * ROW_H + 10;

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
    swa.event_mask = ExposureMask | ButtonPressMask | ButtonReleaseMask | Button1MotionMask | PointerMotionMask | KeyPressMask;

    Window win = XCreateWindow(dpy, root, x, BAR_H, WIN_W, win_h, 1,
                               DefaultDepth(dpy, scr), InputOutput, vis,
                               CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWEventMask,
                               &swa);
    XMapRaised(dpy, win);
    XSetInputFocus(dpy, win, RevertToPointerRoot, CurrentTime);

    Pixmap pm = XCreatePixmap(dpy, win, WIN_W, win_h, DefaultDepth(dpy, scr));
    GC gc = XCreateGC(dpy, win, 0, NULL);
    XftFont *font = XftFontOpenName(dpy, scr, FONT_NAME);
    XftDraw *xd = XftDrawCreate(dpy, pm, vis, cmap);
    XftColor fg_c, acc_c, red_c, mut_c;
    XftColorAllocName(dpy, vis, cmap, COL_FG, &fg_c);
    XftColorAllocName(dpy, vis, cmap, COL_ACCENT, &acc_c);
    XftColorAllocName(dpy, vis, cmap, COL_RED, &red_c);
    XftColorAllocName(dpy, vis, cmap, COL_MUTED, &mut_c);

    int vol, vol_m, mic, mic_m;
    get_audio("@DEFAULT_AUDIO_SINK@", &vol, &vol_m);
    get_audio("@DEFAULT_AUDIO_SOURCE@", &mic, &mic_m);

    int active_slider = -1;
    int hover_sink = -1;
    long long last_cmd_ms = 0;
    draw(dpy, win, pm, win_h, gc, xd, font, &fg_c, &acc_c, &red_c, &mut_c,
         bg.pixel, track.pixel, accent.pixel, muted.pixel, vol, vol_m, mic, mic_m, hover_sink);

    int running = 1;
    while (running) {
        XEvent ev;
        XNextEvent(dpy, &ev);
        if (ev.type == Expose) {
            draw(dpy, win, pm, win_h, gc, xd, font, &fg_c, &acc_c, &red_c, &mut_c,
                 bg.pixel, track.pixel, accent.pixel, muted.pixel, vol, vol_m, mic, mic_m, hover_sink);
        } else if (ev.type == ButtonPress) {
            int bx = ev.xbutton.x, by = ev.xbutton.y;
            if (ev.xbutton.button == 3) {
                running = 0;
            } else if (by >= SINK_LIST_Y && ev.xbutton.button == 1) {
                int idx = (by - SINK_LIST_Y) / ROW_H;
                if (idx >= 0 && idx < sink_count) {
                    char cmd[64];
                    snprintf(cmd, sizeof(cmd), "wpctl set-default %d && pkill -RTMIN+10 dwmblocks", sinks[idx].id);
                    if (system(cmd) == -1) {}
                    load_sinks();
                    get_audio("@DEFAULT_AUDIO_SINK@", &vol, &vol_m);
                    draw(dpy, win, pm, win_h, gc, xd, font, &fg_c, &acc_c, &red_c, &mut_c,
                         bg.pixel, track.pixel, accent.pixel, muted.pixel, vol, vol_m, mic, mic_m, hover_sink);
                }
            } else if (by < SINK_HDR_Y - 12) {
                int is_mic = (by > 68);
                if (ev.xbutton.button == 1 && bx >= 76 && bx <= 156 &&
                    ((!is_mic && by < VOL_Y - 2) || (is_mic && by < MIC_Y - 2))) {
                    /* Clicked [MUTE] / [MUTED] button */
                    active_slider = -1;
                    if (is_mic) { toggle_mute_async("@DEFAULT_AUDIO_SOURCE@", 0); mic_m = !mic_m; }
                    else        { toggle_mute_async("@DEFAULT_AUDIO_SINK@", 1);   vol_m = !vol_m; }
                } else if (ev.xbutton.button == 2) {
                    if (is_mic) { toggle_mute_async("@DEFAULT_AUDIO_SOURCE@", 0); mic_m = !mic_m; }
                    else        { toggle_mute_async("@DEFAULT_AUDIO_SINK@", 1);   vol_m = !vol_m; }
                } else if (ev.xbutton.button == 4 || ev.xbutton.button == 5) {
                    int delta = (ev.xbutton.button == 4) ? 5 : -5;
                    if (is_mic) {
                        mic += delta; if (mic < 0) mic = 0; if (mic > 100) mic = 100;
                        set_audio_async("@DEFAULT_AUDIO_SOURCE@", mic, 0);
                    } else {
                        vol += delta; if (vol < 0) vol = 0; if (vol > 100) vol = 100;
                        set_audio_async("@DEFAULT_AUDIO_SINK@", vol, 1);
                    }
                } else if (ev.xbutton.button == 1) {
                    active_slider = is_mic;
                    int rel = bx - SLIDER_X;
                    int nv = (rel * 100) / SLIDER_W;
                    if (nv < 0) nv = 0; if (nv > 100) nv = 100;
                    if (is_mic) { mic = nv; set_audio_async("@DEFAULT_AUDIO_SOURCE@", mic, 0); }
                    else        { vol = nv; set_audio_async("@DEFAULT_AUDIO_SINK@", vol, 0); }
                    last_cmd_ms = now_ms();
                }
                draw(dpy, win, pm, win_h, gc, xd, font, &fg_c, &acc_c, &red_c, &mut_c,
                     bg.pixel, track.pixel, accent.pixel, muted.pixel, vol, vol_m, mic, mic_m, hover_sink);
            }
        } else if (ev.type == MotionNotify) {
            while (XCheckTypedWindowEvent(dpy, win, MotionNotify, &ev)) {}

            if (ev.xmotion.state & Button1Mask) {
                int rel = ev.xmotion.x - SLIDER_X;
                int nv = (rel * 100) / SLIDER_W;
                if (nv < 0) nv = 0; if (nv > 100) nv = 100;
                long long t = now_ms();
                if (active_slider == 1 && nv != mic) {
                    mic = nv;
                    draw(dpy, win, pm, win_h, gc, xd, font, &fg_c, &acc_c, &red_c, &mut_c,
                         bg.pixel, track.pixel, accent.pixel, muted.pixel, vol, vol_m, mic, mic_m, hover_sink);
                    if (t - last_cmd_ms >= 50) {
                        set_audio_async("@DEFAULT_AUDIO_SOURCE@", mic, 0);
                        last_cmd_ms = t;
                    }
                } else if (active_slider == 0 && nv != vol) {
                    vol = nv;
                    draw(dpy, win, pm, win_h, gc, xd, font, &fg_c, &acc_c, &red_c, &mut_c,
                         bg.pixel, track.pixel, accent.pixel, muted.pixel, vol, vol_m, mic, mic_m, hover_sink);
                    if (t - last_cmd_ms >= 50) {
                        set_audio_async("@DEFAULT_AUDIO_SINK@", vol, 0);
                        last_cmd_ms = t;
                    }
                }
            } else {
                int idx = (ev.xmotion.y >= SINK_LIST_Y) ? (ev.xmotion.y - SINK_LIST_Y) / ROW_H : -1;
                if (idx >= sink_count) idx = -1;
                if (idx != hover_sink) {
                    hover_sink = idx;
                    draw(dpy, win, pm, win_h, gc, xd, font, &fg_c, &acc_c, &red_c, &mut_c,
                         bg.pixel, track.pixel, accent.pixel, muted.pixel, vol, vol_m, mic, mic_m, hover_sink);
                }
            }
        } else if (ev.type == ButtonRelease) {
            if (active_slider == 0) {
                set_audio_async("@DEFAULT_AUDIO_SINK@", vol, 1);
            } else if (active_slider == 1) {
                set_audio_async("@DEFAULT_AUDIO_SOURCE@", mic, 0);
            }
            active_slider = -1;
        } else if (ev.type == KeyPress) {
            KeySym ks = XLookupKeysym(&ev.xkey, 0);
            if (ks == XK_Escape || ks == XK_q) running = 0;
        }
    }

    XftDrawDestroy(xd);
    XftFontClose(dpy, font);
    XFreeGC(dpy, gc);
    XFreePixmap(dpy, pm);
    XDestroyWindow(dpy, win);
    XCloseDisplay(dpy);
    return 0;
}
