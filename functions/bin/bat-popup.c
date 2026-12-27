#include <unistd.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/Xft/Xft.h>

#define WIN_W       250
#define WIN_H       116
#define BAR_H       22

#define COL_BG      "#282a36"
#define COL_ACCENT  "#bd93f9"
#define COL_FG      "#f8f8f2"
#define COL_MUTED   "#6272a4"
#define FONT_NAME   "Liberation Mono:size=10"

static long read_long(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    long v = -1;
    if (fscanf(f, "%ld", &v) != 1) v = -1;
    fclose(f);
    return v;
}

static void draw(Display *dpy, Window win, XftDraw *xd, XftFont *font,
                 XftColor *fg, XftColor *accent, XftColor *muted) {
    XClearWindow(dpy, win);

    long total_now = 0, total_full = 0, total_rate = 0;
    int is_energy = 0;
    char status[32] = "Full";

    DIR *d = opendir("/sys/class/power_supply");
    if (d) {
        struct dirent *de;
        while ((de = readdir(d))) {
            if (strncmp(de->d_name, "BAT", 3) != 0) continue;
            char p[128], st[32] = "";
            snprintf(p, sizeof(p), "/sys/class/power_supply/%s/status", de->d_name);
            FILE *fs = fopen(p, "r");
            if (fs) {
                if (fgets(st, sizeof(st), fs)) st[strcspn(st, "\n")] = '\0';
                fclose(fs);
            }
            if (!strcmp(st, "Discharging")) strcpy(status, "Discharging");
            else if (!strcmp(st, "Charging") && strcmp(status, "Discharging") != 0)
                strcpy(status, "Charging");

            long now, full, rate;
            snprintf(p, sizeof(p), "/sys/class/power_supply/%s/energy_now", de->d_name);
            now = read_long(p);
            if (now >= 0) {
                is_energy = 1;
                snprintf(p, sizeof(p), "/sys/class/power_supply/%s/energy_full", de->d_name);
                full = read_long(p);
                snprintf(p, sizeof(p), "/sys/class/power_supply/%s/power_now", de->d_name);
                rate = read_long(p);
            } else {
                snprintf(p, sizeof(p), "/sys/class/power_supply/%s/charge_now", de->d_name);
                now = read_long(p);
                snprintf(p, sizeof(p), "/sys/class/power_supply/%s/charge_full", de->d_name);
                full = read_long(p);
                snprintf(p, sizeof(p), "/sys/class/power_supply/%s/current_now", de->d_name);
                rate = read_long(p);
            }
            if (now > 0) total_now += now;
            if (full > 0) total_full += full;
            if (rate > 0) total_rate += rate;
        }
        closedir(d);
    }

    int pct = (total_full > 0) ? (int)(total_now * 100 / total_full) : 0;
    char buf[96];

    snprintf(buf, sizeof(buf), "BATTERY");
    XftDrawStringUtf8(xd, accent, font, 14, 24, (FcChar8 *)buf, strlen(buf));

    snprintf(buf, sizeof(buf), "%d%% (%s)", pct, status);
    XftDrawStringUtf8(xd, fg, font, 14, 48, (FcChar8 *)buf, strlen(buf));

    if (total_rate > 0 && !strcmp(status, "Discharging")) {
        long mins = (total_now * 60) / total_rate;
        snprintf(buf, sizeof(buf), "Left:  %ldh %02ldm", mins / 60, mins % 60);
    } else if (total_rate > 0 && !strcmp(status, "Charging")) {
        long mins = ((total_full - total_now) * 60) / total_rate;
        snprintf(buf, sizeof(buf), "Full:  %ldh %02ldm", mins / 60, mins % 60);
    } else {
        snprintf(buf, sizeof(buf), "Time:  On AC / Idle");
    }
    XftDrawStringUtf8(xd, fg, font, 14, 70, (FcChar8 *)buf, strlen(buf));

    if (is_energy && total_rate > 0) {
        snprintf(buf, sizeof(buf), "Draw:  %.1f W", total_rate / 1000000.0);
        XftDrawStringUtf8(xd, muted, font, 14, 94, (FcChar8 *)buf, strlen(buf));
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
        struct timeval tv = { .tv_sec = 2, .tv_usec = 0 };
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
