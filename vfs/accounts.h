/*
 * accounts.h - GlobalView's account database (/etc/passwd, /etc/group).
 *
 * The same in every process of a session: a fixed Solaris 2.6 / GlobalView set (root, the
 * system accounts, xwssysu/xwssysg: the XWS special user and group gvx.initiator requires,
 * xnsadm: the File Service's administrator, /etc/perms/bs5800) plus the invoking host user
 * and primary group.  The host's own databases are not consulted (macOS keeps its accounts
 * in Open Directory; a Linux host has no xwssysu).  The host user's entries replace fixed
 * ones with the same name or number (macOS: staff = 20).  gvxctl writes them into the
 * session's generated layer; the runtime answers getpwnam() and friends from them.
 */
#ifndef GVX_ACCOUNTS_H
#define GVX_ACCOUNTS_H
#include <stddef.h>
#include <sys/types.h>

/* the file content (group = 0: passwd, 1: group) for host user uid/gid with home
   directory home (NULL: from the host's database or $HOME); returns 0 or -1 (too long) */
int gvx_accounts(int group, uid_t uid, gid_t gid, const char *home, char *out, size_t n);
#endif
