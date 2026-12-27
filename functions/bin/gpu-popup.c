#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <unistd.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/Xft/Xft.h>

#define WIN_W       280
#define WIN_H       196
#define BAR_H       22

#define COL_BG      "#282a36"
#define COL_TRACK   "#44475a"
#define COL_ACCENT  "#bd93f9"
#define COL_FG      "#f8f8f2"
#define COL_MUTED   "#6272a4"
#define FONT_NAME   "Liberation Mono:size=10"

typedef int nvmlReturn_t;
typedef void *nvmlDevice_t;
typedef struct { unsigned int gpu; unsigned int memory; } nvmlUtilization_t;
typedef struct { unsigned long long total; unsigned long long free; unsigned long long used; } nvmlMemory_t;

typedef nvmlReturn_t (*fn_init)(void);
typedef nvmlReturn_t (*fn_shutdown)(void);
typedef nvmlReturn_t (*fn_get_handle)(unsigned int, nvmlDevice_t *);
typedef nvmlReturn_t (*fn_get_name)(nvmlDevice_t, char *, unsigned int);
typedef nvmlReturn_t (*fn_get_util)(nvmlDevice_t, nvmlUtilization_t *);
typedef nvmlReturn_t (*fn_get_mem)(nvmlDevice_t, nvmlMemory_t *);
typedef nvmlReturn_t (*fn_get_temp)(nvmlDevice_t, int, unsigned int *);
typedef nvmlReturn_t (*fn_get_power)(nvmlDevice_t, unsigned int *);
typedef nvmlReturn_t (*fn_get_fan)(nvmlDevice_t, unsigned int *);
typedef nvmlReturn_t (*fn_get_clock)(nvmlDevice_t, int, unsigned int *);

static void *nvml_lib = NULL;
static nvmlDevice_t dev = NULL;
static fn_init p_init;
static fn_shutdown p_shutdown;
static fn_get_handle p_get_handle;
static fn_get_name p_get_name;
static fn_get_util p_get_util;
static fn_get_mem p_get_mem;
static fn_get_temp p_get_temp;
static fn_get_power p_get_power, p_get_plim;
static fn_get_fan p_get_fan;
static fn_get_clock p_get_clock;

static int nvml_open(void) {
    nvml_lib = dlopen("libnvidia-ml.so.1", RTLD_LAZY);
    if (!nvml_lib) return 0;

    p_init       = (fn_init)dlsym(nvml_lib, "nvmlInit_v2");
    p_shutdown   = (fn_shutdown)dlsym(nvml_lib, "nvmlShutdown");
    p_get_handle = (fn_get_handle)dlsym(nvml_lib, "nvmlDeviceGetHandleByIndex_v2");
    p_get_name   = (fn_get_name)dlsym(nvml_lib, "nvmlDeviceGetName");
    p_get_util   = (fn_get_util)dlsym(nvml_lib, "nvmlDeviceGetUtilizationRates");
    p_get_mem    = (fn_get_mem)dlsym(nvml_lib, "nvmlDeviceGetMemoryInfo");
    p_get_temp   = (fn_get_temp)dlsym(nvml_lib, "nvmlDeviceGetTemperature");
    p_get_power  = (fn_get_power)dlsym(nvml_lib, "nvmlDeviceGetPowerUsage");
    p_get_plim   = (fn_get_power)dlsym(nvml_lib, "nvmlDeviceGetEnforcedPowerLimit");
    p_get_fan    = (fn_get_fan)dlsym(nvml_lib, "nvmlDeviceGetFanSpeed");
    p_get_clock  = (fn_get_clock)dlsym(nvml_lib, "nvmlDeviceGetClockInfo");

    if (!p_init || !p_get_handle || p_init() != 0) return 0;
    if (p_get_handle(0, &dev) != 0) return 0;
    return 1;
}

