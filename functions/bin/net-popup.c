#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/Xft/Xft.h>

#define WIN_W       290
#define BAR_H       22
#define HDR_H       34
#define ROW_H       24
#define MAX_NETS    10

#define COL_BG      "#282a36"
#define COL_HOVER   "#44475a"
#define COL_ACCENT  "#bd93f9"
#define COL_FG      "#f8f8f2"
#define COL_MUTED   "#6272a4"
#define FONT_NAME   "Liberation Mono:size=10"

typedef struct {
    char ssid[64];
    int signal;
    int active;
    int secured;
} Net;

static Net nets[MAX_NETS];
static int net_count = 0;

static void scan_nets(int rescan) {
    net_count = 0;
    const char *cmd = rescan
        ? "nmcli -t -f IN-USE,SSID,SIGNAL,SECURITY dev wifi list --rescan yes"
        : "nmcli -t -f IN-USE,SSID,SIGNAL,SECURITY dev wifi list";
    FILE *p = popen(cmd, "r");
    if (!p) return;

    char line[256];
    while (fgets(line, sizeof(line), p) && net_count < MAX_NETS) {
        line[strcspn(line, "\n")] = '\0';
        char *c1 = strchr(line, ':');
        if (!c1) continue;
        *c1 = '\0';
        char *c2 = strchr(c1 + 1, ':');
        if (!c2) continue;
        *c2 = '\0';
        char *c3 = strchr(c2 + 1, ':');
        if (!c3) continue;
        *c3 = '\0';

        char *in_use = line;
        char *ssid = c1 + 1;
        int sig = atoi(c2 + 1);
        char *sec = c3 + 1;

        if (ssid[0] == '\0') continue;

        /* Deduplicate SSIDs */
        int dup = 0;
        for (int i = 0; i < net_count; i++) {
            if (!strcmp(nets[i].ssid, ssid)) {
                dup = 1;
                break;
            }
        }
        if (dup) continue;

        snprintf(nets[net_count].ssid, sizeof(nets[net_count].ssid), "%s", ssid);
        nets[net_count].signal = sig;
        nets[net_count].active = (in_use[0] == '*');
        nets[net_count].secured = (sec[0] != '\0' && strcmp(sec, "--") != 0);
        net_count++;
    }
    pclose(p);
}

static void connect_net(const Net *n) {
    char cmd[512];
    /* Try saved connection first */
    snprintf(cmd, sizeof(cmd), "nmcli dev wifi connect '%s' >/dev/null 2>&1", n->ssid);
    if (system(cmd) != 0 && n->secured) {
        /* Prompt for password via Dracula-styled dmenu (hidden text) */
        snprintf(cmd, sizeof(cmd),
                 "pass=$(dmenu -p 'Password (%s):' -nb '#282a36' -nf '#282a36' -sb '#44475a' -sf '#f8f8f2' < /dev/null); "
                 "[ -n \"$pass\" ] && nmcli dev wifi connect '%s' password \"$pass\" >/dev/null 2>&1",
                 n->ssid, n->ssid);
        if (system(cmd) == -1) {}
    }
    if (system("pkill -RTMIN+3 dwmblocks") == -1) {}
}

static void draw(Display *dpy, Window win, GC gc, XftDraw *xd, XftFont *font,
                 XftColor *fg, XftColor *accent, XftColor *muted,
                 unsigned long hover_px, int hover_idx) {
    XClearWindow(dpy, win);

    const char *title = "WI-FI NETWORKS";
    XftDrawStringUtf8(xd, accent, font, 12, 22, (FcChar8 *)title, strlen(title));

    const char *rescan = "[Rescan]";
    XftDrawStringUtf8(xd, muted, font, WIN_W - 76, 22, (FcChar8 *)rescan, strlen(rescan));

    if (net_count == 0) {
        const char *none = "No networks found";
        XftDrawStringUtf8(xd, muted, font, 12, HDR_H + 18, (FcChar8 *)none, strlen(none));
    }

    for (int i = 0; i < net_count; i++) {
        int y = HDR_H + i * ROW_H;
        if (i == hover_idx) {
            XSetForeground(dpy, gc, hover_px);
            XFillRectangle(dpy, win, gc, 4, y, WIN_W - 8, ROW_H);
        }
        char buf[96];
        snprintf(buf, sizeof(buf), "%c %-18.18s %3d%% %s",
                 nets[i].active ? '*' : ' ',
                 nets[i].ssid,
                 nets[i].signal,
                 nets[i].secured ? "L" : " ");
        XftColor *c = nets[i].active ? accent : fg;
        XftDrawStringUtf8(xd, c, font, 10, y + 16, (FcChar8 *)buf, strlen(buf));
    }

    XFlush(dpy);
}

int main(void) {
    Display *dpy = XOpenDisplay(NULL);
    if (!dpy) return 1;

    scan_nets(0);
    int win_h = HDR_H + (net_count > 0 ? net_count : 1) * ROW_H + 10;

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

    XColor bg, hover, accent;
    XParseColor(dpy, cmap, COL_BG, &bg);         XAllocColor(dpy, cmap, &bg);
    XParseColor(dpy, cmap, COL_HOVER, &hover);   XAllocColor(dpy, cmap, &hover);
    XParseColor(dpy, cmap, COL_ACCENT, &accent); XAllocColor(dpy, cmap, &accent);

    XSetWindowAttributes swa = {0};
    swa.override_redirect = True;
    swa.background_pixel = bg.pixel;
    swa.border_pixel = accent.pixel;
    swa.event_mask = ExposureMask | ButtonPressMask | PointerMotionMask | KeyPressMask;

    Window win = XCreateWindow(dpy, root, x, BAR_H, WIN_W, win_h, 1,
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

    int hover_idx = -1;
    draw(dpy, win, gc, xd, font, &fg_c, &acc_c, &mut_c, hover.pixel, hover_idx);

    int running = 1;
    while (running) {
        XEvent ev;
        XNextEvent(dpy, &ev);
        if (ev.type == Expose) {
            draw(dpy, win, gc, xd, font, &fg_c, &acc_c, &mut_c, hover.pixel, hover_idx);
        } else if (ev.type == MotionNotify) {
            int idx = (ev.xmotion.y >= HDR_H) ? (ev.xmotion.y - HDR_H) / ROW_H : -1;
            if (idx >= net_count) idx = -1;
            if (idx != hover_idx) {
                hover_idx = idx;
                draw(dpy, win, gc, xd, font, &fg_c, &acc_c, &mut_c, hover.pixel, hover_idx);
            }
        } else if (ev.type == ButtonPress) {
            if (ev.xbutton.button == 3) {
                running = 0;
            } else if (ev.xbutton.button == 1) {
                if (ev.xbutton.y < HDR_H && ev.xbutton.x > WIN_W - 85) {
                    scan_nets(1);
                    win_h = HDR_H + (net_count > 0 ? net_count : 1) * ROW_H + 10;
                    XResizeWindow(dpy, win, WIN_W, win_h);
                    draw(dpy, win, gc, xd, font, &fg_c, &acc_c, &mut_c, hover.pixel, -1);
                } else if (ev.xbutton.y >= HDR_H) {
                    int idx = (ev.xbutton.y - HDR_H) / ROW_H;
                    if (idx >= 0 && idx < net_count) {
                        XUnmapWindow(dpy, win);
                        XFlush(dpy);
                        connect_net(&nets[idx]);
                        running = 0;
                    }
                }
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
