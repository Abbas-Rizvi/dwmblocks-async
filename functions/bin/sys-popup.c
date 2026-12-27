#include <X11/Xlib.h>
#include <X11/Xft/Xft.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define W 290
#define H 265
#define HIST 60

#define COL_BG     0x1e1f29
#define COL_BORDER 0xbd93f9
#define COL_GRID   0x383a59
#define COL_GRAPH  0xbd93f9
#define COL_ACCENT "#bd93f9"
#define COL_FG     "#f8f8f2"
#define COL_MUTED  "#6272a4"
#define COL_CYAN   "#8be9fd"

static double read_temp_c(void) {
    FILE *fp = fopen("/sys/class/thermal/thermal_zone0/temp", "r");
    if (!fp) return 0.0;
    long t = 0; fscanf(fp, "%ld", &t); fclose(fp);
    return t / 1000.0;
}

static double read_watts(void) {
    FILE *fp = fopen("/sys/class/power_supply/BAT0/power_now", "r");
    if (!fp) return -1.0;
    long uw = 0; fscanf(fp, "%ld", &uw); fclose(fp);
    return uw / 1000000.0;
}

static void read_cpu(unsigned long long *tot, unsigned long long *idle) {
    FILE *fp = fopen("/proc/stat", "r");
    if (!fp) return;
    unsigned long long u, n, s, i, io, irq, sirq;
    fscanf(fp, "cpu %llu %llu %llu %llu %llu %llu %llu", &u, &n, &s, &i, &io, &irq, &sirq);
    fclose(fp);
    *idle = i + io;
    *tot = u + n + s + i + io + irq + sirq;
}

