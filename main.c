#define _GNU_SOURCE
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <errno.h>
#include <fcntl.h>
#include <locale.h>
#include <limits.h>
#include <time.h>
#include <poll.h>
#include <pty.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <vterm.h>
#include <wchar.h>
#include <X11/extensions/Xrender.h>
#include <X11/extensions/shape.h>

enum { CW = 10, CH = 22, PAD = 18, BAR = 42, MAX_TABS = 16, HISTORY = 128 };
enum { BG = 0x111111, ACCENT = 0x70e2c1 };
static char shell_name[9] = "sh";
typedef struct {
    unsigned code, fg, bg;
} Cell;

typedef struct {
    int fd, visible, blink, head, count, offset;
    VTerm *vt;
    VTermScreen *screen;
    Cell *history[HISTORY];
    int widths[HISTORY];
    char pending[32768];
    size_t used;
} Tab;

static Display *display;
static Window window;
static GC gc;
static Pixmap frame;
static GlyphSet font;
static Picture canvas;
static XIC input;
static Atom wm_delete, clipboard, utf8, targets;
static unsigned char glyph[65536];
static int cols = 80, rows = 24, width = 80*CW+2*PAD, height = 24*CH+2*PAD+BAR;
static Tab *tabs[MAX_TABS], *paste_target;
static int current, total, dirty = 1;
enum { BLINK_MS = 550 };
static int focused, cursor_on = 1;
static long next_blink;

static void reset_blink(void) {
    next_blink = 0;
    if (!cursor_on) dirty = 1;
    cursor_on = 1;
}
static int start = -1, end = -1, dragging;
static char *selection;

static void fail(const char *msg) {
    fprintf(stderr, "TermTIX: %s\n", msg);
    exit(1);
}

static void load_font(void) {
    static const struct {
        unsigned id;
        unsigned char w, h;
        signed char x, y;
        const char *mask;
    } atlas[] = {
#include "font.inc"
    };
    XRenderPictFormat *alpha = XRenderFindStandardFormat(display, PictStandardA8);
    if (!alpha) fail("XRender A8 format unavailable");
    font = XRenderCreateGlyphSet(display, alpha);
    for (size_t i = 0; i < sizeof atlas / sizeof *atlas; i++) {
        Glyph id = atlas[i].id;
        XGlyphInfo metrics = {atlas[i].w, atlas[i].h, atlas[i].x, atlas[i].y,
                              id >= 65536 ? 8 : CW, 0};
        int size = ((atlas[i].w + 3) & ~3) * atlas[i].h;
        XRenderAddGlyphs(display, font, &id, &metrics, 1, atlas[i].mask, size);
        if (id < 65536) glyph[id] = 1;
    }
}

static Picture ink(unsigned rgb) {
    static struct { unsigned rgb; Picture pic; } cache[64];
    unsigned i = (rgb ^ (rgb >> 8) ^ (rgb >> 16)) & 63;
    if (!cache[i].pic || cache[i].rgb != rgb) {
        if (cache[i].pic) XRenderFreePicture(display, cache[i].pic);
        XRenderColor c = {(rgb >> 16)*257, ((rgb >> 8)&255)*257, (rgb&255)*257, 65535};
        cache[i].rgb = rgb;
        cache[i].pic = XRenderCreateSolidFill(display, &c);
    }
    return cache[i].pic;
}

static void rect(int x, int y, int w, int h, unsigned rgb) {
    XSetForeground(display, gc, rgb);
    XFillRectangle(display, frame, gc, x, y, w, h);
}

static void label(int x, int y, const char *s, unsigned rgb) {
    unsigned text[64];
    int n = 0;
    while (*s && n < 64) text[n++] = 65536 + (unsigned char)*s++;
    XRenderCompositeString32(display, PictOpOver, ink(rgb), canvas, NULL,
                             font, 0, 0, x, y, text, n);
}

enum { LEFT = 54, TAB = 132, TAB_BG = 0x20000, CLOSE_BG, ADD_BG };
static int first_tab, shown, can_shape;

