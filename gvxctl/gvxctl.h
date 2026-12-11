/* gvxctl.h - the install's configuration (config/gvx-port.toml) as gvxctl reads it. */
#ifndef GVX_GVXCTL_H
#define GVX_GVXCTL_H
#include <stddef.h>

struct gvx_cfg {
    /* [session] */
    int sds, standalone, vps;
    /* [display] */
    char display[256], display_mode[16];
    /* [network], [nethub], [pcap] */
    char backend[16], nethub_host[256], pcap_interface[64];
    int nethub_port, nethub_max_frame;
    /* [xns] */
    char domain[64], organization[64];
    int router;
    /* [debug] */
    char trace[256];
};

/* Defaults, then the file (a missing file: the defaults).  The file is a subset of TOML:
   [section] headers, key = value with "strings", true/false and integers, # comments.
   Unknown sections and keys are errors.  Returns 0, or -1 with a message in err. */
int gvx_cfg_load(struct gvx_cfg *c, const char *path, char *err, size_t errlen);
/* the text of a configuration file with the defaults and comments */
extern const char gvx_cfg_default_text[];
#endif
