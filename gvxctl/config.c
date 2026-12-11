/* config.c - config/gvx-port.toml (see gvxctl.h): the install's settings, read by gvxctl at
 * each start.  The first install writes gvx_cfg_default_text; it is never overwritten. */
#include "gvxctl.h"
#include <ctype.h>
#include <stddef.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char gvx_cfg_default_text[] =
    "# gvx-port.toml - the settings of this GlobalView install (read by gvxctl at each start;\n"
    "# gvxctl config check tests a change, gvxctl config show prints what is in effect)\n"
    "\n"
    "[session]\n"
    "sds = false                # Shared Document Services (Clearinghouse, File Service ...)\n"
    "standalone = false         # no XNS network (boot switch U)\n"
    "switches = \"\"              # GlobalView boot switches for every start (e.g. \"N\")\n"
    "keyboard = \"auto\"          # auto: from the X server; or a keyboard file of bwsdata\n"
    "timezone = \"auto\"          # auto: the computer's; or a zone name such as \"Europe/Berlin\"\n"
    "vps = 1                    # PCR virtual processors\n"
    "\n"
    "[display]\n"
    "display = \"\"               # default: $DISPLAY\n"
    "mode = \"auto\"              # auto: x8proxy unless the display is an 8-bit Sun screen; no\n"
    "geometry = \"\"              # the GlobalView window, WIDTHxHEIGHT (default: the screen's)\n"
    "\n"
    "[network]\n"
    "backend = \"nethub\"         # nethub (the installs on this computer, and others' hubs) | pcap\n"
    "\n"
    "[nethub]\n"
    "host = \"localhost\"\n"
    "port = 3333\n"
    "server = \"on\"              # off: client only\n"
    "listen = \"127.0.0.1\"\n"
    "max_frame = 1024           # dodo-compatible default; up to 1514 for hubs that forward full frames\n"
    "\n"
    "[pcap]\n"
    "interface = \"\"\n"
    "\n"
    "[xns]\n"
    "domain = \"Home\"\n"
    "organization = \"Xerox\"\n"
    "router = true\n"
    "host_id = \"auto\"           # auto: made once and kept in data/port-services/xns-hostid\n"
    "\n"
    "[printing]\n"
    "action = \"auto\"            # auto (macOS: dialog, Linux: open) | dialog | open | save | lp\n"
    "printer = \"\"               # a host printer for lp and UNIX Printing (default: the host's default)\n"
    "paper = \"auto\"             # UNIX Printing's PDFs: auto (letter) | letter | a4\n"
    "\n"
    "[vfs]\n"
    "host_paths = []            # host directories GlobalView may see, besides $HOME\n"
    "casefold = \"auto\"          # auto | on | off: the data/ file system ignores letter case\n"
    "\n"
    "[debug]\n"
    "trace = \"\"                 # runtime tracing (calls,syscalls,signals,mmap,thunks,files,windows)\n";