// Reuse the A8 glyph cache for the three antialiased toolbar shapes.
static void rounded_mask(Glyph id, int w, int h, int r) {
    unsigned char mask[TAB * BAR] = {0};
    int stride = (w+3) & ~3;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int dx = r - 1 - (x < w/2 ? x : w-1-x);
            int dy = r - 1 - (y < h/2 ? y : h-1-y);
            int coverage = 0;
            for (int i = 1; i < 8; i += 2)
                for (int j = 1; j < 8; j += 2) {
                    int a = dx < 0 ? 0 : dx*8+i;
                    int b = dy < 0 ? 0 : dy*8+j;
                    coverage += a*a + b*b <= 64*r*r;
                }
            mask[y*stride+x] = coverage*255/16;
        }
    }
    XGlyphInfo metrics = {w, h, 0, 0, 0, 0};
    XRenderAddGlyphs(display, font, &id, &metrics, 1, (char *)mask, stride*h);
}

static void shape(unsigned id, int x, int y, unsigned rgb) {
    XRenderCompositeString32(display, PictOpOver, ink(rgb), canvas, NULL,
                             font, 0, 0, x, y, &id, 1);
}

static void round_window(int w, int h) {
    if (!can_shape) return;
    enum { R = 12 };
    if (w <= 2*R || h <= 2*R) {
        XShapeCombineMask(display, window, ShapeBounding, 0, 0, None, ShapeSet);
        return;
    }
    XRectangle bands[2*R+1];
    for (int y = 0; y < R; y++) {
        int dy = 2*(R-y)-1, inset = 0;
        while ((2*(R-inset)-1)*(2*(R-inset)-1) + dy*dy > 4*R*R) inset++;
        bands[y] = (XRectangle){inset, y, w-2*inset, 1};
        bands[2*R-y] = (XRectangle){inset, h-1-y, w-2*inset, 1};
    }
    bands[R] = (XRectangle){0, R, w, h-2*R};
    XShapeCombineRectangles(display, window, ShapeBounding, 0, 0, bands,
                            2*R+1, ShapeSet, YXBanded);
}

static void toolbar(void) {
    rect(0, 0, width, BAR, 0x373737);
    rect(0, BAR-1, width, 1, 0x292929);
    XSetForeground(display, gc, ACCENT);
    XSetLineAttributes(display, gc, 2, LineSolid, CapRound, JoinRound);
    XPoint prompt[] = {{18, 15}, {24, 21}, {18, 27}};
    XDrawLines(display, frame, gc, prompt, 3, CoordModeOrigin);
    XDrawLine(display, frame, gc, 26, 27, 33, 27);
    int slots = (width - LEFT - 44) / TAB;
    if (slots < 1) slots = 1;
    shown = total < slots ? total : slots;
    if (first_tab > total - shown) first_tab = total - shown;
    if (current < first_tab) first_tab = current;
    if (current >= first_tab + shown) first_tab = current - shown + 1;
    char text[48];
    for (int i = 0; i < shown; i++) {
        int x = LEFT + i*TAB, active = i+first_tab == current;
        shape(TAB_BG, x, 6, active ? 0x171717 : 0x454545);
        snprintf(text, sizeof text, "%.8s %02d", shell_name, first_tab+i+1);
        label(x+12, 26, text, active ? 0xffffff : 0xdddddd);
        shape(CLOSE_BG, x+104, 12, active ? 0x363636 : 0x565656);
        XSetForeground(display, gc, 0xe2e2e2);
        XSetLineAttributes(display, gc, 1, LineSolid, CapRound, JoinRound);
        XDrawLine(display, frame, gc, x+110, 18, x+116, 24);
        XDrawLine(display, frame, gc, x+116, 18, x+110, 24);
    }
    int plus = LEFT + shown*TAB + 20;
    if (total < MAX_TABS) {
        shape(ADD_BG, plus-14, 7, 0x505050);
        rect(plus-5, 21, 11, 1, 0xeeeeee);
        rect(plus, 16, 1, 11, 0xeeeeee);
    }
    if (width - plus > 144) {
        snprintf(text, sizeof text, "%d x %d", cols, rows);
        label(width-18-8*strlen(text), 26, text, 0xcacaca);
    }
}

