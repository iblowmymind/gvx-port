/*
 * keyboard.c - GlobalView keyboard descriptions for today's X servers (gvxctl.h).
 *
 * GlobalView's [Keyboard Mapping] files bind Star keys to raw X keycodes of the vendor X
 * servers of the 1990s (Sun, IBM AIX, SGI).  X.Org uses evdev keycodes and XQuartz macOS
 * virtual keycodes + 8, so GlobalView finds no matching keyboard
 * (MappableKeysImpl.InitKeyMappings probes XKeysymToKeycode(Return)), runs without key
 * mappings, and the soft-key count of 0 crashes keyboard setup.  The generator converts a
 * vendor file through XKB key names:
 *
 *   vendor keycode --(xkb keycodes of that server)--> <KEYNAME> --(evdev | XQuartz)--> keycode
 *
 * The Star key names are positions in a layout (the header's KeyboardType/LayoutID), not
 * legends: the IBM file declares the Sun Type 4 layout (LayoutID 0), with which the
 * user's keyboard has no colon on shift+semicolon.  The typing block and the LayoutID
 * therefore come from a second file, the Sun Type 5 one (a PC-style layout, LayoutID 33):
 * a PC key gets the station a Type 5 user had at the same position.  The other keys get
 * the port's modern layout: F1-F10 the Type 5 soft keys, F11/F12 OPEN/PROPS, Escape STOP,
 * the editing cluster AGAIN/SAME/COPY over DELETE/FIND/MOVE.
 *
 * gvxctl writes the results into run/gen for each session (LinuxPC101Keyboard.data for
 * X.Org, XQuartzMacKeyboard.data for XQuartz) and selects one with XR_KEYBOARD.  Lines are
 * bytes (the files are Latin-1); the output keeps the source's line ends.
 */
#include "gvxctl.h"
#include "xkbtables.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ tables */
static int kc_get(const struct kc *t, const char *name)
{
    for (; name && t->name; t++) if (!strcmp(t->name, name)) return t->code;
    return -1;
}
/* the first name a table gives a keycode */
static const char *kc_name(const struct kc *t, int code)
{
    for (; t->name; t++) if (t->code == code) return t->name;
    return NULL;
}
static const char *ka_get(const struct ka *t, const char *alias)
{
    for (; alias && t->alias; t++) if (!strcmp(t->alias, alias)) return t->name;
    return NULL;
}
/* a key name's keycode in the target table, directly or through an alias (-1: none) */
static int target_code(const struct kc *target, const char *name)
{
    const char *c[3] = {name, ka_get(xkb_evdev_aliases, name), ka_get(xkb_qwerty_aliases, name)};
    for (int i = 0; i < 3; i++) {
        int k = c[i] ? kc_get(target, c[i]) : -1;
        if (k >= 0) return k;
    }
    return -1;
}

static int typing_block(const char *n)
{
    static const char *const fixed[] = {"TLDE", "BKSL", "ESC", "LSGT", "SPCE", NULL};
    for (int i = 0; fixed[i]; i++) if (!strcmp(n, fixed[i])) return 1;
    return strlen(n) == 4 && n[0] == 'A' && strchr("EDCB", n[1]) && isdigit((unsigned char)n[2]) &&
           isdigit((unsigned char)n[3]);
}

