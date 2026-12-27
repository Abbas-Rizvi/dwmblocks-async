#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <unistd.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/Xft/Xft.h>

#define WIN_W       280
#define WIN_H       215
#define BAR_H       22
#define REFRESH_US  500000

#define COL_BG      "#282a36"
#define COL_BORDER  "#bd93f9"
#define COL_FG      "#f8f8f2"
#define COL_ACCENT  "#bd93f9"
#define COL_MUTED   "#6272a4"
#define FONT_NAME   "Liberation Mono:size=10"

typedef struct {
    char name[32];
    long rss_kb;
} Proc;

static unsigned long long prev_total = 0, prev_idle = 0;

static float get_cpu_pct(void) {
    FILE *f = fopen("/proc/stat", "r");
    if (!f) return 0.0f;
    unsigned long long u, n, s, i, io, irq, sirq, st;
    if (fscanf(f, "cpu %llu %llu %llu %llu %llu %llu %llu %llu",
               &u, &n, &s, &i, &io, &irq, &sirq, &st) != 8) {
        fclose(f);
        return 0.0f;
    }
    fclose(f);
    unsigned long long idle = i + io;
    unsigned long long total = u + n + s + idle + irq + sirq + st;
    unsigned long long d_total = total - prev_total;
    unsigned long long d_idle = idle - prev_idle;
    prev_total = total;
    prev_idle = idle;
    if (d_total == 0) return 0.0f;
    return (float)(d_total - d_idle) * 100.0f / (float)d_total;
}

static float get_temp_c(void) {
    FILE *f = fopen("/sys/class/thermal/thermal_zone0/temp", "r");
    if (!f) return -1.0f;
    int t = 0;
    if (fscanf(f, "%d", &t) != 1) t = -1000;
    fclose(f);
    return t / 1000.0f;
}

static void get_mem(double *used_g, double *tot_g, double *swap_u, double *swap_t) {
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f) return;
    long mt = 0, ma = 0, st = 0, sf = 0;
    char key[64];
    long val;
    while (fscanf(f, "%63s %ld %*s", key, &val) == 2) {
        if (!strcmp(key, "MemTotal:")) mt = val;
        else if (!strcmp(key, "MemAvailable:")) ma = val;
        else if (!strcmp(key, "SwapTotal:")) st = val;
        else if (!strcmp(key, "SwapFree:")) sf = val;
    }
    fclose(f);
    *tot_g = mt / 1048576.0;
    *used_g = (mt - ma) / 1048576.0;
    *swap_t = st / 1048576.0;
    *swap_u = (st - sf) / 1048576.0;
}

static int cmp_proc(const void *a, const void *b) {
    long diff = ((const Proc *)b)->rss_kb - ((const Proc *)a)->rss_kb;
    return (diff > 0) - (diff < 0);
}

static int get_top_procs(Proc *out, int max_n) {
    DIR *d = opendir("/proc");
    if (!d) return 0;
    Proc list[512];
    int n = 0;
    long page_kb = sysconf(_SC_PAGESIZE) / 1024;
    struct dirent *de;

    while ((de = readdir(d)) && n < 512) {
        if (!isdigit((unsigned char)de->d_name[0])) continue;
        char path[64];
        snprintf(path, sizeof(path), "/proc/%s/statm", de->d_name);
        FILE *fm = fopen(path, "r");
        if (!fm) continue;
        long sz, rss;
        if (fscanf(fm, "%ld %ld", &sz, &rss) != 2 || rss <= 0) {
            fclose(fm);
            continue;
        }
        fclose(fm);

        snprintf(path, sizeof(path), "/proc/%s/comm", de->d_name);
        FILE *fc = fopen(path, "r");
        if (!fc) continue;
        if (fgets(list[n].name, sizeof(list[n].name), fc)) {
            list[n].name[strcspn(list[n].name, "\n")] = '\0';
            list[n].rss_kb = rss * page_kb;
            n++;
        }
        fclose(fc);
    }
    closedir(d);

    qsort(list, n, sizeof(Proc), cmp_proc);
    int ret = n < max_n ? n : max_n;
    memcpy(out, list, ret * sizeof(Proc));
    return ret;
}