static unsigned color(Tab *t, VTermColor c, int bold) {
    if (VTERM_COLOR_IS_DEFAULT_BG(&c)) return BG;
    if (VTERM_COLOR_IS_DEFAULT_FG(&c)) return bold ? 0xffffff : 0xdddddd;
    vterm_screen_convert_color_to_rgb(t->screen, &c);
    return c.rgb.red << 16 | c.rgb.green << 8 | c.rgb.blue;
}

static Cell convert(Tab *t, VTermScreenCell c) {
    unsigned fg = color(t, c.fg, c.attrs.bold), bg = color(t, c.bg, 0);
    unsigned code = c.chars[0];
    if (!code || code == UINT32_MAX) code = ' ';
    return c.attrs.reverse ? (Cell){code, bg, fg} : (Cell){code, fg, bg};
}

static int push_line(int n, const VTermScreenCell *line, void *data) {
    Tab *t = data;
    int i = t->head;
    Cell *cells = realloc(t->history[i], n * sizeof(Cell));
    if (!cells) return 0;
    for (int x = 0; x < n; x++) cells[x] = convert(t, line[x]);
    t->history[i] = cells;
    t->widths[i] = n;
    t->head = (i + 1) % HISTORY;
    if (t->count < HISTORY) t->count++;
    if (t->offset && t->offset < t->count) t->offset++;
    return 1;
}

static int clear_history(void *data) {
    Tab *t = data;
    t->offset = t->count = 0;
    return 1;
}

static int property(VTermProp prop, VTermValue *val, void *data) {
    Tab *t = data;
    if (prop == VTERM_PROP_CURSORVISIBLE) t->visible = val->boolean;
    if (prop == VTERM_PROP_CURSORBLINK) t->blink = val->boolean;
    if (total && t == tabs[current] &&
        (prop == VTERM_PROP_CURSORVISIBLE || prop == VTERM_PROP_CURSORBLINK))
        reset_blink();
    if (prop == VTERM_PROP_ALTSCREEN) t->offset = 0;
    return 1;
}

static Cell cell_at(Tab *t, int x, int y) {
    y -= t->offset;
    if (y < 0) {
        int i = (t->head + HISTORY + y) % HISTORY;
        if (x < t->widths[i]) return t->history[i][x];
        return (Cell){' ', 0xdddddd, BG};
    }
    VTermScreenCell c = {0};
    vterm_screen_get_cell(t->screen, (VTermPos){y, x}, &c);
    return convert(t, c);
}

static void draw(int cursor_only) {
    Tab *t = tabs[current];
    VTermPos cursor;
    vterm_state_get_cursorpos(vterm_obtain_state(t->vt), &cursor);
    int left = cursor_only ? cursor.col : 0, right = cursor_only ? left+1 : cols;
    int first = cursor_only ? cursor.row : 0, last = cursor_only ? first+1 : rows;
    int dx = cursor_only ? PAD + left*CW : 0, dy = cursor_only ? BAR + PAD + first*CH : 0;
    int w = cursor_only ? CW : width, h = cursor_only ? CH : height;
    rect(dx, dy, w, h, BG);
    if (!cursor_only) toolbar();
    for (int y = first; y < last; y++) {
        int top = BAR + PAD + y*CH;
        unsigned run[128], fg = 0;
        int n = 0;
        for (int x = left; x < right; x++) {
            Cell c = cell_at(t, x, y);
            int i = y * cols + x;
            int selected = (i >= start && i <= end) || (i >= end && i <= start);
            if (selected || (cursor_on && t->visible && !t->offset && cursor.row == y && cursor.col == x)) {
                unsigned tmp = c.fg;
                c.fg = c.bg;
                c.bg = tmp;
            }
            if (c.bg != BG) rect(PAD+x*CW, top, CW, CH, c.bg);
            if (n && (c.fg != fg || n == 128 || c.code == ' ')) {
                XRenderCompositeString32(display, PictOpOver, ink(fg), canvas, NULL,
                                         font, 0, 0, PAD+(x-n)*CW, top+16, run, n);
                n = 0;
            }
            if (c.code != ' ') {
                fg = c.fg;
                run[n++] = c.code < 65536 && glyph[c.code] ? c.code : '?';
            }
        }
        if (n) XRenderCompositeString32(display, PictOpOver, ink(fg), canvas, NULL,
                                         font, 0, 0, PAD+(right-n)*CW, top+16, run, n);
    }
    XCopyArea(display, frame, window, gc, dx, dy, w, h, dx, dy);
    XFlush(display);
    dirty = 0;
}