/* the modern layout: Star key -> slot (an XKB key name) */
struct slot { const char *key, *xkb; };
static const struct slot modern_evdev[] = {
    {"SYSTEMBIT", "ESC"}, {"TF1", "FK01"}, {"TF2", "FK02"}, {"TF3", "FK03"}, {"TF4", "FK04"}, {"TF5", "FK05"},
    {"TF6", "FK06"}, {"TF7", "FK07"}, {"TF8", "FK08"}, {"TF9", "FK09"}, {"TF10", "FK10"},
    {"LF7", "FK11"}, {"LF3", "FK12"}, {"LF4", "PRSC"}, {"ESC", "PAUS"},
    {"GRAVE", "TLDE"}, {"BACKSLASH", "BKSL"}, {"BACKSPACE", "BKSP"},
    {"TAB", "TAB"}, {"CAPSLOCK", "CAPS"}, {"RET", "RTRN"}, {"LEFTSHIFT", "LFSH"},
    {"RIGHTSHIFT", "RTSH"}, {"LEFTCTRL", "LCTL"}, {"LEFTMETABIT", "LALT"},
    {"SPACE", "SPCE"}, {"RIGHTMETABIT", "RALT"}, {"GRAPH", "RCTL"},
    {"LF2", "INS"}, {"LF8", "HOME"}, {"LF6", "PGUP"}, {"DELETE", "DELE"},
    {"LF9", "END"}, {"LF10", "PGDN"},
    {"HOLE02", "UP"}, {"HOLE04", "DOWN"}, {"HOLE74", "LEFT"}, {"HOLE4B", "RGHT"},
    {"BF16", "NMLK"}, {"RF5", "KPDV"}, {"RF6", "KPMU"}, {"BF15", "KPSU"},
    {"RF7", "KP7"}, {"UPARROW", "KP8"}, {"RF9", "KP9"}, {"BF14", "KPAD"},
    {"LEFTARROW", "KP4"}, {"RF11", "KP5"}, {"RIGHTARROW", "KP6"},
    {"RF13", "KP1"}, {"DOWNARROW", "KP2"}, {"RF15", "KP3"}, {"BF11", "KPEN"},
    {"BF8", "KP0"}, {"BF10", "KPDL"}, {NULL, NULL}};
static const struct slot modern_xquartz[] = {
    {"SYSTEMBIT", "ESC"}, {"TF1", "FK01"}, {"TF2", "FK02"}, {"TF3", "FK03"}, {"TF4", "FK04"}, {"TF5", "FK05"},
    {"TF6", "FK06"}, {"TF7", "FK07"}, {"TF8", "FK08"}, {"TF9", "FK09"}, {"TF10", "FK10"},
    {"LF7", "FK11"}, {"LF3", "FK12"}, {"LF4", "RWIN"},
    {"GRAVE", "TLDE"}, {"BACKSLASH", "BKSL"}, {"BACKSPACE", "BKSP"},
    {"TAB", "TAB"}, {"CAPSLOCK", "CAPS"}, {"RET", "RTRN"}, {"LEFTSHIFT", "LFSH"},
    {"RIGHTSHIFT", "RTSH"}, {"LEFTCTRL", "LCTL"}, {"LEFTMETABIT", "LALT"},
    {"SPACE", "SPCE"}, {"RIGHTMETABIT", "RALT"}, {"GRAPH", "RCTL"},
    {"LF2", "INS"}, {"LF8", "HOME"}, {"LF6", "PGUP"}, {"DELETE", "DELE"},
    {"LF9", "END"}, {"LF10", "PGDN"},
    {"HOLE02", "UP"}, {"HOLE04", "DOWN"}, {"HOLE74", "LEFT"}, {"HOLE4B", "RGHT"},
    {"BF16", "NMLK"}, {"RF5", "KPDV"}, {"RF6", "KPMU"}, {"BF15", "KPSU"},
    {"RF7", "KP7"}, {"UPARROW", "KP8"}, {"RF9", "KP9"}, {"BF14", "KPAD"},
    {"LEFTARROW", "KP4"}, {"RF11", "KP5"}, {"RIGHTARROW", "KP6"},
    {"RF13", "KP1"}, {"DOWNARROW", "KP2"}, {"RF15", "KP3"}, {"BF11", "KPEN"},
    {"BF8", "KP0"}, {"BF10", "KPDL"}, {NULL, NULL}};
/* positions of the vendor files deliberately left unbound */
static const char *const modern_unassigned[] = {"LF5", "LF16", "ALT", "TF11", "TF12", "RF1", "RF2", "RF3",
                                                "RF4", "BF13", "HOLE34", "HOLE4A", "HOLE60", "HOLE7B",
                                                "LINEFEED", "COMPOSE", NULL};
/* GlobalView reserves the first NumberOfUnused soft-key slots for fixed keys: OPEN and
   PROPS there, so the ten TF slots line up with their labels */
