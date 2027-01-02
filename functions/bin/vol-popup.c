#define _GNU_SOURCE
#include <X11/Xlib.h>
#include <X11/Xft/Xft.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define W 290
#define MAX_SINKS 6

// Dracula Palette
#define COL_BG     0x1e1f29
#define COL_BORDER 0xbd93f9
#define COL_TRACK  0x44475a
#define COL_FILL   0xbd93f9
#define COL_MUTE   0x6272a4
#define COL_ACCENT "#bd93f9"
#define COL_FG     "#f8f8f2"
#define COL_MUTED  "#6272a4"
#define COL_CYAN   "#8be9fd"
#define COL_RED    "#ff5555"

typedef struct {
    char name[128];
    char desc[128];
    int active;
} Sink;

static void run_cmd(const char *cmd, char *out, size_t sz) {
    FILE *fp = popen(cmd, "r");
    if (!fp) { out[0] = '\0'; return; }
    if (!fgets(out, sz, fp)) out[0] = '\0';
    pclose(fp);
    out[strcspn(out, "\r\n")] = 0;
}

static void read_audio_state(int *vol, int *mute, int *mvol, int *mmute, Sink *sinks, int *nsinks) {
    char buf[128];

    run_cmd("pactl get-sink-volume @DEFAULT_SINK@ 2>/dev/null | grep -oP '\\d+(?=%)' | head -n1", buf, sizeof(buf));
    *vol = buf[0] ? atoi(buf) : 0;

    run_cmd("pactl get-sink-mute @DEFAULT_SINK@ 2>/dev/null | awk '{print $2}'", buf, sizeof(buf));
    *mute = (strcmp(buf, "yes") == 0);

    run_cmd("pactl get-source-volume @DEFAULT_SOURCE@ 2>/dev/null | grep -oP '\\d+(?=%)' | head -n1", buf, sizeof(buf));
    *mvol = buf[0] ? atoi(buf) : 0;

    run_cmd("pactl get-source-mute @DEFAULT_SOURCE@ 2>/dev/null | awk '{print $2}'", buf, sizeof(buf));
    *mmute = (strcmp(buf, "yes") == 0);

    char def_sink[128] = "";
    run_cmd("pactl get-default-sink 2>/dev/null", def_sink, sizeof(def_sink));

    *nsinks = 0;
    FILE *fp = popen("pactl list sinks 2>/dev/null | awk '/^[ \t]*Name:/{n=$2} /^[ \t]*Description:/{sub(/^[ \t]*Description: /,\"\"); print n \"\\t\" $0}'", "r");
    if (fp) {
        char line[256];
        while (fgets(line, sizeof(line), fp) && *nsinks < MAX_SINKS) {
            line[strcspn(line, "\r\n")] = 0;
            char *tab = strchr(line, '\t');
            if (!tab) continue;
            *tab = '\0';
            snprintf(sinks[*nsinks].name, sizeof(sinks[*nsinks].name), "%s", line);
            snprintf(sinks[*nsinks].desc, sizeof(sinks[*nsinks].desc), "%s", tab + 1);
            sinks[*nsinks].active = (strcmp(line, def_sink) == 0);
            (*nsinks)++;
        }
        pclose(fp);
    }
}