static void reset_selection(void) {
    start = end = -1;
    dragging = 0;
    dirty = 1;
}

static void activate(int index) {
    paste_target = NULL;
    current = index;
    reset_blink();
    XStoreName(display, window, "TermTIX");
    reset_selection();
}

static void resize(int w, int h) {
    if (canvas) XRenderFreePicture(display, canvas);
    if (frame) XFreePixmap(display, frame);
    round_window(w, h);
    width = w;
    height = h;
    frame = XCreatePixmap(display, window, w, h, DefaultDepth(display, DefaultScreen(display)));
    canvas = XRenderCreatePicture(display, frame,
        XRenderFindVisualFormat(display, DefaultVisual(display, DefaultScreen(display))), 0, NULL);
    cols = (w - PAD*2) / CW;
    rows = (h - BAR - PAD*2) / CH;
    if (cols < 2) cols = 2;
    if (rows < 2) rows = 2;
    struct winsize size = {rows, cols, 0, 0};
    for (int i = 0; i < total; i++) {
        vterm_set_size(tabs[i]->vt, rows, cols);
        ioctl(tabs[i]->fd, TIOCSWINSZ, &size);
    }
    activate(current);
}

static void queue_output(const char *s, size_t n, void *data) {
    Tab *t = data;
    if (n > sizeof t->pending - t->used) {
        XBell(display, 0);
        return;
    }
    memcpy(t->pending + t->used, s, n);
    t->used += n;
}

static void new_tab(void) {
    if (total == MAX_TABS) return;
    struct winsize size = {rows, cols, 0, 0};
    int fd;
    pid_t pid = forkpty(&fd, NULL, NULL, &size);
    if (pid < 0) { perror("forkpty"); return; }
    if (!pid) {
        signal(SIGCHLD, SIG_DFL);
        struct passwd *pw = getpwuid(getuid());
        const char *shell = pw && *pw->pw_shell ? pw->pw_shell : "/bin/sh";
        setenv("TERM", "xterm-256color", 1);
        execl(shell, shell, (char *)NULL);
        perror(shell);
        _exit(127);
    }
    if (fcntl(fd, F_SETFD, FD_CLOEXEC) < 0 || fcntl(fd, F_SETFL, O_NONBLOCK) < 0)
        fail("cannot configure PTY");
    Tab *t = calloc(1, sizeof *t);
    if (!t) fail("out of memory");
    t->fd = fd;
    t->visible = t->blink = 1;
    t->vt = vterm_new(rows, cols);
    vterm_set_utf8(t->vt, 1);
    vterm_output_set_callback(t->vt, queue_output, t);
    t->screen = vterm_obtain_screen(t->vt);
    static const VTermScreenCallbacks callbacks = {
        .settermprop = property, .sb_pushline = push_line, .sb_clear = clear_history
    };
    vterm_screen_set_callbacks(t->screen, &callbacks, t);
    vterm_screen_enable_altscreen(t->screen, 1);
    vterm_screen_reset(t->screen, 1);
    tabs[total++] = t;
    activate(total - 1);
}

static void close_tab(int i) {
    Tab *t = tabs[i];
    close(t->fd);
    vterm_free(t->vt);
    for (int j = 0; j < HISTORY; j++) free(t->history[j]);
    free(t);
    total--;
    memmove(tabs+i, tabs+i+1, (total-i) * sizeof *tabs);
    if (current > i || current == total) current--;
    if (total) activate(current);
}

static int position(int x, int y) {
    x = (x - PAD) / CW;
    y = (y - BAR - PAD) / CH;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= cols) x = cols - 1;
    if (y >= rows) y = rows - 1;
    return y * cols + x;
}

