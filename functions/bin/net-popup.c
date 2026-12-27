#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/Xft/Xft.h>

#define WIN_W       310
#define BAR_H       22
#define HDR_H       34
#define ROW_H       24
#define FTR_H       24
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
static char vpn_name[64] = "";
static int vpn_active = 0;
static int vpn_busy = 0;
static char status_msg[64] = "";

static void check_vpn(void) {
    vpn_name[0] = '\0';
    vpn_active = 0;

    FILE *p = popen("nmcli -t -f NAME,TYPE con show", "r");
    if (p) {
        char line[256];
        while (fgets(line, sizeof(line), p)) {
            line[strcspn(line, "\n")] = '\0';
            char *c1 = strchr(line, ':');
            if (!c1) continue;
            *c1 = '\0';
            char *name = line;
            char *type = c1 + 1;

            if (strcasestr(name, "airvpn")) {
                snprintf(vpn_name, sizeof(vpn_name), "%s", name);
                break;
            }
            if (vpn_name[0] == '\0' && (!strcmp(type, "vpn") || !strcmp(type, "wireguard"))) {
                snprintf(vpn_name, sizeof(vpn_name), "%s", name);
            }
        }
        pclose(p);
    }

    if (vpn_name[0] == '\0') return;

    p = popen("nmcli -t -f NAME con show --active", "r");
    if (p) {
        char line[128];
        while (fgets(line, sizeof(line), p)) {
            line[strcspn(line, "\n")] = '\0';
            if (!strcmp(line, vpn_name)) {
                vpn_active = 1;
                break;
            }
        }
        pclose(p);
    }
}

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
        char *c1 = strchr(line, ':'); if (!c1) continue; *c1 = '\0';
        char *c2 = strchr(c1 + 1, ':'); if (!c2) continue; *c2 = '\0';
        char *c3 = strchr(c2 + 1, ':'); if (!c3) continue; *c3 = '\0';

        char *in_use = line;
        char *ssid = c1 + 1;
        int sig = atoi(c2 + 1);
        char *sec = c3 + 1;
        if (ssid[0] == '\0') continue;

        int dup = 0;
        for (int i = 0; i < net_count; i++) {
            if (!strcmp(nets[i].ssid, ssid)) { dup = 1; break; }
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
    snprintf(cmd, sizeof(cmd), "nmcli dev wifi connect \"%s\" >/dev/null 2>&1", n->ssid);
    if (system(cmd) != 0 && n->secured) {
        snprintf(cmd, sizeof(cmd),
                 "pass=$(dmenu -p 'Password (%s):' -nb '#282a36' -nf '#282a36' -sb '#44475a' -sf '#f8f8f2' < /dev/null); "
                 "[ -n \"$pass\" ] && nmcli dev wifi connect \"%s\" password \"$pass\" >/dev/null 2>&1",
                 n->ssid, n->ssid);
        if (system(cmd) == -1) {}
    }
    if (system("pkill -RTMIN+3 dwmblocks") == -1) {}
}

static void draw(Display *dpy, Window win, GC gc, XftDraw *xd, XftFont *font,
                 XftColor *fg, XftColor *accent, XftColor *muted,
                 unsigned long hover_px, int hover_idx, int win_h) {
    XClearWindow(dpy, win);

    const char *title = "WI-FI";
    XftDrawStringUtf8(xd, accent, font, 12, 22, (FcChar8 *)title, strlen(title));

    const char *vtxt;
    if (vpn_busy)           vtxt = "[AirVPN: ...]";
    else if (!vpn_name[0])  vtxt = "[No VPN]";
    else if (vpn_active)    vtxt = "[AirVPN: ON]";
    else                    vtxt = "[AirVPN: OFF]";
    XftDrawStringUtf8(xd, (vpn_active || vpn_busy) ? accent : muted, font, 84, 22, (FcChar8 *)vtxt, strlen(vtxt));

    const char *rescan = "[Rescan]";
    XftDrawStringUtf8(xd, muted, font, WIN_W - 76, 22, (FcChar8 *)rescan, strlen(rescan));

    if (net_count == 0) {
        const char *none = "No Wi-Fi networks";
        XftDrawStringUtf8(xd, muted, font, 12, HDR_H + 18, (FcChar8 *)none, strlen(none));
    }

    for (int i = 0; i < net_count; i++) {
        int y = HDR_H + i * ROW_H;
        if (i == hover_idx) {
            XSetForeground(dpy, gc, hover_px);
            XFillRectangle(dpy, win, gc, 4, y, WIN_W - 8, ROW_H);
        }
        char buf[96];
        snprintf(buf, sizeof(buf), "%c %-20.20s %3d%% %s",
                 nets[i].active ? '*' : ' ',
                 nets[i].ssid,
                 nets[i].signal,
                 nets[i].secured ? "L" : " ");
        XftDrawStringUtf8(xd, nets[i].active ? accent : fg, font, 10, y + 16, (FcChar8 *)buf, strlen(buf));
    }

    if (status_msg[0] != '\0') {
        char sbuf[40];
        snprintf(sbuf, sizeof(sbuf), "%.34s", status_msg);
        XftDrawStringUtf8(xd, accent, font, 12, win_h - 8, (FcChar8 *)sbuf, strlen(sbuf));
    }

    XFlush(dpy);
}

