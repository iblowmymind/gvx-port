/* config.c - config/gvx-port.toml (see gvxctl.h).  The keys of the reorganization plan's
 * section 7.1 that gvxctl uses so far. */
#include "gvxctl.h"
#include <ctype.h>
#include <stddef.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char gvx_cfg_default_text[] =
    "# gvx-port.toml - the settings of this GlobalView install (read by gvxctl at each start)\n"
    "\n"
    "[session]\n"
    "sds = false                # Shared Document Services (Clearinghouse, File Service ...)\n"
    "standalone = false         # no XNS network (boot switch U)\n"
    "vps = 1                    # PCR virtual processors\n"
    "\n"
    "[display]\n"
    "display = \"\"               # default: $DISPLAY\n"
    "mode = \"auto\"              # auto: x8proxy unless the display is an 8-bit Sun screen; no\n"
    "\n"
    "[network]\n"
    "backend = \"pcap\"           # pcap | nethub | local (between the installs on this computer)\n"
    "\n"
    "[nethub]\n"
    "host = \"localhost\"\n"
    "port = 3333\n"
    "max_frame = 1024           # dodo-compatible default; up to 1514 for hubs that forward full frames\n"
    "\n"
    "[pcap]\n"
    "interface = \"\"\n"
    "\n"
    "[xns]\n"
    "domain = \"Home\"\n"
    "organization = \"Xerox\"\n"
    "router = true\n"
    "\n"
    "[debug]\n"
    "trace = \"\"                 # runtime tracing (calls,syscalls,signals,mmap,thunks,files,windows)\n";

enum kind { K_BOOL, K_INT, K_STR };
struct key { const char *sect, *name; enum kind kind; size_t off, size; };
#define S(f) offsetof(struct gvx_cfg, f), sizeof(((struct gvx_cfg *)0)->f)
static const struct key keys[] = {
    {"session", "sds", K_BOOL, S(sds)},
    {"session", "standalone", K_BOOL, S(standalone)},
    {"session", "vps", K_INT, S(vps)},
    {"display", "display", K_STR, S(display)},
    {"display", "mode", K_STR, S(display_mode)},
    {"network", "backend", K_STR, S(backend)},
    {"nethub", "host", K_STR, S(nethub_host)},
    {"nethub", "port", K_INT, S(nethub_port)},
    {"nethub", "max_frame", K_INT, S(nethub_max_frame)},
    {"pcap", "interface", K_STR, S(pcap_interface)},
    {"xns", "domain", K_STR, S(domain)},
    {"xns", "organization", K_STR, S(organization)},
    {"xns", "router", K_BOOL, S(router)},
    {"debug", "trace", K_STR, S(trace)},
};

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
    snprintf(c->display_mode, sizeof c->display_mode, "auto");
    snprintf(c->backend, sizeof c->backend, "pcap");
    snprintf(c->nethub_host, sizeof c->nethub_host, "localhost");
    c->nethub_port = 3333;
    c->nethub_max_frame = 1024;
    snprintf(c->domain, sizeof c->domain, "Home");
    snprintf(c->organization, sizeof c->organization, "Xerox");
    c->router = 1;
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
    char line[1024], sect[64] = "";
    int ln = 0, rc = 0;
    while (rc == 0 && fgets(line, sizeof line, f)) {
        ln++;
        /* a comment: # outside a string */
        int q = 0;
        for (char *s = line; *s; s++) {
            if (*s == '"') q = !q;
            else if (*s == '#' && !q) { *s = 0; break; }
        }
        char *s = trim(line);
        if (!*s) continue;
        if (*s == '[') {
            char *e = strchr(s, ']');
            if (!e || e[1]) { snprintf(err, errlen, "%s:%d: bad section header", path, ln); rc = -1; break; }
            *e = 0;
            snprintf(sect, sizeof sect, "%s", trim(s + 1));
            int known = 0;
            for (size_t i = 0; i < sizeof keys / sizeof *keys; i++) if (!strcmp(keys[i].sect, sect)) known = 1;
            if (!known) { snprintf(err, errlen, "%s:%d: unknown section [%s]", path, ln, sect); rc = -1; }
            continue;
        }
        char *eq = strchr(s, '=');
        if (!eq) { snprintf(err, errlen, "%s:%d: expected key = value", path, ln); rc = -1; break; }
        *eq = 0;
        char *k = trim(s), *v = trim(eq + 1);
        const struct key *kd = NULL;
        for (size_t i = 0; i < sizeof keys / sizeof *keys; i++)
            if (!strcmp(keys[i].sect, sect) && !strcmp(keys[i].name, k)) kd = &keys[i];
        if (!kd) { snprintf(err, errlen, "%s:%d: unknown key %s%s%s", path, ln, sect, *sect ? "." : "", k); rc = -1; break; }
        char *dst = (char *)c + kd->off;
        size_t vl = strlen(v);
        switch (kd->kind) {
        case K_BOOL:
            if (!strcmp(v, "true")) *(int *)dst = 1;
            else if (!strcmp(v, "false")) *(int *)dst = 0;
            else { snprintf(err, errlen, "%s:%d: %s: expected true or false", path, ln, k); rc = -1; }
            break;
        case K_INT: {
            char *end;
            long n = strtol(v, &end, 10);
            if (!*v || *end) { snprintf(err, errlen, "%s:%d: %s: expected a number", path, ln, k); rc = -1; }
            else *(int *)dst = (int)n;
            break;
        }
        case K_STR:
            if (vl < 2 || v[0] != '"' || v[vl - 1] != '"' || vl - 2 >= kd->size) {
                snprintf(err, errlen, "%s:%d: %s: expected a \"string\"%s", path, ln, k, vl - 2 >= kd->size ? " (too long)" : "");
                rc = -1;
            } else
                snprintf(dst, kd->size, "%.*s", (int)(vl - 2), v + 1);
            break;
        }
    }
    fclose(f);
    if (rc == 0 && strcmp(c->backend, "local") && strcmp(c->backend, "nethub") && strcmp(c->backend, "pcap")) {
        snprintf(err, errlen, "%s: network.backend: local, nethub or pcap", path);
        rc = -1;
    }
    if (rc == 0 && (c->nethub_max_frame < 64 || c->nethub_max_frame > 1514)) {
        snprintf(err, errlen, "%s: nethub.max_frame: 64 to 1514", path);
        rc = -1;
    }
    if (rc == 0 && (c->vps < 1 || c->vps > 64)) {
        snprintf(err, errlen, "%s: session.vps: 1 to 64", path);
        rc = -1;
    }
    return rc;
}