int main(void) {
    Display *dpy = XOpenDisplay(NULL);
    if (!dpy) return 1;
    int scr = DefaultScreen(dpy);
    int sw = DisplayWidth(dpy, scr);

    // Position under clicked cursor, clamped to screen
    Window root_ret, child_ret;
    int rx = 0, ry = 0, wx = 0, wy = 0;
    unsigned int mask = 0;
    XQueryPointer(dpy, RootWindow(dpy, scr), &root_ret, &child_ret, &rx, &ry, &wx, &wy, &mask);
    int px = rx - W / 2;
    if (px < 4) px = 4;
    if (px + W > sw - 4) px = sw - W - 4;

    Window win = XCreateSimpleWindow(dpy, RootWindow(dpy, scr), px, 26, W, H, 1, COL_BORDER, COL_BG);
    XSetWindowAttributes swa = { .override_redirect = True };
    XChangeWindowAttributes(dpy, win, CWOverrideRedirect, &swa);
    XSelectInput(dpy, win, ExposureMask | ButtonPressMask | KeyPressMask);
    XMapRaised(dpy, win);

    Pixmap buf = XCreatePixmap(dpy, win, W, H, DefaultDepth(dpy, scr));
    GC gc = XCreateGC(dpy, buf, 0, NULL);
    XftDraw *draw = XftDrawCreate(dpy, buf, DefaultVisual(dpy, scr), DefaultColormap(dpy, scr));
    XftFont *font = XftFontOpenName(dpy, scr, "Terminus:pixelsize=14:antialias=false");

    XftColor c_fg, c_acc, c_mut, c_cyn;
    XftColorAllocName(dpy, DefaultVisual(dpy, scr), DefaultColormap(dpy, scr), COL_FG, &c_fg);
    XftColorAllocName(dpy, DefaultVisual(dpy, scr), DefaultColormap(dpy, scr), COL_ACCENT, &c_acc);
    XftColorAllocName(dpy, DefaultVisual(dpy, scr), DefaultColormap(dpy, scr), COL_MUTED, &c_mut);
    XftColorAllocName(dpy, DefaultVisual(dpy, scr), DefaultColormap(dpy, scr), COL_CYAN, &c_cyn);

    double cpu_hist[HIST] = {0};
    unsigned long long pt = 0, pi = 0;
    read_cpu(&pt, &pi);

    while (1) {
        while (XPending(dpy)) {
            XEvent ev;
            XNextEvent(dpy, &ev);
            if (ev.type == KeyPress || ev.type == ButtonPress) goto done;
        }

        unsigned long long ct = 0, ci = 0;
        read_cpu(&ct, &ci);
        double cpu = (ct > pt) ? 100.0 * (1.0 - (double)(ci - pi) / (double)(ct - pt)) : 0.0;
        pt = ct; pi = ci;

        memmove(cpu_hist, cpu_hist + 1, (HIST - 1) * sizeof(double));
        cpu_hist[HIST - 1] = cpu;

        double temp = read_temp_c();
        double watts = read_watts();

        XSetForeground(dpy, gc, COL_BG);
        XFillRectangle(dpy, buf, gc, 0, 0, W, H);

        XftDrawStringUtf8(draw, &c_acc, font, 12, 20, (FcChar8 *)"SYSTEM MONITOR", 14);

        // CPU Graph
        int gx = 12, gy = 30, gw = W - 24, gh = 52;
        XSetForeground(dpy, gc, COL_GRID);
        XDrawRectangle(dpy, buf, gc, gx, gy, gw, gh);
        XDrawLine(dpy, buf, gc, gx, gy + gh / 2, gx + gw, gy + gh / 2);

        XPoint pts[HIST];
        for (int i = 0; i < HIST; i++) {
            pts[i].x = gx + 2 + (i * (gw - 4)) / (HIST - 1);
            pts[i].y = gy + gh - 2 - (int)((cpu_hist[i] / 100.0) * (gh - 4));
        }
        XSetForeground(dpy, gc, COL_GRAPH);
        XDrawLines(dpy, buf, gc, pts, HIST, CoordModeOrigin);

        char l1[64], l2[64];
        if (watts >= 0.0)
            snprintf(l1, sizeof(l1), "CPU: %4.1f%%  TEMP: %.0fC  PWR: %.1fW", cpu, temp, watts);
        else
            snprintf(l1, sizeof(l1), "CPU: %4.1f%%  TEMP: %.0fC  PWR: AC", cpu, temp);
        XftDrawStringUtf8(draw, &c_cyn, font, 12, 102, (FcChar8 *)l1, strlen(l1));

        FILE *mfp = fopen("/proc/meminfo", "r");
        long mt = 0, ma = 0;
        if (mfp) {
            char k[64]; long v;
            while (fscanf(mfp, "%63s %ld %*s", k, &v) == 2) {
                if (!strcmp(k, "MemTotal:")) mt = v;
                else if (!strcmp(k, "MemAvailable:")) ma = v;
            }
            fclose(mfp);
        }
        snprintf(l2, sizeof(l2), "RAM: %.1f / %.1f GiB", (mt - ma) / 1048576.0, mt / 1048576.0);
        XftDrawStringUtf8(draw, &c_fg, font, 12, 120, (FcChar8 *)l2, strlen(l2));

        XftDrawStringUtf8(draw, &c_acc, font, 12, 146, (FcChar8 *)"TOP MEMORY", 10);
        FILE *pfp = popen("ps -eo comm,rss --sort=-rss | awk 'NR>1 && NR<=6 {printf \"%-16s %5.0f MB\\n\", $1, $2/1024}'", "r");
        if (pfp) {
            char row[64];
            int y = 164;
            while (fgets(row, sizeof(row), pfp)) {
                row[strcspn(row, "\r\n")] = 0;
                XftDrawStringUtf8(draw, &c_fg, font, 12, y, (FcChar8 *)row, strlen(row));
                y += 18;
            }
            pclose(pfp);
        }

        XCopyArea(dpy, buf, win, gc, 0, 0, W, H, 0, 0);
        XFlush(dpy);
        usleep(500000);
    }

done:
    XftDrawDestroy(draw);
    XFreePixmap(dpy, buf);
    XCloseDisplay(dpy);
    return 0;
}