enum kind { K_BOOL, K_INT, K_STR, K_LIST };
struct key {
    const char *sect, *name;
    enum kind kind;
    size_t off, size;
    const char *choices;    /* K_STR: the allowed values, "|"-separated (NULL: any) */
    int lo, hi;             /* K_INT: the range */
};
#define F(f) offsetof(struct gvx_cfg, f), sizeof(((struct gvx_cfg *)0)->f)
static const struct key keys[] = {
    {"session", "sds", K_BOOL, F(sds), NULL, 0, 0},
    {"session", "standalone", K_BOOL, F(standalone), NULL, 0, 0},
    {"session", "switches", K_STR, F(switches), NULL, 0, 0},
    {"session", "keyboard", K_STR, F(keyboard), NULL, 0, 0},
    {"session", "timezone", K_STR, F(timezone), NULL, 0, 0},
    {"session", "vps", K_INT, F(vps), NULL, 1, 64},
    {"display", "display", K_STR, F(display), NULL, 0, 0},
    {"display", "mode", K_STR, F(display_mode), "auto|no", 0, 0},
    {"display", "geometry", K_STR, F(geometry), NULL, 0, 0},
    {"network", "backend", K_STR, F(backend), "nethub|pcap", 0, 0},
    {"nethub", "host", K_STR, F(nethub_host), NULL, 0, 0},
    {"nethub", "port", K_INT, F(nethub_port), NULL, 1, 65535},
    {"nethub", "server", K_STR, F(nethub_server), "on|off", 0, 0},
    {"nethub", "listen", K_STR, F(nethub_listen), NULL, 0, 0},
    {"nethub", "max_frame", K_INT, F(nethub_max_frame), NULL, 64, 1514},
    {"pcap", "interface", K_STR, F(pcap_interface), NULL, 0, 0},
    {"xns", "domain", K_STR, F(domain), NULL, 0, 0},
    {"xns", "organization", K_STR, F(organization), NULL, 0, 0},
    {"xns", "router", K_BOOL, F(router), NULL, 0, 0},
    {"xns", "host_id", K_STR, F(host_id), NULL, 0, 0},
    {"printing", "action", K_STR, F(print_action), "auto|dialog|open|save|lp", 0, 0},
    {"printing", "printer", K_STR, F(printer), NULL, 0, 0},
    {"printing", "paper", K_STR, F(paper), "auto|letter|a4", 0, 0},
    {"vfs", "host_paths", K_LIST, F(host_paths), NULL, 0, 0},
    {"vfs", "casefold", K_STR, F(casefold), "auto|on|off", 0, 0},
    {"debug", "trace", K_STR, F(trace), NULL, 0, 0},
};
#define NKEYS (sizeof keys / sizeof *keys)

static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

static void defaults(struct gvx_cfg *c)
{
    memset(c, 0, sizeof *c);
    c->vps = 1;
    snprintf(c->keyboard, sizeof c->keyboard, "auto");
    snprintf(c->timezone, sizeof c->timezone, "auto");
    snprintf(c->display_mode, sizeof c->display_mode, "auto");
    snprintf(c->backend, sizeof c->backend, "nethub");
    snprintf(c->nethub_host, sizeof c->nethub_host, "localhost");
    c->nethub_port = 3333;
    snprintf(c->nethub_server, sizeof c->nethub_server, "on");
    snprintf(c->nethub_listen, sizeof c->nethub_listen, "127.0.0.1");
    c->nethub_max_frame = 1024;
    snprintf(c->domain, sizeof c->domain, "Home");
    snprintf(c->organization, sizeof c->organization, "Xerox");
    c->router = 1;
    snprintf(c->host_id, sizeof c->host_id, "auto");
    snprintf(c->print_action, sizeof c->print_action, "auto");
    snprintf(c->paper, sizeof c->paper, "auto");
    snprintf(c->casefold, sizeof c->casefold, "auto");
}

/* a "string" at *s (escapes: \" and \\ only); its text into out; *s moves past it.
   Returns 0, -1 (not a string), -2 (too long). */
static int string(char **s, char *out, size_t n)
{
    char *p = *s;
    if (*p != '"') return -1;
    size_t k = 0;
    for (p++; *p && *p != '"'; p++) {
        if (*p == '\\' && (p[1] == '"' || p[1] == '\\')) p++;
        if (k + 1 >= n) return -2;
        out[k++] = *p;
    }
    if (*p != '"') return -1;
    out[k] = 0;
    *s = p + 1;
    return 0;
}

static int in_choices(const char *v, const char *choices)
{
    size_t n = strlen(v);
    for (const char *c = choices; *c;) {
        const char *e = strchr(c, '|');
        size_t l = e ? (size_t)(e - c) : strlen(c);
        if (l == n && !strncmp(c, v, n)) return 1;
        if (!e) break;
        c = e + 1;
    }
    return 0;
}