static const char *const softkey_triggers[] = {"LF7", "LF3", "TF1", "TF2", "TF3", "TF4", "TF5",
                                               "TF6", "TF7", "TF8", "TF9", "TF10", NULL};
static const int softkey_gaps[] = {9, 9, 17, 9, 9, 9, 17, 9, 9, 9, 17, 9};

static int controlled(const char *k)
{
    for (int i = 0; modern_evdev[i].key; i++) if (!strcmp(k, modern_evdev[i].key)) return 1;
    for (int i = 0; modern_xquartz[i].key; i++) if (!strcmp(k, modern_xquartz[i].key)) return 1;
    for (int i = 0; modern_unassigned[i]; i++) if (!strcmp(k, modern_unassigned[i])) return 1;
    return 0;
}
static int in_layout(const struct slot *l, const char *k)
{
    for (; l->key; l++) if (!strcmp(l->key, k)) return 1;
    return 0;
}

/* ------------------------------------------------------------------ lines */
struct lines { char **v; int n, cap; };
static void put(struct lines *L, int at, const char *s)
{
    if (L->n == L->cap) {
        L->cap = L->cap ? 2 * L->cap : 256;
        L->v = realloc(L->v, (size_t)L->cap * sizeof *L->v);
        if (!L->v) abort();
    }
    if (at < 0) at = L->n;
    memmove(L->v + at + 1, L->v + at, (size_t)(L->n - at) * sizeof *L->v);
    L->v[at] = strdup(s);
    if (!L->v[at]) abort();
    L->n++;
}
static void putf(struct lines *L, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void putf(struct lines *L, const char *fmt, ...)
{
    char b[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    put(L, -1, b);
}
static void lines_free(struct lines *L)
{
    for (int i = 0; i < L->n; i++) free(L->v[i]);
    free(L->v);
    L->v = NULL;
    L->n = L->cap = 0;
}
static int find(const struct lines *L, int from, const char *s)
{
    for (int i = from; i < L->n; i++) if (!strcmp(L->v[i], s)) return i;
    return -1;
}

/* split a file into lines: "\r\n" and "\r" count as "\n" (a final newline gives a last
   empty line); *nl gets the file's line end */
static void split(const char *text, size_t len, struct lines *L, const char **nl)
{
    int crlf = 0, cr = 0, lf = 0;
    for (size_t i = 0; i < len; i++) {
        if (text[i] == '\r' && i + 1 < len && text[i + 1] == '\n') crlf = 1;
        if (text[i] == '\r') cr = 1;
        if (text[i] == '\n') lf = 1;
    }
    *nl = crlf ? "\r\n" : cr && !lf ? "\r" : "\n";
    char *b = malloc(len + 1);
    if (!b) abort();
    size_t s = 0;
    for (size_t i = 0;; i++) {
        if (i == len || text[i] == '\n' || text[i] == '\r') {
            memcpy(b, text + s, i - s);
            b[i - s] = 0;
            put(L, -1, b);
            if (i == len) break;
            if (text[i] == '\r' && i + 1 < len && text[i + 1] == '\n') i++;
            s = i + 1;
        }
    }
    free(b);
}

/* white space as Python's str methods know it in Latin-1 */
static int ws(unsigned char c)
{
    return c == ' ' || (c >= '\t' && c <= '\r') || (c >= 0x1c && c <= 0x1f) || c == 0x85 || c == 0xa0;
}
static void strip(const char *s, char *out, size_t n)
{
    while (*s && ws((unsigned char)*s)) s++;
    size_t l = strlen(s);
    while (l && ws((unsigned char)s[l - 1])) l--;
    if (l >= n) l = n - 1;
    memcpy(out, s, l);
    out[l] = 0;
}
static int is_section(const char *s) { size_t l = strlen(s); return l >= 1 && s[0] == '[' && s[l - 1] == ']'; }
static int keych(char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }
static int hexch(char c) { return isxdigit((unsigned char)c); }

/* "<ws>KEY:<ws>VALUE" (VALUE hex digits with an optional H); end: the rest after VALUE.
   Returns 1 on a match. */
struct mapline { char indent[64], key[64], value[64]; const char *rest; };
static int map_line(const char *ln, struct mapline *m)
{
    const char *p = ln;
    while (*p && ws((unsigned char)*p)) p++;
    snprintf(m->indent, sizeof m->indent, "%.*s", (int)(p - ln), ln);
    const char *k = p;
    while (keych(*p)) p++;
    if (p == k || *p != ':') return 0;
    snprintf(m->key, sizeof m->key, "%.*s", (int)(p - k), k);
    p++;
    while (*p && ws((unsigned char)*p)) p++;
    const char *v = p;
    while (hexch(*p)) p++;
    if (p == v) return 0;
    if (*p == 'H') p++;
    snprintf(m->value, sizeof m->value, "%.*s", (int)(p - v), v);
    m->rest = p;
    return 1;
}
/* the value as a keycode: "60H" hex, "96" decimal; -1 if it is neither */
static int value_code(const char *v)
{
    size_t l = strlen(v);
    char *e;
    long c;
    if (l && toupper((unsigned char)v[l - 1]) == 'H') {
        char t[64];
        snprintf(t, sizeof t, "%.*s", (int)(l - 1), v);
        c = strtol(t, &e, 16);
        if (!*t || *e) return -1;
    } else {
        c = strtol(v, &e, 10);
        if (*e) return -1;
    }
    return (int)c;
}
/* the rest of a mapping line may only be white space and a "--" comment */
static int rest_ok(const char *r)
{
    while (*r && ws((unsigned char)*r)) r++;
    return !*r || (r[0] == '-' && r[1] == '-');
}
/* "<ws>[-- <ws>]KEY<ws>:" -> KEY */
static int key_of(const char *ln, char *key, size_t n)
{
    const char *p = ln;
    while (*p && ws((unsigned char)*p)) p++;
    if (p[0] == '-' && p[1] == '-') {
        p += 2;
        while (*p && ws((unsigned char)*p)) p++;
    }
    const char *k = p;
    while (keych(*p)) p++;
    if (p == k) return 0;
    snprintf(key, n, "%.*s", (int)(p - k), k);
    while (*p && ws((unsigned char)*p)) p++;
    return *p == ':';
}
/* "<ws>KEY<ws>:<ws>DIGITS" followed by a non-word character or the end -> the number */
static int key_number(const char *ln, char *key, size_t n, int *num)
{
    const char *p = ln;
    while (*p && ws((unsigned char)*p)) p++;
    const char *k = p;
    while (keych(*p)) p++;
    if (p == k) return 0;
    snprintf(key, n, "%.*s", (int)(p - k), k);
    while (*p && ws((unsigned char)*p)) p++;
    if (*p++ != ':') return 0;
    while (*p && ws((unsigned char)*p)) p++;
    const char *d = p;
    while (isdigit((unsigned char)*p)) p++;
    if (p == d || isalnum((unsigned char)*p) || *p == '_') return 0;
    *num = atoi(d);
    return 1;
}

/* ------------------------------------------------------------------ typing block */
struct station { char name[16], station[64]; };
static int st_cmp(const void *a, const void *b)
{
    return strcmp(((const struct station *)a)->name, ((const struct station *)b)->name);
}

/* the typing block of the second file: {xkb key name: station}, sorted by name, and its
   LayoutID */
static int typing_stations(const char *text, size_t len, const struct kc *codes, struct station *st, int max,
                           char *layout, size_t ln)
{
    struct lines L = {0};
    const char *nl;
    split(text, len, &L, &nl);
    int n = 0;
    char section[256] = "", s[1024];
    layout[0] = 0;
    for (int i = 0; i < L.n; i++) {
        strip(L.v[i], s, sizeof s);
        if (is_section(s)) snprintf(section, sizeof section, "%.255s", s);
        if (!strncmp(s, "LayoutID:", 9) && !strcmp(section, "[Header]")) {
            const char *p = s + 9;
            while (*p && ws((unsigned char)*p)) p++;
            size_t d = strspn(p, "0123456789");
            if (d) snprintf(layout, ln, "%.*s", (int)d, p);
        }
        struct mapline m;
        if (!strcmp(section, "[Keyboard Mapping]") && map_line(L.v[i], &m)) {
            const char *name = kc_name(codes, value_code(m.value));
            if (name && typing_block(name)) {
                int k;
                for (k = 0; k < n && strcmp(st[k].name, name); k++) { }
                if (k == n && n < max) n++;
                if (k < n) {
                    snprintf(st[k].name, sizeof st[k].name, "%s", name);
                    snprintf(st[k].station, sizeof st[k].station, "%s", m.key);
                }
            }
        }
    }
    lines_free(&L);
    qsort(st, (size_t)n, sizeof *st, st_cmp);
    return n;
}

/* ------------------------------------------------------------------ the generator */
int gvx_keyboard(const struct gvx_kbd_in *in, char **out, size_t *outlen, char *msg, size_t msglen)
{
    const int xq = in->xquartz;
    const struct kc *target = xq ? xkb_xquartz : xkb_evdev;
    const char *tname = xq ? "xquartz" : "evdev";
    const struct slot *layout = xq ? modern_xquartz : modern_evdev;
    struct station typing[128];
    char typing_layout[32] = "";
    int ntyping = 0;
    if (in->typing)
        ntyping = typing_stations(in->typing, in->typing_len, xkb_sun_type6, typing, 128, typing_layout,
                                  sizeof typing_layout);
    struct lines src = {0}, res = {0};
    const char *nl;
    split(in->src, in->src_len, &src, &nl);
    char section[256] = "", s[1024], b[1024];
    int done = 0, nmissing = 0;
    char missing[64][64];
    for (int i = 0; i < src.n; i++) {
        const char *ln = src.v[i];
        strip(ln, s, sizeof s);
        if (is_section(s)) snprintf(section, sizeof section, "%.255s", s);
        struct mapline m;
        if (!strcmp(section, "[Keyboard Mapping]") && map_line(ln, &m) && rest_ok(m.rest)) {
            int code = value_code(m.value);
            if (code < 0) {
                snprintf(msg, msglen, "%s: keycode %s is not a number", in->src_name, m.value);
                lines_free(&src); lines_free(&res);
                return -1;
            }
            const char *name = kc_name(xkb_ibm_rs6k_101, code);
            int ev = name ? target_code(target, name) : -1;
            if (name && typing_block(name) && ntyping) continue;   /* (from the typing file, below) */
            if (ev < 0) {
                putf(&res, "-- %s: (vendor keycode %d <%s> has no evdev key)", m.key, code, name ? name : "None");
                if (nmissing < 64) snprintf(missing[nmissing++], 64, "%s", m.key);
                continue;
            }
            putf(&res, "%s%s: %d\t-- <%s> (was %s)", m.indent, m.key, ev, name, m.value);
            done++;
            continue;
        }
        if (*typing_layout && !strcmp(section, "[Header]") && !strncmp(s, "LayoutID:", 9)) {
            snprintf(b, sizeof b, "LayoutID: %s", typing_layout);
            ln = b;
        }
        put(&res, -1, ln);
        if (!strcmp(s, "[Keyboard Mapping]") && ntyping)
            for (int k = 0; k < ntyping; k++) {
                int c = target_code(target, typing[k].name);
                if (c < 0) continue;
                putf(&res, "%s: %d\t-- <%s> (typing block from %s)", typing[k].station, c, typing[k].name,
                     in->typing_name);
                done++;
            }
    }
    lines_free(&src);
    /* the modern layout: its own soft keys, the controlled keys replaced */
    int ss = find(&res, 0, "[SoftKeys]"), se = find(&res, 0, "[Mouse Buttons]");
    if (ss < 0 || se < ss) {
        snprintf(msg, msglen, "%s: no [SoftKeys] before [Mouse Buttons]", in->src_name);
        lines_free(&res);
        return -1;
    }
    for (int i = ss; i < se; i++) free(res.v[i]);
    memmove(res.v + ss, res.v + se, (size_t)(res.n - se) * sizeof *res.v);
    res.n -= se - ss;
    struct lines sk = {0};
    put(&sk, -1, "[SoftKeys]");
    put(&sk, -1, "NumberOfKeys: 10");
    putf(&sk, "NumberOfUnused: %d", 12 - 10);
    for (int i = 0; softkey_triggers[i]; i++) {
        putf(&sk, "GapWidth: %d", softkey_gaps[i]);
        put(&sk, -1, "KeyWidth: 59");
        putf(&sk, "Trigger: %s", softkey_triggers[i]);
    }
    put(&sk, -1, "GapWidth: 9");
    put(&sk, -1, "");
    for (int i = 0; i < sk.n; i++) put(&res, ss + i, sk.v[i]);
    lines_free(&sk);
    int start = find(&res, 0, "[Keyboard Mapping]");
    if (start < 0) {
        snprintf(msg, msglen, "%s: no [Keyboard Mapping]", in->src_name);
        lines_free(&res);
        return -1;
    }
    /* (GlobalView stops reading [Keyboard Mapping] at a blank line) */
    int w = start + 1;
    for (int i = start + 1; i < res.n; i++) {
        char k[64];
        strip(res.v[i], s, sizeof s);
        if (!*s || (key_of(res.v[i], k, sizeof k) && controlled(k))) { free(res.v[i]); continue; }
        res.v[w++] = res.v[i];
    }
    res.n = w;
    static struct { int code; char key[64]; } owners[512];
    int nown = 0;
    for (int i = start + 1; i < res.n; i++) {
        char k[64];
        int num;
        if (key_number(res.v[i], k, sizeof k, &num) && nown < 512) {
            int j;
            for (j = 0; j < nown && owners[j].code != num; j++) { }
            if (j == nown) nown++;
            owners[j].code = num;
            snprintf(owners[j].key, sizeof owners[j].key, "%s", k);
        }
    }
    for (const struct slot *l = layout; l->key; l++) {
        int code = target_code(target, l->xkb);
        if (code < 0) {
            snprintf(msg, msglen, "%s: no keycode for modern layout slot <%s>", tname, l->xkb);
            lines_free(&res);
            return -1;
        }
        for (int j = 0; j < nown; j++)
            if (owners[j].code == code) {
                snprintf(msg, msglen, "%s: modern layout key %s conflicts with %s at keycode %d", tname, l->key,
                         owners[j].key, code);
                lines_free(&res);
                return -1;
            }
        if (nown < 512) {
            owners[nown].code = code;
            snprintf(owners[nown++].key, sizeof owners[0].key, "%s", l->key);
        }
        putf(&res, "%s: %d\t-- <%s> (modern %s layout)", l->key, code, l->xkb, tname);
    }
    done = 0;
    for (int i = start + 1; i < res.n; i++) {
        char k[64];
        int num;
        if (key_number(res.v[i], k, sizeof k, &num)) done++;
    }
    /* the output: two lines naming the source, then the lines with the source's line end */
    snprintf(b, sizeof b, "-- Generated by gvx-port's gvxctl from %s", in->src_name);
    put(&res, 0, b);
    snprintf(b, sizeof b, "-- (X keycodes ibm(rs6k-101) -> %s, via XKB key names) for %s", tname,
             xq ? "XQuartz (macOS)." : "modern X.Org servers.");
    put(&res, 1, b);
    size_t total = 0, nll = strlen(nl);
    for (int i = 0; i < res.n; i++) total += strlen(res.v[i]) + nll;
    char *o = malloc(total + 1);
    if (!o) abort();
    size_t p = 0;
    for (int i = 0; i < res.n; i++) {
        if (i) { memcpy(o + p, nl, nll); p += nll; }
        size_t l = strlen(res.v[i]);
        memcpy(o + p, res.v[i], l);
        p += l;
    }
    o[p] = 0;
    lines_free(&res);
    *out = o;
    *outlen = p;
    int left = 0;
    char ml[512] = "";
    size_t mo = 0;
    for (int i = 0; i < nmissing; i++)
        if (!in_layout(layout, missing[i])) {
            left++;
            mo += (size_t)snprintf(ml + mo, mo < sizeof ml ? sizeof ml - mo : 0, "%s%s", mo ? " " : "", missing[i]);
            if (mo >= sizeof ml) mo = sizeof ml - 1;
        }
    snprintf(msg, msglen, "%d keys mapped, %d without a target key: %s", done, left, ml);
    return 0;
}
