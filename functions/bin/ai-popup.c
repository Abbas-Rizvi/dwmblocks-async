#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/Xft/Xft.h>

#define WIN_W       310
#define WIN_H       170
#define BAR_H       22
#define MAX_LINES   8

#define COL_BG      "#282a36"
#define COL_ACCENT  "#bd93f9"
#define COL_FG      "#f8f8f2"
#define COL_MUTED   "#6272a4"
#define FONT_NAME   "Liberation Mono:size=10"

static char lines[MAX_LINES][96];
static int line_count = 0;

static void fetch_ai(void) {
    line_count = 0;
    char cmd[256];
    const char *home = getenv("HOME");
    snprintf(cmd, sizeof(cmd), "%s/programs/dwmblocks-async/functions/bin/scripts/ai-quota-fetch", home ? home : "");
    FILE *p = popen(cmd, "r");
    if (!p) return;
    while (fgets(lines[line_count], sizeof(lines[line_count]), p) && line_count < MAX_LINES) {
        lines[line_count][strcspn(lines[line_count], "\n")] = '\0';
        line_count++;
    }
    pclose(p);
}

static void draw(Display *dpy, Window win, XftDraw *xd, XftFont *font,
                 XftColor *fg, XftColor *accent, XftColor *muted) {
    XClearWindow(dpy, win);

    const char *title = "GEMINI / AI QUOTA";
    XftDrawStringUtf8(xd, accent, font, 12, 22, (FcChar8 *)title, strlen(title));

    const char *ref = "[Refresh]";
    XftDrawStringUtf8(xd, muted, font, WIN_W - 84, 22, (FcChar8 *)ref, strlen(ref));

    int y = 46;
    for (int i = 0; i < line_count; i++) {
        char buf[64];
        snprintf(buf, sizeof(buf), "%.33s", lines[i]);
        XftDrawStringUtf8(xd, fg, font, 12, y, (FcChar8 *)buf, strlen(buf));
        y += 18;
    }

    XFlush(dpy);
}

int main(void) {
    for (int fd = 3; fd < 256; fd++) close(fd);
    Display *dpy = XOpenDisplay(NULL);
    if (!dpy) return 1;

    fetch_ai();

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
    XftColor fg_c, acc_c, mut_c;
    XftColorAllocName(dpy, vis, cmap, COL_FG, &fg_c);
    XftColorAllocName(dpy, vis, cmap, COL_ACCENT, &acc_c);
    XftColorAllocName(dpy, vis, cmap, COL_MUTED, &mut_c);

    draw(dpy, win, xd, font, &fg_c, &acc_c, &mut_c);

    int running = 1;
    while (running) {
        XEvent ev;
        XNextEvent(dpy, &ev);
        if (ev.type == Expose) {
            draw(dpy, win, xd, font, &fg_c, &acc_c, &mut_c);
        } else if (ev.type == ButtonPress) {
            if (ev.xbutton.button == 3) {
                running = 0;
            } else if (ev.xbutton.button == 1 && ev.xbutton.y < 32 && ev.xbutton.x > WIN_W - 90) {
                fetch_ai();
                draw(dpy, win, xd, font, &fg_c, &acc_c, &mut_c);
            }
        } else if (ev.type == KeyPress) {
            KeySym ks = XLookupKeysym(&ev.xkey, 0);
            if (ks == XK_Escape || ks == XK_q) running = 0;
        }
    }

    XftDrawDestroy(xd);
    XftFontClose(dpy, font);
    XDestroyWindow(dpy, win);
    XCloseDisplay(dpy);
    return 0;
}