static int set(struct gvx_cfg *c, const struct key *kd, char *v, char *err, size_t errlen, const char *where)
{
    char *dst = (char *)c + kd->off;
    switch (kd->kind) {
    case K_BOOL:
        if (!strcmp(v, "true")) *(int *)dst = 1;
        else if (!strcmp(v, "false")) *(int *)dst = 0;
        else { snprintf(err, errlen, "%s: %s.%s: expected true or false", where, kd->sect, kd->name); return -1; }
        return 0;
    case K_INT: {
        char *end;
        long n = strtol(v, &end, 10);
        if (!*v || *end) { snprintf(err, errlen, "%s: %s.%s: expected a number", where, kd->sect, kd->name); return -1; }
        if (n < kd->lo || n > kd->hi) {
            snprintf(err, errlen, "%s: %s.%s: %d to %d", where, kd->sect, kd->name, kd->lo, kd->hi);
            return -1;
        }
        *(int *)dst = (int)n;
        return 0;
    }
    case K_STR: {
        int r = string(&v, dst, kd->size);
        if (r == 0 && *trim(v)) r = -1;
        if (r < 0) {
            snprintf(err, errlen, "%s: %s.%s: expected a \"string\"%s", where, kd->sect, kd->name, r == -2 ? " (too long)" : "");
            return -1;
        }
        if (kd->choices && !in_choices(dst, kd->choices)) {
            snprintf(err, errlen, "%s: %s.%s: one of %s", where, kd->sect, kd->name, kd->choices);
            return -1;
        }
        return 0;
    }
    case K_LIST: {   /* [vfs] host_paths, the only list */
        if (*v != '[') { snprintf(err, errlen, "%s: %s.%s: expected [\"string\", ...]", where, kd->sect, kd->name); return -1; }
        c->nhost_paths = 0;
        v = trim(v + 1);
        while (*v != ']') {
            if (c->nhost_paths == GVX_CFG_MAX_PATHS) {
                snprintf(err, errlen, "%s: %s.%s: at most %d entries", where, kd->sect, kd->name, GVX_CFG_MAX_PATHS);
                return -1;
            }
            if (string(&v, c->host_paths[c->nhost_paths], sizeof c->host_paths[0]) < 0) {
                snprintf(err, errlen, "%s: %s.%s: expected [\"string\", ...]", where, kd->sect, kd->name);
                return -1;
            }
            c->nhost_paths++;
            v = trim(v);
            if (*v == ',') v = trim(v + 1);
            else if (*v != ']') {
                snprintf(err, errlen, "%s: %s.%s: expected , or ]", where, kd->sect, kd->name);
                return -1;
            }
        }
        if (*trim(v + 1)) { snprintf(err, errlen, "%s: %s.%s: text after ]", where, kd->sect, kd->name); return -1; }
        return 0;
    }
    }
    return -1;
}

/* the checks across keys and of formats */
static int check(const struct gvx_cfg *c, const char *path, char *err, size_t errlen)
{
    if (strcmp(c->host_id, "auto")) {
        char *e;
        unsigned long h = strtoul(c->host_id, &e, 16);
        if (!*c->host_id || *e || !h || h > 0xffffff) {
            snprintf(err, errlen, "%s: xns.host_id: \"auto\" or 1 to 6 hexadecimal digits", path);
            return -1;
        }
    }
    if (*c->geometry) {
        unsigned w, h;
        char x;
        if (sscanf(c->geometry, "%ux%u%c", &w, &h, &x) != 2 || w < 640 || h < 480) {
            snprintf(err, errlen, "%s: display.geometry: WIDTHxHEIGHT, at least 640x480", path);
            return -1;
        }
    }
    for (const char *s = c->switches; *s; s++)
        if (!isgraph((unsigned char)*s) || *s == '-') {
            snprintf(err, errlen, "%s: session.switches: switch characters only (no spaces, no -)", path);
            return -1;
        }
    if (!*c->keyboard || strchr(c->keyboard, '/')) {
        snprintf(err, errlen, "%s: session.keyboard: \"auto\" or a file name", path);
        return -1;
    }
    if (!*c->timezone || c->timezone[0] == '/' || strstr(c->timezone, "..")) {
        snprintf(err, errlen, "%s: session.timezone: \"auto\" or a zone name", path);
        return -1;
    }
    for (int i = 0; i < c->nhost_paths; i++)
        if (c->host_paths[i][0] != '/') {
            snprintf(err, errlen, "%s: vfs.host_paths: \"%s\" is not an absolute path", path, c->host_paths[i]);
            return -1;
        }
    return 0;
}

