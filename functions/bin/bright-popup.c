#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/Xft/Xft.h>

#define WIN_W       260
#define WIN_H       156
#define BAR_H       22
#define SLIDER_X    16
#define SLIDER_W    (WIN_W - 32)
#define SLIDER_H    14
#define BRIGHT_Y    44
#define NIGHT_Y     116

#define STATE_FILE  "/tmp/dwm-nightmode"

#define COL_BG      "#282a36"
#define COL_TRACK   "#44475a"
#define COL_ACCENT  "#bd93f9"
#define COL_WARM    "#ffb86c"
#define COL_MUTED   "#6272a4"
#define COL_FG      "#f8f8f2"
#define FONT_NAME   "Liberation Mono:size=10"

static char bl_path[128] = "";
static long bl_max = 0;

static long long now_ms(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (long long)tv.tv_sec * 1000LL + tv.tv_usec / 1000;
}

static void init_backlight(void) {
    DIR *d = opendir("/sys/class/backlight");
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d))) {
        if (de->d_name[0] == '.') continue;
        char max_p[160];
        snprintf(max_p, sizeof(max_p), "/sys/class/backlight/%s/max_brightness", de->d_name);
        FILE *f = fopen(max_p, "r");
        if (f) {
            if (fscanf(f, "%ld", &bl_max) == 1 && bl_max > 0) {
                snprintf(bl_path, sizeof(bl_path), "/sys/class/backlight/%s/brightness", de->d_name);
                fclose(f);
                break;
            }
            fclose(f);
        }
    }
    closedir(d);
}

static int get_brightness(void) {
    if (bl_path[0] && bl_max > 0) {
        FILE *f = fopen(bl_path, "r");
        if (f) {
            long cur = 0;
            if (fscanf(f, "%ld", &cur) == 1) {
                fclose(f);
                int pct = (int)((cur * 100 + bl_max / 2) / bl_max);
                return pct < 1 ? 1 : (pct > 100 ? 100 : pct);
            }
            fclose(f);
        }
    }
    FILE *p = popen("light -G", "r");
    if (!p) return 50;
    double val = 50.0;
    if (fscanf(p, "%lf", &val) != 1) val = 50.0;
    pclose(p);
    int v = (int)(val + 0.5);
    return v < 1 ? 1 : (v > 100 ? 100 : v);
}

static void set_brightness_fast(int val) {
    if (val < 1) val = 1;
    if (val > 100) val = 100;

    /* Fast path: direct kernel sysfs write (0 forks, <0.05ms) */
    if (bl_path[0] && bl_max > 0) {
        int fd = open(bl_path, O_WRONLY);
        if (fd >= 0) {
            long raw = (val * bl_max) / 100;
            if (raw < 1) raw = 1;
            char num[32];
            int len = snprintf(num, sizeof(num), "%ld\n", raw);
            if (write(fd, num, len) > 0) {
                close(fd);
                return;
            }
            close(fd);
        }
    }

    /* Fallback: non-blocking light */
    char cmd[64];
    snprintf(cmd, sizeof(cmd), "light -S %d >/dev/null 2>&1 &", val);
    if (system(cmd) == -1) {}
}

static void notify_bar(void) {
    if (system("pkill -RTMIN+11 dwmblocks >/dev/null 2>&1 &") == -1) {}
}

static void load_night_state(int *enabled, int *level) {
    *enabled = 0;
    *level = 50;
    FILE *f = fopen(STATE_FILE, "r");
    if (!f) return;
    if (fscanf(f, "%d %d", enabled, level) != 2) {
        *enabled = 0;
        *level = 50;
    }
    fclose(f);
    if (*level < 0) *level = 0;
    if (*level > 100) *level = 100;
}

static void save_night_state(int enabled, int level) {
    FILE *f = fopen(STATE_FILE, "w");
    if (!f) return;
    fprintf(f, "%d %d\n", enabled, level);
    fclose(f);
}

static int level_to_kelvin(int level) {
    return 6500 - (level * 45);
}

static void apply_night_mode_async(int enabled, int level) {
    save_night_state(enabled, level);
    char cmd[256];
    if (!enabled) {
        snprintf(cmd, sizeof(cmd),
                 "(pkill -x xflux 2>/dev/null; redshift -x >/dev/null 2>&1) &");
    } else {
        int k = level_to_kelvin(level);
        snprintf(cmd, sizeof(cmd),
                 "(if command -v redshift >/dev/null 2>&1; then "
                 "  redshift -P -O %d >/dev/null 2>&1; "
                 "elif command -v xflux >/dev/null 2>&1; then "
                 "  pkill -x xflux 2>/dev/null; xflux -l 43.8 -g -79.1 -k %d >/dev/null 2>&1; "
                 "fi) &", k, k);
    }
    if (system(cmd) == -1) {}
}