static void copy_selection(void) {
    if (start < 0) return;
    int a = start < end ? start : end, b = start + end - a;
    char *text = malloc((size_t)(b-a+1) * (MB_LEN_MAX+1) + 1);
    if (!text) return;
    char *out = text;
    for (int i = a; i <= b; i++) {
        Cell c = cell_at(tabs[current], i % cols, i / cols);
        size_t n = wcrtomb(out, c.code, NULL);
        if (n != (size_t)-1) out += n;
        if ((i+1) % cols == 0) {
            while (out > text && out[-1] == ' ') out--;
            if (i != b) *out++ = '\n';
        }
    }
    *out = 0;
    free(selection);
    selection = text;
    XSetSelectionOwner(display, clipboard, window, CurrentTime);
}

static void send_selection(XSelectionRequestEvent *r) {
    XEvent reply = {0};
    reply.xselection = (XSelectionEvent){
        .type = SelectionNotify, .display = display, .requestor = r->requestor,
        .selection = r->selection, .target = r->target, .time = r->time
    };
    Atom dest = r->property ? r->property : r->target;
    if (r->target == targets) {
        Atom types[] = {targets, utf8};
        XChangeProperty(display, r->requestor, dest, XA_ATOM, 32, PropModeReplace,
                        (unsigned char *)types, 2);
        reply.xselection.property = dest;
    } else if (r->target == utf8 && selection && strlen(selection) <= 65536) {
        XChangeProperty(display, r->requestor, dest, utf8, 8, PropModeReplace,
                        (unsigned char *)selection, strlen(selection));
        reply.xselection.property = dest;
    }
    XSendEvent(display, r->requestor, False, 0, &reply);
}

static void paste(Tab *t) {
    Atom type;
    int format;
    unsigned long n, remaining;
    unsigned char *data = NULL;
    if (XGetWindowProperty(display, window, clipboard, 0, 8192, True, utf8,
                           &type, &format, &n, &remaining, &data) != Success) return;
    if (type == utf8 && format == 8 && !remaining && n + 16 + t->used <= sizeof t->pending) {
        size_t len = 0;
        for (size_t i = 0; i < n; i++) {
            if (data[i] == '\n' || data[i] == '\t' || (data[i] >= 32 && data[i] != 127))
                data[len++] = data[i];
        }
        vterm_keyboard_start_paste(t->vt);
        queue_output((char *)data, len, t);
        vterm_keyboard_end_paste(t->vt);
    } else XBell(display, 0);
    XFree(data);
}

static void scroll_by(Tab *t, int delta) {
    t->offset += delta;
    if (t->offset < 0) t->offset = 0;
    if (t->offset > t->count) t->offset = t->count;
    reset_selection();
}

static VTermKey special_key(KeySym key) {
    if (key >= XK_F1 && key <= XK_F35) return VTERM_KEY_FUNCTION(key-XK_F1+1);
    switch (key) {
        case XK_Return: case XK_KP_Enter: return VTERM_KEY_ENTER;
        case XK_Tab: case XK_ISO_Left_Tab: return VTERM_KEY_TAB;
        case XK_Escape: return VTERM_KEY_ESCAPE;
        case XK_BackSpace: return VTERM_KEY_BACKSPACE;
        case XK_Insert: return VTERM_KEY_INS;
        case XK_Delete: return VTERM_KEY_DEL;
        case XK_Up: return VTERM_KEY_UP;
        case XK_Down: return VTERM_KEY_DOWN;
        case XK_Left: return VTERM_KEY_LEFT;
        case XK_Right: return VTERM_KEY_RIGHT;
        case XK_Home: return VTERM_KEY_HOME;
        case XK_End: return VTERM_KEY_END;
        case XK_Page_Up: return VTERM_KEY_PAGEUP;
        case XK_Page_Down: return VTERM_KEY_PAGEDOWN;
        default: return VTERM_KEY_NONE;
    }
}