int gvx_cfg_load(struct gvx_cfg *c, const char *path, char *err, size_t errlen)
{
    defaults(c);
    FILE *f = fopen(path, "r");
    if (!f) {
        if (errno == ENOENT) return 0;
        snprintf(err, errlen, "%s: %s", path, strerror(errno));
        return -1;
    }
    char line[4096], sect[64] = "", where[600];
    int ln = 0, rc = 0;
    while (rc == 0 && fgets(line, sizeof line, f)) {
        ln++;
        snprintf(where, sizeof where, "%s:%d", path, ln);
        /* a comment: # outside a string */
        int q = 0;
        for (char *s = line; *s; s++) {
            if (*s == '\\' && q && s[1]) s++;
            else if (*s == '"') q = !q;
            else if (*s == '#' && !q) { *s = 0; break; }
        }
        char *s = trim(line);
        if (!*s) continue;
        if (*s == '[') {
            char *e = strchr(s, ']');
            if (!e || e[1]) { snprintf(err, errlen, "%s: bad section header", where); rc = -1; break; }
            *e = 0;
            snprintf(sect, sizeof sect, "%s", trim(s + 1));
            int known = 0;
            for (size_t i = 0; i < NKEYS; i++) if (!strcmp(keys[i].sect, sect)) known = 1;
            if (!known) { snprintf(err, errlen, "%s: unknown section [%s]", where, sect); rc = -1; }
            continue;
        }
        char *eq = strchr(s, '=');
        if (!eq) { snprintf(err, errlen, "%s: expected key = value", where); rc = -1; break; }
        *eq = 0;
        char *k = trim(s), *v = trim(eq + 1);
        const struct key *kd = NULL;
        for (size_t i = 0; i < NKEYS; i++)
            if (!strcmp(keys[i].sect, sect) && !strcmp(keys[i].name, k)) kd = &keys[i];
        if (!kd) { snprintf(err, errlen, "%s: unknown key %s%s%s", where, sect, *sect ? "." : "", k); rc = -1; break; }
        rc = set(c, kd, v, err, errlen, where);
    }
    fclose(f);
    if (rc == 0) rc = check(c, path, err, errlen);
    return rc;
}

static void put_string(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') fputc('\\', f);
        fputc(*s, f);
    }
    fputc('"', f);
}

void gvx_cfg_print(const struct gvx_cfg *c, FILE *f)
{
    const char *sect = "";
    for (size_t i = 0; i < NKEYS; i++) {
        const struct key *kd = &keys[i];
        if (strcmp(sect, kd->sect)) fprintf(f, "%s[%s]\n", i ? "\n" : "", sect = kd->sect);
        const char *v = (const char *)c + kd->off;
        fprintf(f, "%s = ", kd->name);
        switch (kd->kind) {
        case K_BOOL: fputs(*(const int *)v ? "true" : "false", f); break;
        case K_INT: fprintf(f, "%d", *(const int *)v); break;
        case K_STR: put_string(f, v); break;
        case K_LIST:
            fputc('[', f);
            for (int j = 0; j < c->nhost_paths; j++) {
                if (j) fputs(", ", f);
                put_string(f, c->host_paths[j]);
            }
            fputc(']', f);
            break;
        }
        fputc('\n', f);
    }
}