int main(void) {
    for (int fd = 3; fd < 256; fd++) close(fd);

    Display *dpy = XOpenDisplay(NULL);
    if (!dpy) return 1;

    check_vpn();
    scan_nets(0);
    int win_h = HDR_H + (net_count > 0 ? net_count : 1) * ROW_H + FTR_H + 6;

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
    draw(dpy, win, gc, xd, font, &fg_c, &acc_c, &mut_c, hover.pixel, hover_idx, win_h);

    int running = 1;
    while (running) {
        XEvent ev;
        XNextEvent(dpy, &ev);
        if (ev.type == Expose) {
            draw(dpy, win, gc, xd, font, &fg_c, &acc_c, &mut_c, hover.pixel, hover_idx, win_h);
        } else if (ev.type == MotionNotify) {
            int idx = (ev.xmotion.y >= HDR_H) ? (ev.xmotion.y - HDR_H) / ROW_H : -1;
            if (idx >= net_count) idx = -1;
            if (idx != hover_idx) {
                hover_idx = idx;
                draw(dpy, win, gc, xd, font, &fg_c, &acc_c, &mut_c, hover.pixel, hover_idx, win_h);
            }
        } else if (ev.type == ButtonPress) {
            if (ev.xbutton.button == 3) {
                running = 0;
            } else if (ev.xbutton.button == 1) {
                if (ev.xbutton.y < HDR_H && ev.xbutton.x >= 80 && ev.xbutton.x <= 220) {
                    if (vpn_name[0] != '\0') {
                        vpn_busy = 1;
                        snprintf(status_msg, sizeof(status_msg), "%s %s...",
                                 vpn_active ? "Disconnecting" : "Connecting", vpn_name);
                        draw(dpy, win, gc, xd, font, &fg_c, &acc_c, &mut_c, hover.pixel, hover_idx, win_h);

                        char cmd[256], out[128] = "";
                        snprintf(cmd, sizeof(cmd), "nmcli con %s \"%s\" 2>&1",
                                 vpn_active ? "down" : "up", vpn_name);
                        FILE *p = popen(cmd, "r");
                        if (p) {
                            if (fgets(out, sizeof(out), p)) out[strcspn(out, "\n")] = '\0';
                            pclose(p);
                        }
                        vpn_busy = 0;
                        check_vpn();
                        if (out[0]) snprintf(status_msg, sizeof(status_msg), "%s", out);
                        else        snprintf(status_msg, sizeof(status_msg), "AirVPN %s", vpn_active ? "connected" : "disconnected");
                        if (system("pkill -RTMIN+3 dwmblocks") == -1) {}
                    } else {
                        snprintf(status_msg, sizeof(status_msg), "No AirVPN profile in nmcli");
                    }
                    draw(dpy, win, gc, xd, font, &fg_c, &acc_c, &mut_c, hover.pixel, hover_idx, win_h);
                } else if (ev.xbutton.y < HDR_H && ev.xbutton.x > WIN_W - 85) {
                    snprintf(status_msg, sizeof(status_msg), "Scanning Wi-Fi...");
                    draw(dpy, win, gc, xd, font, &fg_c, &acc_c, &mut_c, hover.pixel, -1, win_h);
                    check_vpn();
                    scan_nets(1);
                    status_msg[0] = '\0';
                    win_h = HDR_H + (net_count > 0 ? net_count : 1) * ROW_H + FTR_H + 6;
                    XResizeWindow(dpy, win, WIN_W, win_h);
                    draw(dpy, win, gc, xd, font, &fg_c, &acc_c, &mut_c, hover.pixel, -1, win_h);
                } else if (ev.xbutton.y >= HDR_H && ev.xbutton.y < HDR_H + net_count * ROW_H) {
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