static void draw(Display *dpy, Window win, XftDraw *xd, XftFont *font,
                 XftColor *fg, XftColor *accent, XftColor *muted) {
    XClearWindow(dpy, win);

    float cpu = get_cpu_pct();
    float temp = get_temp_c();
    double mem_u = 0, mem_t = 0, swp_u = 0, swp_t = 0;
    get_mem(&mem_u, &mem_t, &swp_u, &swp_t);

    double load[3] = {0};
    getloadavg(load, 3);

    char buf[128];
    int y = 22;

    snprintf(buf, sizeof(buf), "SYSTEM MONITOR");
    XftDrawStringUtf8(xd, accent, font, 12, y, (FcChar8 *)buf, strlen(buf));
    y += 22;

    if (temp >= 0)
        snprintf(buf, sizeof(buf), "CPU:  %5.1f%%   Temp: %.0f°C", cpu, temp);
    else
        snprintf(buf, sizeof(buf), "CPU:  %5.1f%%", cpu);
    XftDrawStringUtf8(xd, fg, font, 12, y, (FcChar8 *)buf, strlen(buf));
    y += 18;

    snprintf(buf, sizeof(buf), "Load: %.2f  %.2f  %.2f", load[0], load[1], load[2]);
    XftDrawStringUtf8(xd, muted, font, 12, y, (FcChar8 *)buf, strlen(buf));
    y += 22;

    snprintf(buf, sizeof(buf), "RAM:  %.1f / %.1f GiB", mem_u, mem_t);
    XftDrawStringUtf8(xd, fg, font, 12, y, (FcChar8 *)buf, strlen(buf));
    y += 18;

    snprintf(buf, sizeof(buf), "Swap: %.1f / %.1f GiB", swp_u, swp_t);
    XftDrawStringUtf8(xd, muted, font, 12, y, (FcChar8 *)buf, strlen(buf));
    y += 24;

    snprintf(buf, sizeof(buf), "TOP MEMORY");
    XftDrawStringUtf8(xd, accent, font, 12, y, (FcChar8 *)buf, strlen(buf));
    y += 18;

    Proc top[5];
    int n = get_top_procs(top, 5);
    for (int i = 0; i < n; i++) {
        snprintf(buf, sizeof(buf), "%-16.16s %6.0f MB", top[i].name, top[i].rss_kb / 1024.0);
        XftDrawStringUtf8(xd, fg, font, 12, y, (FcChar8 *)buf, strlen(buf));
        y += 16;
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
    XParseColor(dpy, cmap, COL_BG, &bg);
    XAllocColor(dpy, cmap, &bg);
    XParseColor(dpy, cmap, COL_BORDER, &border);
    XAllocColor(dpy, cmap, &border);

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

    get_cpu_pct();
    usleep(50000);
    draw(dpy, win, xd, font, &fg, &accent, &muted);

    int xfd = ConnectionNumber(dpy);
    int running = 1;

    while (running) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(xfd, &fds);
        struct timeval tv = { .tv_sec = 0, .tv_usec = REFRESH_US };

        int ret = select(xfd + 1, &fds, NULL, NULL, &tv);
        if (ret == 0) {
            draw(dpy, win, xd, font, &fg, &accent, &muted);
        } else if (ret > 0) {
            while (XPending(dpy)) {
                XEvent ev;
                XNextEvent(dpy, &ev);
                if (ev.type == Expose) {
                    draw(dpy, win, xd, font, &fg, &accent, &muted);
                } else if (ev.type == ButtonPress) {
                    running = 0;
                } else if (ev.type == KeyPress) {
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