int main(void) {
    Display *dpy = XOpenDisplay(NULL);
    if (!dpy) return 1;
    int scr = DefaultScreen(dpy);
    int sw = DisplayWidth(dpy, scr);

    int vol = 0, mute = 0, mvol = 0, mmute = 0, nsinks = 0;
    Sink sinks[MAX_SINKS];
    read_audio_state(&vol, &mute, &mvol, &mmute, sinks, &nsinks);

    int h = 152 + (nsinks > 0 ? nsinks * 20 + 8 : 24);

    // Position centered under cursor, clamped to screen
    Window root_ret, child_ret;
    int rx = 0, ry = 0, wx = 0, wy = 0;
    unsigned int mask = 0;
    XQueryPointer(dpy, RootWindow(dpy, scr), &root_ret, &child_ret, &rx, &ry, &wx, &wy, &mask);
    int px = rx - W / 2;
    if (px < 4) px = 4;
    if (px + W > sw - 4) px = sw - W - 4;

    Window win = XCreateSimpleWindow(dpy, RootWindow(dpy, scr), px, 26, W, h, 1, COL_BORDER, COL_BG);
    XSetWindowAttributes swa = { .override_redirect = True };
    XChangeWindowAttributes(dpy, win, CWOverrideRedirect, &swa);
    XSelectInput(dpy, win, ExposureMask | ButtonPressMask | Button1MotionMask | KeyPressMask);
    XMapRaised(dpy, win);

    Pixmap buf = XCreatePixmap(dpy, win, W, h, DefaultDepth(dpy, scr));
    GC gc = XCreateGC(dpy, buf, 0, NULL);
    XftDraw *draw = XftDrawCreate(dpy, buf, DefaultVisual(dpy, scr), DefaultColormap(dpy, scr));
    XftFont *font = XftFontOpenName(dpy, scr, "Terminus:pixelsize=14:antialias=false");

    XftColor c_fg, c_acc, c_mut, c_cyn, c_red;
    XftColorAllocName(dpy, DefaultVisual(dpy, scr), DefaultColormap(dpy, scr), COL_FG, &c_fg);
    XftColorAllocName(dpy, DefaultVisual(dpy, scr), DefaultColormap(dpy, scr), COL_ACCENT, &c_acc);
    XftColorAllocName(dpy, DefaultVisual(dpy, scr), DefaultColormap(dpy, scr), COL_MUTED, &c_mut);
    XftColorAllocName(dpy, DefaultVisual(dpy, scr), DefaultColormap(dpy, scr), COL_CYAN, &c_cyn);
    XftColorAllocName(dpy, DefaultVisual(dpy, scr), DefaultColormap(dpy, scr), COL_RED, &c_red);

    int dirty = 1;
    int drag_target = 0; // 1 = vol, 2 = mic

    while (1) {
        if (dirty) {
            XSetForeground(dpy, gc, COL_BG);
            XFillRectangle(dpy, buf, gc, 0, 0, W, h);

            // VOLUME section
            char vstr[16];
            snprintf(vstr, sizeof(vstr), "%3d%%", vol);
            XftDrawStringUtf8(draw, &c_acc, font, 14, 26, (FcChar8 *)"VOLUME", 6);
            XftDrawStringUtf8(draw, mute ? &c_red : &c_mut, font, 72, 26, (FcChar8 *)"[MUTE]", 6);
            XftDrawStringUtf8(draw, &c_fg,  font, W - 44, 26, (FcChar8 *)vstr, strlen(vstr));

            int sx = 14, sw_bar = W - 28;
            XSetForeground(dpy, gc, COL_TRACK);
            XFillRectangle(dpy, buf, gc, sx, 36, sw_bar, 14);
            int vfill = (vol > 100 ? 100 : vol) * sw_bar / 100;
            XSetForeground(dpy, gc, mute ? COL_MUTE : COL_FILL);
            XFillRectangle(dpy, buf, gc, sx, 36, vfill, 14);

            // MIC section
            char mstr[16];
            snprintf(mstr, sizeof(mstr), "%3d%%", mvol);
            XftDrawStringUtf8(draw, &c_acc, font, 14, 80, (FcChar8 *)"MIC", 3);
            XftDrawStringUtf8(draw, mmute ? &c_red : &c_mut, font, 72, 80, (FcChar8 *)"[MUTE]", 6);
            XftDrawStringUtf8(draw, &c_fg,  font, W - 44, 80, (FcChar8 *)mstr, strlen(mstr));

            XSetForeground(dpy, gc, COL_TRACK);
            XFillRectangle(dpy, buf, gc, sx, 90, sw_bar, 14);
            int mfill = (mvol > 100 ? 100 : mvol) * sw_bar / 100;
            XSetForeground(dpy, gc, mmute ? COL_MUTE : COL_FILL);
            XFillRectangle(dpy, buf, gc, sx, 90, mfill, 14);

            // OUTPUTS section
            XftDrawStringUtf8(draw, &c_acc, font, 14, 134, (FcChar8 *)"OUTPUTS", 7);
            if (nsinks == 0) {
                XftDrawStringUtf8(draw, &c_mut, font, 14, 154, (FcChar8 *)"No outputs found", 16);
            } else {
                for (int i = 0; i < nsinks; i++) {
                    char row[64];
                    snprintf(row, sizeof(row), "%s %.32s", sinks[i].active ? "*" : " ", sinks[i].desc);
                    XftDrawStringUtf8(draw, sinks[i].active ? &c_cyn : &c_fg,
                                      font, 14, 154 + i * 20, (FcChar8 *)row, strlen(row));
                }
            }

            XCopyArea(dpy, buf, win, gc, 0, 0, W, h, 0, 0);
            XFlush(dpy);
            dirty = 0;
        }

        XEvent ev;
        XNextEvent(dpy, &ev);
        if (ev.type == Expose) {
            dirty = 1;
        } else if (ev.type == KeyPress) {
            break;
        } else if (ev.type == ButtonPress) {
            int x = ev.xbutton.x, y = ev.xbutton.y;
            drag_target = 0;
            if (y >= 10 && y <= 30 && x >= 68 && x <= 125) {
                system("pactl set-sink-mute @DEFAULT_SINK@ toggle && pkill -RTMIN+10 dwmblocks &");
                mute = !mute;
                dirty = 1;
            } else if (y >= 32 && y <= 54) {
                drag_target = 1;
                int pct = (x - 14) * 100 / (W - 28);
                if (pct < 0) pct = 0;
                if (pct > 100) pct = 100;
                vol = pct;
                char cmd[128];
                snprintf(cmd, sizeof(cmd), "pactl set-sink-volume @DEFAULT_SINK@ %d%% && pkill -RTMIN+10 dwmblocks &", vol);
                system(cmd);
                dirty = 1;
            } else if (y >= 64 && y <= 84 && x >= 68 && x <= 125) {
                system("pactl set-source-mute @DEFAULT_SOURCE@ toggle &");
                mmute = !mmute;
                dirty = 1;
            } else if (y >= 86 && y <= 108) {
                drag_target = 2;
                int pct = (x - 14) * 100 / (W - 28);
                if (pct < 0) pct = 0;
                if (pct > 100) pct = 100;
                mvol = pct;
                char cmd[128];
                snprintf(cmd, sizeof(cmd), "pactl set-source-volume @DEFAULT_SOURCE@ %d%% &", mvol);
                system(cmd);
                dirty = 1;
            } else if (y >= 140 && y < 140 + nsinks * 20) {
                int idx = (y - 140) / 20;
                if (idx >= 0 && idx < nsinks) {
                    char cmd[256];
                    snprintf(cmd, sizeof(cmd), "pactl set-default-sink '%s' && pkill -RTMIN+10 dwmblocks &", sinks[idx].name);
                    system(cmd);
                    for (int i = 0; i < nsinks; i++) sinks[i].active = (i == idx);
                    dirty = 1;
                }
            } else {
                break;
            }
        } else if (ev.type == MotionNotify && drag_target > 0) {
            // Coalesce motion events for smooth dragging
            while (XCheckTypedEvent(dpy, MotionNotify, &ev));
            int x = ev.xmotion.x;
            int pct = (x - 14) * 100 / (W - 28);
            if (pct < 0) pct = 0;
            if (pct > 100) pct = 100;
            char cmd[128];
            if (drag_target == 1 && pct != vol) {
                vol = pct;
                snprintf(cmd, sizeof(cmd), "pactl set-sink-volume @DEFAULT_SINK@ %d%% && pkill -RTMIN+10 dwmblocks &", vol);
                system(cmd);
                dirty = 1;
            } else if (drag_target == 2 && pct != mvol) {
                mvol = pct;
                snprintf(cmd, sizeof(cmd), "pactl set-source-volume @DEFAULT_SOURCE@ %d%% &", mvol);
                system(cmd);
                dirty = 1;
            }
        }
    }

    XftDrawDestroy(draw);
    XFreePixmap(dpy, buf);
    XCloseDisplay(dpy);
    return 0;
}
