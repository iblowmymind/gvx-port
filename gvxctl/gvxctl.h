/* gvxctl.h - the install's configuration (config/gvx-port.toml) as gvxctl reads it, and the
   generators and commands of gvxctl that have unit tests of their own. */
#ifndef GVX_GVXCTL_H
#define GVX_GVXCTL_H
#include <stddef.h>
#include <stdio.h>

#define GVX_CFG_MAX_PATHS 8

struct gvx_cfg {
    /* [session] */
    int sds, standalone, vps;
    char switches[64], keyboard[64], timezone[64];
    /* [display] */
    char display[256], display_mode[16], geometry[32];
    /* [network], [nethub], [pcap] */
    char backend[16], nethub_host[256], nethub_server[8], nethub_listen[64], pcap_interface[64];
    int nethub_port, nethub_max_frame;
    /* [xns] */
    char domain[64], organization[64], host_id[16];
    int router;
    /* [printing] */
    char print_action[16], printer[128], paper[16];
    /* [vfs] */
    char host_paths[GVX_CFG_MAX_PATHS][256];
    int nhost_paths;
    char casefold[8];
    /* [debug] */
    char trace[256];
};

/* Defaults, then the file (a missing file: the defaults).  The file is a subset of TOML:
   [section] headers, key = value with "strings", true/false, integers and one-line arrays
   of strings, # comments.  Unknown sections and keys, and values out of range, are
   errors.  Returns 0, or -1 with a message in err. */
int gvx_cfg_load(struct gvx_cfg *c, const char *path, char *err, size_t errlen);
/* the effective settings as TOML (every key, defaults included) */
void gvx_cfg_print(const struct gvx_cfg *c, FILE *f);
/* the text of a configuration file with the defaults and comments */
extern const char gvx_cfg_default_text[];

/* keyboard.c: a keyboard description for X.Org (evdev) or XQuartz from GlobalView's IBM
   PC-101 description (src) with the typing block and layout of the Sun Type 5 one
   (typing, may be NULL).  *out is malloc'ed (*outlen bytes, NUL-terminated); msg gets a
   summary, or the error.  Returns 0 or -1. */
struct gvx_kbd_in {
    const char *src, *src_name;
    size_t src_len;
    const char *typing, *typing_name;
    size_t typing_len;
    int xquartz;
};
int gvx_keyboard(const struct gvx_kbd_in *in, char **out, size_t *outlen, char *msg, size_t msglen);
#endif