static void draw(Display *dpy, Window win, Pixmap pm, GC gc, XftDraw *xd, XftFont *font,
                 XftColor *fg, XftColor *accent, XftColor *warm, XftColor *muted,
                 unsigned long bg_px, unsigned long track_px, unsigned long accent_px,
                 unsigned long warm_px, unsigned long muted_px,
                 int bright, int night_on, int night_lvl) {
    XSetForeground(dpy, gc, bg_px);
    XFillRectangle(dpy, pm, gc, 0, 0, WIN_W, WIN_H);

    char buf[64];

    /* BRIGHTNESS */
    XftDrawStringUtf8(xd, accent, font, 16, BRIGHT_Y - 14, (FcChar8 *)"BRIGHTNESS", 10);
    snprintf(buf, sizeof(buf), "%3d%%", bright);
    XftDrawStringUtf8(xd, fg, font, WIN_W - 48, BRIGHT_Y - 14, (FcChar8 *)buf, strlen(buf));

    XSetForeground(dpy, gc, track_px);
    XFillRectangle(dpy, pm, gc, SLIDER_X, BRIGHT_Y, SLIDER_W, SLIDER_H);

    int b_fill = (SLIDER_W * bright) / 100;
    if (b_fill < 2) b_fill = 2;
    XSetForeground(dpy, gc, accent_px);
    XFillRectangle(dpy, pm, gc, SLIDER_X, BRIGHT_Y, b_fill, SLIDER_H);

    /* NIGHT MODE */
    XftDrawStringUtf8(xd, night_on ? warm : muted, font, 16, NIGHT_Y - 14, (FcChar8 *)"NIGHT", 5);
    const char *tbtn = night_on ? "[ON]" : "[OFF]";
    XftDrawStringUtf8(xd, night_on ? warm : muted, font, 70, NIGHT_Y - 14, (FcChar8 *)tbtn, strlen(tbtn));

    snprintf(buf, sizeof(buf), "%4dK", level_to_kelvin(night_lvl));
    XftDrawStringUtf8(xd, night_on ? fg : muted, font, WIN_W - 56, NIGHT_Y - 14, (FcChar8 *)buf, strlen(buf));

    XSetForeground(dpy, gc, track_px);
    XFillRectangle(dpy, pm, gc, SLIDER_X, NIGHT_Y, SLIDER_W, SLIDER_H);

    int n_fill = (SLIDER_W * night_lvl) / 100;
    if (n_fill > 0) {
        XSetForeground(dpy, gc, night_on ? warm_px : muted_px);
        XFillRectangle(dpy, pm, gc, SLIDER_X, NIGHT_Y, n_fill, SLIDER_H);
    }

    XCopyArea(dpy, pm, win, gc, 0, 0, WIN_W, WIN_H, 0, 0);
    XFlush(dpy);
}