static void draw(Display *dpy, Window win, Pixmap pm, GC gc, XftDraw *xd, XftFont *font,
                 XftColor *fg, XftColor *accent, XftColor *muted,
                 unsigned long bg_px, unsigned long track_px, unsigned long accent_px) {
    XSetForeground(dpy, gc, bg_px);
    XFillRectangle(dpy, pm, gc, 0, 0, WIN_W, WIN_H);

    char name[64] = "NVIDIA GPU";
    nvmlUtilization_t util = {0, 0};
    nvmlMemory_t mem = {0, 0, 0};
    unsigned int temp = 0, pwr = 0, plim = 0, fan = 0, clk = 0;

    if (p_get_name)  p_get_name(dev, name, sizeof(name));
    if (p_get_util)  p_get_util(dev, &util);
    if (p_get_mem)   p_get_mem(dev, &mem);
    if (p_get_temp)  p_get_temp(dev, 0, &temp);
    if (p_get_power) p_get_power(dev, &pwr);
    if (p_get_plim)  p_get_plim(dev, &plim);
    if (p_get_fan)   p_get_fan(dev, &fan);
    if (p_get_clock) p_get_clock(dev, 0, &clk);

    char buf[128];
    int y = 22;

    const char *short_name = strncmp(name, "NVIDIA ", 7) == 0 ? name + 7 : name;
    snprintf(buf, sizeof(buf), "%.28s", short_name);
    XftDrawStringUtf8(xd, accent, font, 12, y, (FcChar8 *)buf, strlen(buf));
    y += 24;

    snprintf(buf, sizeof(buf), "Load:  %3u%%    Temp: %u°C", util.gpu, temp);
    XftDrawStringUtf8(xd, fg, font, 12, y, (FcChar8 *)buf, strlen(buf));
    y += 20;

    snprintf(buf, sizeof(buf), "Clock: %4u MHz Fan: %u%%", clk, fan);
    XftDrawStringUtf8(xd, muted, font, 12, y, (FcChar8 *)buf, strlen(buf));
    y += 20;

    if (plim > 0) snprintf(buf, sizeof(buf), "Power: %.0f / %.0f W", pwr / 1000.0, plim / 1000.0);
    else          snprintf(buf, sizeof(buf), "Power: %.0f W", pwr / 1000.0);
    XftDrawStringUtf8(xd, fg, font, 12, y, (FcChar8 *)buf, strlen(buf));
    y += 26;

    snprintf(buf, sizeof(buf), "VRAM:  %.1f / %.1f GiB", mem.used / 1073741824.0, mem.total / 1073741824.0);
    XftDrawStringUtf8(xd, accent, font, 12, y, (FcChar8 *)buf, strlen(buf));
    y += 10;

    int bar_w = WIN_W - 24;
    XSetForeground(dpy, gc, track_px);
    XFillRectangle(dpy, pm, gc, 12, y, bar_w, 12);
    if (mem.total > 0) {
        int fill_w = (int)((double)mem.used / (double)mem.total * bar_w);
        if (fill_w > 0) {
            XSetForeground(dpy, gc, accent_px);
            XFillRectangle(dpy, pm, gc, 12, y, fill_w, 12);
        }
    }
    y += 30;

    snprintf(buf, sizeof(buf), "Mem Ctrl: %u%%", util.memory);
    XftDrawStringUtf8(xd, muted, font, 12, y, (FcChar8 *)buf, strlen(buf));

    XCopyArea(dpy, pm, win, gc, 0, 0, WIN_W, WIN_H, 0, 0);
    XFlush(dpy);
}

int main(void) {
    for (int fd = 3; fd < 256; fd++) close(fd);
    if (!nvml_open()) return 1;

    Display *dpy = XOpenDisplay(NULL);
    if (!dpy) { if (p_shutdown) p_shutdown(); return 1; }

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
    swa.event_mask = ExposureMask | ButtonPressMask | KeyPressMask;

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
    XftColor fg_c, acc_c, mut_c;
    XftColorAllocName(dpy, vis, cmap, COL_FG, &fg_c);
    XftColorAllocName(dpy, vis, cmap, COL_ACCENT, &acc_c);
    XftColorAllocName(dpy, vis, cmap, COL_MUTED, &mut_c);

    draw(dpy, win, pm, gc, xd, font, &fg_c, &acc_c, &mut_c, bg.pixel, track.pixel, accent.pixel);

    int xfd = ConnectionNumber(dpy);
    int running = 1;
    while (running) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(xfd, &fds);
        struct timeval tv = { .tv_sec = 1, .tv_usec = 0 };
        int ret = select(xfd + 1, &fds, NULL, NULL, &tv);
        if (ret == 0) {
            draw(dpy, win, pm, gc, xd, font, &fg_c, &acc_c, &mut_c, bg.pixel, track.pixel, accent.pixel);
        } else if (ret > 0) {
            while (XPending(dpy)) {
                XEvent ev;
                XNextEvent(dpy, &ev);
                if (ev.type == Expose) {
                    draw(dpy, win, pm, gc, xd, font, &fg_c, &acc_c, &mut_c, bg.pixel, track.pixel, accent.pixel);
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
    XFreeGC(dpy, gc);
    XFreePixmap(dpy, pm);
    XDestroyWindow(dpy, win);
    XCloseDisplay(dpy);
    if (p_shutdown) p_shutdown();
    if (nvml_lib) dlclose(nvml_lib);
    return 0;
}