static void keypress(Tab *t, XKeyEvent *e) {
    char buf[128];
    KeySym key = NoSymbol;
    Status status = 0;
    int n = input ? Xutf8LookupString(input, e, buf, sizeof buf, &key, &status)
                  : XLookupString(e, buf, sizeof buf, &key, NULL);
    if (status == XBufferOverflow) return;
    int ctrl = e->state & ControlMask, shift = e->state & ShiftMask;
    int alt = e->state & Mod1Mask;
    if (ctrl && shift) {
        switch (XLookupKeysym(e, 0)) {
            case XK_t: new_tab(); return;
            case XK_w: close_tab(current); return;
            case XK_c: copy_selection(); return;
            case XK_v:
                paste_target = t;
                XConvertSelection(display, clipboard, utf8, clipboard, window, e->time);
                return;
        }
    }
    if (key == XK_Page_Up || key == XK_Page_Down) {
        int dir = key == XK_Page_Up ? -1 : 1;
        if (ctrl) { activate((current+dir+total) % total); return; }
        if (shift) { scroll_by(t, -dir * (rows-1)); return; }
    }
    VTermKey special = special_key(key);
    if (!special && !n) return;
    if (t->offset || start >= 0) scroll_by(t, -t->offset);
    int mods = (ctrl ? VTERM_MOD_CTRL : 0) | (alt ? VTERM_MOD_ALT : 0);
    if (special) {
        vterm_keyboard_key(t->vt, special, mods | (shift ? VTERM_MOD_SHIFT : 0));
    } else {
        if (alt) queue_output("\033", 1, t);
        queue_output(buf, n, t);
    }
}

static void handle(XEvent *e) {
    Tab *t = tabs[current];
    switch (e->type) {
        case Expose: dirty = 1; break;
        case ConfigureNotify:
            if (width != e->xconfigure.width || height != e->xconfigure.height)
                resize(e->xconfigure.width, e->xconfigure.height);
            break;
        case ClientMessage:
            if ((Atom)e->xclient.data.l[0] == wm_delete)
                while (total) close_tab(total-1);
            break;
        case FocusIn:
            focused = 1;
            reset_blink();
            if (input) XSetICFocus(input);
            break;
        case FocusOut:
            focused = 0;
            reset_blink();
            if (input) XUnsetICFocus(input);
            break;
        case KeyPress: reset_blink(); keypress(t, &e->xkey); break;
        case ButtonPress:
            if (e->xbutton.y < BAR) {
                int x = e->xbutton.x - LEFT;
                if (e->xbutton.button == Button4) activate((current+total-1)%total);
                if (e->xbutton.button == Button5) activate((current+1)%total);
                if (x < 0 || e->xbutton.button != Button1 ||
                    e->xbutton.y < 6 || e->xbutton.y >= BAR-6) break;
                int index = first_tab + x/TAB;
                if (x/TAB < shown && index < total && x%TAB < TAB-5) {
                    if (x%TAB >= 102 && x%TAB < 124 && abs(e->xbutton.y-21) <= 11) close_tab(index);
                    else activate(index);
                } else if (abs(x - shown*TAB - 20) <= 15) new_tab();
                break;
            }
            if (e->xbutton.button == Button1) {
                start = end = position(e->xbutton.x, e->xbutton.y);
                dragging = dirty = 1;
            } else if (e->xbutton.button == Button4) scroll_by(t, 3);
            else if (e->xbutton.button == Button5) scroll_by(t, -3);
            break;
        case MotionNotify:
            if (dragging) {
                end = position(e->xmotion.x, e->xmotion.y);
                dirty = 1;
            }
            break;
        case ButtonRelease: dragging = 0; break;
        case SelectionRequest: send_selection(&e->xselectionrequest); break;
        case SelectionNotify:
            if (t == paste_target && e->xselection.property == clipboard) paste(t);
            paste_target = NULL;
            break;
    }
}

static long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000;
}