int main(void) {
    for (int fd = 3; fd < 256; fd++) close(fd);
    init_backlight();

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

    XColor bg, track, accent, warm, muted;
    XParseColor(dpy, cmap, COL_BG, &bg);         XAllocColor(dpy, cmap, &bg);
    XParseColor(dpy, cmap, COL_TRACK, &track);   XAllocColor(dpy, cmap, &track);
    XParseColor(dpy, cmap, COL_ACCENT, &accent); XAllocColor(dpy, cmap, &accent);
    XParseColor(dpy, cmap, COL_WARM, &warm);     XAllocColor(dpy, cmap, &warm);
    XParseColor(dpy, cmap, COL_MUTED, &muted);   XAllocColor(dpy, cmap, &muted);

    XSetWindowAttributes swa = {0};
    swa.override_redirect = True;
    swa.background_pixel = bg.pixel;
    swa.border_pixel = accent.pixel;
    swa.event_mask = ExposureMask | ButtonPressMask | ButtonReleaseMask | Button1MotionMask | KeyPressMask;

    Window win = XCreateWindow(dpy, root, x, BAR_H, WIN_W, WIN_H, 1,
                               DefaultDepth(dpy, scr), InputOutput, vis,
                               CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWEventMask,
                               &swa);
    XMapRaised(dpy, win);
    XSetInputFocus(dpy, win, RevertToPointerRoot, CurrentTime);

    Pixmap pm = XCreatePixmap(dpy, win, WIN_W, WIN_H, DefaultDepth(dpy, scr));
    GC gc = XCreateGC(dpy, win, 0, NULL);
    XftFont *font = XftFontOpenName(dpy, scr, FONT_NAME);
    XftDraw *xd = XftDrawCreate(dpy, pm, vis, cmap);
    XftColor fg_c, acc_c, warm_c, mut_c;
    XftColorAllocName(dpy, vis, cmap, COL_FG, &fg_c);
    XftColorAllocName(dpy, vis, cmap, COL_ACCENT, &acc_c);
    XftColorAllocName(dpy, vis, cmap, COL_WARM, &warm_c);
    XftColorAllocName(dpy, vis, cmap, COL_MUTED, &mut_c);

    int bright = get_brightness();
    int night_on = 0, night_lvl = 50;
    load_night_state(&night_on, &night_lvl);

    draw(dpy, win, pm, gc, xd, font, &fg_c, &acc_c, &warm_c, &mut_c,
         bg.pixel, track.pixel, accent.pixel, warm.pixel, muted.pixel,
         bright, night_on, night_lvl);

    int active_slider = -1;
    long long last_night_ms = 0;
    int running = 1;

    while (running) {
        XEvent ev;
        XNextEvent(dpy, &ev);
        if (ev.type == Expose) {
            draw(dpy, win, pm, gc, xd, font, &fg_c, &acc_c, &warm_c, &mut_c,
                 bg.pixel, track.pixel, accent.pixel, warm.pixel, muted.pixel,
                 bright, night_on, night_lvl);
        } else if (ev.type == ButtonPress) {
            int bx = ev.xbutton.x, by = ev.xbutton.y;
            if (ev.xbutton.button == 3) {
                running = 0;
            } else if (ev.xbutton.button == 4 || ev.xbutton.button == 5) {
                int delta = (ev.xbutton.button == 4) ? 5 : -5;
                if (by < 80) {
                    bright += delta;
                    if (bright < 1) bright = 1;
                    if (bright > 100) bright = 100;
                    set_brightness_fast(bright);
                    notify_bar();
                } else {
                    night_lvl += delta;
                    if (night_lvl < 0) night_lvl = 0;
                    if (night_lvl > 100) night_lvl = 100;
                    night_on = 1;
                    apply_night_mode_async(night_on, night_lvl);
                }
                draw(dpy, win, pm, gc, xd, font, &fg_c, &acc_c, &warm_c, &mut_c,
                     bg.pixel, track.pixel, accent.pixel, warm.pixel, muted.pixel,
                     bright, night_on, night_lvl);
            } else if (ev.xbutton.button == 1) {
                if (by < 80) {
                    active_slider = 0;
                    int nv = ((bx - SLIDER_X) * 100) / SLIDER_W;
                    if (nv < 1) nv = 1;
                    if (nv > 100) nv = 100;
                    bright = nv;
                    set_brightness_fast(bright);
                } else if (by >= 80 && by < NIGHT_Y - 2 && bx >= 14 && bx <= 130) {
                    active_slider = -1;
                    night_on = !night_on;
                    apply_night_mode_async(night_on, night_lvl);
                } else if (by >= NIGHT_Y - 4) {
                    active_slider = 1;
                    int nv = ((bx - SLIDER_X) * 100) / SLIDER_W;
                    if (nv < 0) nv = 0;
                    if (nv > 100) nv = 100;
                    night_lvl = nv;
                    night_on = 1;
                    apply_night_mode_async(night_on, night_lvl);
                    last_night_ms = now_ms();
                }
                draw(dpy, win, pm, gc, xd, font, &fg_c, &acc_c, &warm_c, &mut_c,
                     bg.pixel, track.pixel, accent.pixel, warm.pixel, muted.pixel,
                     bright, night_on, night_lvl);
            }
        } else if (ev.type == MotionNotify) {
            /* Coalesce: skip straight to the most recent mouse position */
            while (XCheckTypedWindowEvent(dpy, win, MotionNotify, &ev)) {}

            int nv = ((ev.xmotion.x - SLIDER_X) * 100) / SLIDER_W;
            if (active_slider == 0) {
                if (nv < 1) nv = 1;
                if (nv > 100) nv = 100;
                if (nv != bright) {
                    bright = nv;
                    set_brightness_fast(bright);
                    draw(dpy, win, pm, gc, xd, font, &fg_c, &acc_c, &warm_c, &mut_c,
                         bg.pixel, track.pixel, accent.pixel, warm.pixel, muted.pixel,
                         bright, night_on, night_lvl);
                }
            } else if (active_slider == 1) {
                if (nv < 0) nv = 0;
                if (nv > 100) nv = 100;
                if (nv != night_lvl) {
                    night_lvl = nv;
                    night_on = 1;
                    draw(dpy, win, pm, gc, xd, font, &fg_c, &acc_c, &warm_c, &mut_c,
                         bg.pixel, track.pixel, accent.pixel, warm.pixel, muted.pixel,
                         bright, night_on, night_lvl);
                    long long t = now_ms();
                    if (t - last_night_ms >= 100) {
                        apply_night_mode_async(night_on, night_lvl);
                        last_night_ms = t;
                    }
                }
            }
        } else if (ev.type == ButtonRelease) {
            if (active_slider == 0) {
                notify_bar();
            } else if (active_slider == 1) {
                apply_night_mode_async(night_on, night_lvl);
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
