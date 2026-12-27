#define _GNU_SOURCE
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xft/Xft.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define W 370
#define H 185
#define ART_SZ 84
#define BAR_CHARS 28
#define MAX_COLS 34
#define TITLE_LINES 3

// Dracula Palette
#define COL_BG     0x1e1f29
#define COL_BORDER 0xbd93f9
#define COL_GRID   0x383a59
#define COL_DITH1  0x44475a
#define COL_DITH2  0xbd93f9
#define COL_DITH3  0xf8f8f2
#define COL_ACCENT "#bd93f9"
#define COL_FG     "#f8f8f2"
#define COL_MUTED  "#6272a4"
#define COL_CYAN   "#8be9fd"

static const int bayer4[4][4] = {
    {  0,  8,  2, 10 },
    { 12,  4, 14,  6 },
    {  3, 11,  1,  9 },
    { 15,  7, 13,  5 }
};

static long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

static void format_time(double sec, char *out, size_t sz) {
    if (sec < 0) sec = 0;
    int s = (int)sec;
    snprintf(out, sz, "%02d:%02d", s / 60, s % 60);
}

static int utf8_strlen(const char *s) {
    int n = 0;
    while (*s) {
        if ((*s & 0xC0) != 0x80) n++;
        s++;
    }
    return n;
}

static const char *utf8_advance(const char *s, int chars) {
    while (*s && chars > 0) {
        s++;
        while (*s && (*s & 0xC0) == 0x80) s++;
        chars--;
    }
    return s;
}

static int is_open_bracket(char c) {
    return (c == '(' || c == '[' || c == '{');
}

// Breaks lines before any (, [, or { and wraps at MAX_COLS.
// Returns total lines generated; draws up to TITLE_LINES, scrolling if needed.
static int draw_title_with_brackets(XftDraw *draw, XftColor *col, XftFont *font,
                                    int x, int y, int line_h, const char *title, int scroll_pos) {
    char lines[16][128];
    int nlines = 0;
    const char *p = title;

    while (*p && nlines < 16) {
        while (*p == ' ') p++;
        if (!*p) break;

        const char *cur = p;
        const char *last_space = NULL;
        int chars = 0;

        while (*cur && chars < MAX_COLS) {
            if (cur > p && is_open_bracket(*cur)) {
                break; // force line break before opening bracket
            }
            if (*cur == ' ') last_space = cur;
            cur = utf8_advance(cur, 1);
            chars++;
        }

        const char *end = cur;
        if (*cur && !is_open_bracket(*cur) && last_space && last_space > p) {
            end = last_space;
        }

        // Trim trailing spaces
        const char *trim = end;
        while (trim > p && *(trim - 1) == ' ') trim--;

        size_t len = (size_t)(trim - p);
        if (len >= sizeof(lines[0])) len = sizeof(lines[0]) - 1;
        memcpy(lines[nlines], p, len);
        lines[nlines][len] = '\0';
        nlines++;

        p = end;
    }

    if (nlines == 0) return 0;

    // If it fits in 3 lines, draw statically
    if (nlines <= TITLE_LINES) {
        for (int i = 0; i < nlines; i++) {
            XftDrawStringUtf8(draw, col, font, x, y + i * line_h,
                              (const FcChar8 *)lines[i], strlen(lines[i]));
        }
        return 0; // no scrolling needed
    }

    // More than 3 lines: smoothly scroll line-by-line
    int start = (scroll_pos / 6) % nlines;
    for (int i = 0; i < TITLE_LINES; i++) {
        int idx = (start + i) % nlines;
        XftDrawStringUtf8(draw, col, font, x, y + i * line_h,
                          (const FcChar8 *)lines[idx], strlen(lines[idx]));
    }
    return 1; // scrolling active
}

static void draw_scrolling_line(XftDraw *draw, XftColor *col, XftFont *font,
                                int x, int y, const char *text, int scroll_pos) {
    int total_chars = utf8_strlen(text);
    if (total_chars <= MAX_COLS) {
        XftDrawStringUtf8(draw, col, font, x, y, (const FcChar8 *)text, strlen(text));
        return;
    }
    char padded[512];
    snprintf(padded, sizeof(padded), "%s   //   %s", text, text);
    int wrap_len = total_chars + 8;
    const char *p = utf8_advance(padded, scroll_pos % wrap_len);
    const char *end = utf8_advance(p, MAX_COLS);
    XftDrawStringUtf8(draw, col, font, x, y, (const FcChar8 *)p, (int)(end - p));
}