static void run(void) {
    long next_frame = 0;
    while (total) {
        while (total && XPending(display)) {
            XEvent e;
            XNextEvent(display, &e);
            if (!XFilterEvent(&e, None)) handle(&e);
        }
        if (!total) break;
        // Coalesce bursts of PTY output without waking an idle window.
        long now = now_ms();
        Tab *active = tabs[current];
        int blinking = focused && active->visible && active->blink && !active->offset;
        if (!blinking) reset_blink();
        else if (!next_blink) next_blink = now + BLINK_MS;
        else if (now >= next_blink) {
            cursor_on = !cursor_on;
            next_blink = now + BLINK_MS;
            if (!dirty) draw(1);
        }
        if (dirty && now >= next_frame) {
            draw(0);
            next_frame = now + 16;
        }
        int timeout = dirty ? (int)(next_frame - now) : -1;
        if (blinking && (timeout < 0 || next_blink - now < timeout))
            timeout = (int)(next_blink - now);
        struct pollfd fds[MAX_TABS+1] = {{ConnectionNumber(display), POLLIN, 0}};
        for (int i = 0; i < total; i++)
            fds[i+1] = (struct pollfd){tabs[i]->fd, POLLIN | (tabs[i]->used ? POLLOUT : 0), 0};
        if (poll(fds, total+1, timeout) < 0) {
            if (errno == EINTR) continue;
            fail("poll failed");
        }
        // Removing a tab only moves entries that have already been visited.
        for (int i = total-1; i >= 0; i--) {
            Tab *t = tabs[i];
            int events = fds[i+1].revents;
            if (events & POLLOUT) {
                ssize_t n = write(t->fd, t->pending, t->used);
                if (n > 0) {
                    t->used -= n;
                    memmove(t->pending, t->pending+n, t->used);
                }
            }
            if (events & (POLLIN | POLLHUP | POLLERR)) {
                char buf[8192];
                ssize_t n = read(t->fd, buf, sizeof buf);
                if (n > 0) {
                    vterm_input_write(t->vt, buf, n);
                    vterm_screen_flush_damage(t->screen);
                    if (i == current) dirty = 1;
                } else if (!n || (errno != EAGAIN && errno != EINTR)) close_tab(i);
            }
        }
    }
}

int main(void) {
    setlocale(LC_CTYPE, "");
    signal(SIGCHLD, SIG_IGN);
    display = XOpenDisplay(NULL);
    if (!display) fail("cannot open X display");
    window = XCreateSimpleWindow(display, DefaultRootWindow(display), 0, 0, width, height,
                                 0, 0, BG);
    XSelectInput(display, window, ExposureMask | StructureNotifyMask | KeyPressMask |
                 ButtonPressMask | ButtonReleaseMask | Button1MotionMask | FocusChangeMask);
    wm_delete = XInternAtom(display, "WM_DELETE_WINDOW", False);
    clipboard = XInternAtom(display, "CLIPBOARD", False);
    targets = XInternAtom(display, "TARGETS", False);
    utf8 = XInternAtom(display, "UTF8_STRING", False);
    XSetWMProtocols(display, window, &wm_delete, 1);
    XIM im = XOpenIM(display, NULL, NULL, NULL);
    if (im) input = XCreateIC(im, XNInputStyle, XIMPreeditNothing | XIMStatusNothing,
                              XNClientWindow, window, NULL);
    gc = XCreateGC(display, window, 0, NULL);
    XSetGraphicsExposures(display, gc, False);
    struct passwd *pw = getpwuid(getuid());
    if (pw && *pw->pw_shell) {
        const char *name = strrchr(pw->pw_shell, '/');
        snprintf(shell_name, sizeof shell_name, "%.8s", name ? name+1 : pw->pw_shell);
    }
    load_font();
    rounded_mask(TAB_BG, TAB-5, 30, 11);
    rounded_mask(CLOSE_BG, 18, 18, 9);
    rounded_mask(ADD_BG, 28, 28, 14);
    int event_base, error_base;
    can_shape = XShapeQueryExtension(display, &event_base, &error_base);
    new_tab();
    if (!total) return 1;
    resize(width, height);
    XSizeHints hints = {.flags = PMinSize, .min_width = 240, .min_height = 144};
    XSetWMNormalHints(display, window, &hints);
    XMapWindow(display, window);
    run();
    free(selection);
    if (input) XDestroyIC(input);
    if (im) XCloseIM(im);
    XFreeGC(display, gc);
    XFreePixmap(display, frame);
    XRenderFreeGlyphSet(display, font);
    XRenderFreePicture(display, canvas);
    XCloseDisplay(display);
    return 0;
}
