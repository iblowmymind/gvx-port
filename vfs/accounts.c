/* accounts.c - GlobalView's account database (accounts.h) */
#include "accounts.h"
#include <grp.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const fixed_passwd[] = {
    "root:x:0:1:Super-User:/:/sbin/sh",
    "daemon:x:1:1::/:",
    "bin:x:2:2::/usr/bin:",
    "sys:x:3:3::/:",
    "adm:x:4:4:Admin:/var/adm:",
    "lp:x:71:8:Line Printer Admin:/usr/spool/lp:",
    "uucp:x:5:5:uucp Admin:/usr/lib/uucp:",
    "nuucp:x:9:9:uucp Admin:/var/spool/uucppublic:/usr/lib/uucp/uucico",
    "listen:x:37:4:Network Admin:/usr/net/nls:",
    "nobody:x:60001:60001:Nobody:/:",
    "noaccess:x:60002:60002:No Access User:/:",
    "nobody4:x:65534:65534:SunOS 4.x Nobody:/:",
    "xwssysu:x:26784:26784:GVX_User:/tmp:/bin/csh",
    "xnsadm:x:580:580:XNS File Service administrator:/scsx/bs5800:/bin/csh",   /* SDS File Service */
};
static const char *const fixed_group[] = {
    "root::0:root", "other::1:", "bin::2:root,bin,daemon", "sys::3:root,bin,sys,adm",
    "adm::4:root,adm,daemon", "uucp::5:root,uucp", "mail::6:root", "tty::7:root,tty,adm",
    "lp::8:root,lp,adm", "nuucp::9:root,nuucp", "staff::10:", "daemon::12:root,daemon",
    "sysadmin::14:", "nobody::60001:", "noaccess::60002:", "nogroup::65534:", "xwssysg::26784:", "xnsadm::580:xnsadm",
};

static int field_eq(const char *line, int idx, const char *v)
{
    for (int i = 0; i < idx && line; i++) { line = strchr(line, ':'); if (line) line++; }
    if (!line) return 0;
    size_t l = strcspn(line, ":");
    return strlen(v) == l && !strncmp(line, v, l);
}

int gvx_accounts(int group, uid_t uid, gid_t gid, const char *home, char *out, size_t n)
{
    char uname[64], gname[64], us[16], gs[16], hd[512];
    struct passwd *pw = getpwuid(uid);
    struct group *gr = getgrgid(gid);
    snprintf(uname, sizeof uname, "%s", pw && pw->pw_name && *pw->pw_name ? pw->pw_name : "user");
    snprintf(gname, sizeof gname, "%s", gr && gr->gr_name && *gr->gr_name ? gr->gr_name : "users");
    if (uid != 0 && !strcmp(uname, "root")) snprintf(uname, sizeof uname, "user%u", (unsigned)uid);
    if (!home || !*home) {
        const char *h = getenv("HOME");
        home = h && *h ? h : pw && pw->pw_dir ? pw->pw_dir : "/tmp";
    }
    snprintf(hd, sizeof hd, "%s", home);
    snprintf(us, sizeof us, "%u", (unsigned)uid);
    snprintf(gs, sizeof gs, "%u", (unsigned)gid);
    size_t o = 0;
    int w;
    if (!group) {
        for (unsigned i = 0; i < sizeof fixed_passwd / sizeof *fixed_passwd; i++) {
            const char *l = fixed_passwd[i];
            if (field_eq(l, 0, uname) || field_eq(l, 2, us)) continue;
            w = snprintf(out + o, n - o, "%s\n", l);
            if (w < 0 || (size_t)w >= n - o) return -1;
            o += (size_t)w;
        }
        w = snprintf(out + o, n - o, "%s:x:%s:%s:GlobalView user:%s:/bin/csh\n", uname, us, gs, hd);
    } else {
        for (unsigned i = 0; i < sizeof fixed_group / sizeof *fixed_group; i++) {
            const char *l = fixed_group[i];
            if (field_eq(l, 0, gname) || field_eq(l, 2, gs)) continue;
            w = snprintf(out + o, n - o, "%s\n", l);
            if (w < 0 || (size_t)w >= n - o) return -1;
            o += (size_t)w;
        }
        w = snprintf(out + o, n - o, "%s::%s:%s\n", gname, gs, uname);
    }
    return w < 0 || (size_t)w >= n - o ? -1 : 0;
}