static void clear_art_placeholder(Display *dpy, Pixmap art_pix, GC gc) {
    XSetForeground(dpy, gc, COL_BG);
    XFillRectangle(dpy, art_pix, gc, 0, 0, ART_SZ, ART_SZ);
    XSetForeground(dpy, gc, COL_GRID);
    XDrawLine(dpy, art_pix, gc, 0, 0, ART_SZ - 1, ART_SZ - 1);
    XDrawLine(dpy, art_pix, gc, ART_SZ - 1, 0, 0, ART_SZ - 1);
}

static pid_t spawn_art_fetch(const char *art_url) {
    if (!art_url || !art_url[0]) return -1;
    unlink("/tmp/dwm-art.ready");
    pid_t pid = fork();
    if (pid == 0) {
        // Restore default SIGCHLD so system() can waitpid() properly
        signal(SIGCHLD, SIG_DFL);
        setenv("ART_URL", art_url, 1);
        int rc = 1;
        if (strncmp(art_url, "file://", 7) == 0) {
            setenv("ART_PATH", art_url + 7, 1);
            rc = system("magick \"$ART_PATH\" -resize 84x84^ -gravity center -extent 84x84 "
                        "-colorspace Gray -depth 8 gray:/tmp/dwm-art.gray 2>/dev/null");
        } else if (strncmp(art_url, "http", 4) == 0) {
            rc = system("curl -sL --max-time 4 \"$ART_URL\" -o /tmp/dwm-art.img && "
                        "magick /tmp/dwm-art.img -resize 84x84^ -gravity center -extent 84x84 "
                        "-colorspace Gray -depth 8 gray:/tmp/dwm-art.gray 2>/dev/null");
        }
        if (rc == 0) rename("/tmp/dwm-art.gray", "/tmp/dwm-art.ready");
        _exit(0);
    }
    return pid;
}

static int load_ready_art(Display *dpy, int scr, Pixmap art_pix, GC gc) {
    FILE *fp = fopen("/tmp/dwm-art.ready", "rb");
    if (!fp) return 0;
    uint8_t gray[ART_SZ * ART_SZ];
    size_t n = fread(gray, 1, sizeof(gray), fp);
    fclose(fp);
    unlink("/tmp/dwm-art.ready");
    if (n != sizeof(gray)) return 0;

    char *data = calloc(ART_SZ * ART_SZ, 4);
    if (!data) return 0;

    XImage *img = XCreateImage(dpy, DefaultVisual(dpy, scr), DefaultDepth(dpy, scr),
                               ZPixmap, 0, data, ART_SZ, ART_SZ, 32, 0);
    if (!img) {
        free(data);
        return 0;
    }

    const unsigned long pal[4] = { COL_BG, COL_DITH1, COL_DITH2, COL_DITH3 };
    for (int y = 0; y < ART_SZ; y++) {
        for (int x = 0; x < ART_SZ; x++) {
            int val = gray[y * ART_SZ + x];
            int thresh = (bayer4[y & 3][x & 3] * 16) - 120;
            int idx = (val + thresh / 3) / 64;
            if (idx < 0) idx = 0;
            if (idx > 3) idx = 3;
            XPutPixel(img, x, y, pal[idx]);
        }
    }

    XPutImage(dpy, art_pix, gc, img, 0, 0, 0, 0, ART_SZ, ART_SZ);
    XDestroyImage(img);
    return 1;
}

static void fetch_metadata(char *status, char *title, char *artist, char *art_url,
                           double *pos_sec, double *len_sec) {
    FILE *fp = popen("playerctl metadata --format "
                     "'{{status}}\t{{position}}\t{{mpris:length}}\t{{mpris:artUrl}}\t{{title}}\t{{artist}}' 2>/dev/null", "r");
    if (!fp) return;
    char line[1024] = "";
    if (!fgets(line, sizeof(line), fp)) {
        pclose(fp);
        strcpy(status, "STOPPED");
        strcpy(title, "No Track");
        artist[0] = '\0';
        art_url[0] = '\0';
        *pos_sec = 0.0;
        *len_sec = 0.0;
        return;
    }
    pclose(fp);
    line[strcspn(line, "\r\n")] = 0;

    char *fields[6] = {0};
    char *p = line;
    for (int i = 0; i < 6; i++) {
        fields[i] = p;
        char *tab = strchr(p, '\t');
        if (tab) { *tab = '\0'; p = tab + 1; }
        else break;
    }

    snprintf(status,  32,  "%s", (fields[0] && fields[0][0]) ? fields[0] : "STOPPED");
    *pos_sec = (fields[1] && fields[1][0]) ? atof(fields[1]) / 1000000.0 : 0.0;
    *len_sec = (fields[2] && fields[2][0]) ? atof(fields[2]) / 1000000.0 : 0.0;
    snprintf(art_url, 512, "%s", fields[3] ? fields[3] : "");
    snprintf(title,   256, "%s", (fields[4] && fields[4][0]) ? fields[4] : "No Track");
    snprintf(artist,  256, "%s", fields[5] ? fields[5] : "");
}

int main(void) {
    signal(SIGCHLD, SIG_IGN);

    Display *dpy = XOpenDisplay(NULL);
    if (!dpy) return 1;
    int scr = DefaultScreen(dpy);
    int sw = DisplayWidth(dpy, scr);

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
    Pixmap art_pix = XCreatePixmap(dpy, win, ART_SZ, ART_SZ, DefaultDepth(dpy, scr));
    GC gc = XCreateGC(dpy, buf, 0, NULL);
    clear_art_placeholder(dpy, art_pix, gc);

    XftDraw *draw = XftDrawCreate(dpy, buf, DefaultVisual(dpy, scr), DefaultColormap(dpy, scr));
    XftFont *font = XftFontOpenName(dpy, scr, "Terminus:pixelsize=14:antialias=false");

    XftColor c_fg, c_acc, c_mut, c_cyn;
    XftColorAllocName(dpy, DefaultVisual(dpy, scr), DefaultColormap(dpy, scr), COL_FG, &c_fg);
    XftColorAllocName(dpy, DefaultVisual(dpy, scr), DefaultColormap(dpy, scr), COL_ACCENT, &c_acc);
    XftColorAllocName(dpy, DefaultVisual(dpy, scr), DefaultColormap(dpy, scr), COL_MUTED, &c_mut);
    XftColorAllocName(dpy, DefaultVisual(dpy, scr), DefaultColormap(dpy, scr), COL_CYAN, &c_cyn);

    char title[256] = "No Track", artist[256] = "", status[32] = "STOPPED";
    char art_url[512] = "", last_art_url[512] = "__init__";
    double pos_sec = 0.0, len_sec = 0.0;
    int scroll_pos = 0, dirty = 1, art_pending = 0, title_scrolls = 0;

    long long last_meta = 0, last_scroll = now_ms(), last_sec_tick = now_ms();
    struct pollfd pfd = { .fd = ConnectionNumber(dpy), .events = POLLIN };

    while (1) {
        long long t = now_ms();

        if (t - last_meta >= 2000) {
            fetch_metadata(status, title, artist, art_url, &pos_sec, &len_sec);
            last_meta = t;
            last_sec_tick = t;
            if (strcmp(art_url, last_art_url) != 0) {
                strncpy(last_art_url, art_url, sizeof(last_art_url) - 1);
                clear_art_placeholder(dpy, art_pix, gc);
                if (spawn_art_fetch(art_url) > 0) art_pending = 1;
                scroll_pos = 0;
            }
            dirty = 1;
        }

        if (art_pending && load_ready_art(dpy, scr, art_pix, gc)) {
            art_pending = 0;
            dirty = 1;
        }

        int playing = (strcmp(status, "Playing") == 0);
        if (playing && t - last_sec_tick >= 1000) {
            pos_sec += 1.0;
            if (len_sec > 0.0 && pos_sec > len_sec) pos_sec = len_sec;
            last_sec_tick = t;
            dirty = 1;
        }

        int needs_scroll = title_scrolls || (utf8_strlen(artist) > MAX_COLS);
        if (needs_scroll && t - last_scroll >= 180) {
            scroll_pos++;
            last_scroll = t;
            dirty = 1;
        }

        if (dirty) {
            XSetForeground(dpy, gc, COL_BG);
            XFillRectangle(dpy, buf, gc, 0, 0, W, H);

            char st_upper[32];
            snprintf(st_upper, sizeof(st_upper), "%s", status);
            for (int i = 0; st_upper[i]; i++)
                if (st_upper[i] >= 'a' && st_upper[i] <= 'z') st_upper[i] -= 32;
            XftDrawStringUtf8(draw, &c_acc, font, 12, 20, (FcChar8 *)st_upper, strlen(st_upper));

            XCopyArea(dpy, art_pix, buf, gc, 0, 0, ART_SZ, ART_SZ, 12, 32);
            XSetForeground(dpy, gc, COL_BORDER);
            XDrawRectangle(dpy, buf, gc, 12, 32, ART_SZ, ART_SZ);

            int rx_col = 108;
            title_scrolls = draw_title_with_brackets(draw, &c_fg, font, rx_col, 46, 18, title, scroll_pos);
            draw_scrolling_line(draw, &c_mut, font, rx_col, 108, artist[0] ? artist : "-", scroll_pos);

            char t_pos[16], t_len[16], bar_str[64];
            format_time(pos_sec, t_pos, sizeof(t_pos));
            format_time(len_sec, t_len, sizeof(t_len));
            int filled = (len_sec > 0.0) ? (int)((pos_sec / len_sec) * BAR_CHARS) : 0;
            if (filled < 0) filled = 0;
            if (filled > BAR_CHARS) filled = BAR_CHARS;

            char bar_fill[BAR_CHARS + 1], bar_rem[BAR_CHARS + 1];
            memset(bar_fill, '=', filled); bar_fill[filled] = '\0';
            memset(bar_rem, '-', BAR_CHARS - filled); bar_rem[BAR_CHARS - filled] = '\0';

            snprintf(bar_str, sizeof(bar_str), "%s [", t_pos);
            XftDrawStringUtf8(draw, &c_fg,  font, 12, 144, (FcChar8 *)bar_str, strlen(bar_str));
            XftDrawStringUtf8(draw, &c_cyn, font, 12 + 7 * 7, 144, (FcChar8 *)bar_fill, filled);
            XftDrawStringUtf8(draw, &c_mut, font, 12 + (7 + filled) * 7, 144, (FcChar8 *)bar_rem, BAR_CHARS - filled);
            snprintf(bar_str, sizeof(bar_str), "] %s", t_len);
            XftDrawStringUtf8(draw, &c_fg,  font, 12 + (7 + BAR_CHARS) * 7, 144, (FcChar8 *)bar_str, strlen(bar_str));

            const char *play_lbl = playing ? "[ || ]" : "[ |> ]";
            XftDrawStringUtf8(draw, &c_acc, font, 68,  170, (FcChar8 *)"[ |<< ]", 7);
            XftDrawStringUtf8(draw, &c_fg,  font, 164, 170, (FcChar8 *)play_lbl, strlen(play_lbl));
            XftDrawStringUtf8(draw, &c_acc, font, 254, 170, (FcChar8 *)"[ >>| ]", 7);

            XCopyArea(dpy, buf, win, gc, 0, 0, W, H, 0, 0);
            XFlush(dpy);
            dirty = 0;
        }

        int timeout = (needs_scroll || art_pending) ? 150 : 1000;
        if (poll(&pfd, 1, timeout) > 0) {
            while (XPending(dpy)) {
                XEvent ev;
                XNextEvent(dpy, &ev);
                if (ev.type == Expose) dirty = 1;
                else if (ev.type == KeyPress) goto done;
                else if (ev.type == ButtonPress) {
                    int x = ev.xbutton.x, y = ev.xbutton.y;
                    if (y >= 132 && y <= 152 && len_sec > 0.0) {
                        int bx1 = 60, bx2 = W - 60;
                        if (x >= bx1 && x <= bx2) {
                            double target = ((double)(x - bx1) / (double)(bx2 - bx1)) * len_sec;
                            char cmd[64];
                            snprintf(cmd, sizeof(cmd), "playerctl position %.1f &", target);
                            system(cmd);
                            pos_sec = target;
                            last_meta = now_ms() - 1800;
                            dirty = 1;
                        }
                    } else if (y > 155) {
                        if (x < W / 3) system("playerctl previous &");
                        else if (x < 2 * W / 3) system("playerctl play-pause &");
                        else system("playerctl next &");
                        last_meta = now_ms() - 1850;
                    } else {
                        goto done;
                    }
                }
            }
        }
    }

done:
    XftDrawDestroy(draw);
    XFreePixmap(dpy, art_pix);
    XFreePixmap(dpy, buf);
    XCloseDisplay(dpy);
    return 0;
}
