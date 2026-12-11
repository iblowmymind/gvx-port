/* gvsh.c - the guest's shell and commands (see gvsh.h): one program, the command chosen by
 * the base name it is called by (argv[0]; the session's exec dispatch passes the name of
 * the guest path that was run, such as /bin/sh or /usr/bin/ls).  "gvsh NAME ARGS..." runs
 * the command NAME; plain "gvsh ARGS..." is the shell. */
#define GVX_REDIRECT_IMPL 1
#include "gvsh.h"
#include "redirect.h"
#include "layout.h"
#include "pidreg.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int gvsh_dash_main(int argc, char **argv);
int gvsh_toybox_main(int argc, char **argv);

/* toybox's commands in this build (gvsh/toybox-gen/mini.config) */
static const char *const toybox_names[] = {
    "[", "awk", "basename", "cat", "chgrp", "chmod", "chown", "cmp", "cp", "cut", "date", "dirname", "egrep", "env",
    "expr", "false", "fgrep", "file", "find", "grep", "head", "id", "kill", "ln", "ls", "mkdir", "mv", "printf",
    "pwd", "rm", "rmdir", "sed", "sleep", "sort", "tail", "tee", "test", "touch", "tr", "true", "tty", "uniq", "wc",
    "whoami", "xargs", NULL,
};
/* other names of the same commands on Solaris */
static const struct { const char *alias, *name; } aliases[] = {
    {"nawk", "awk"}, {"oawk", "awk"}, {"jsh", "sh"}, {"ksh", "sh"},
};

static int listed(const char *const *l, const char *n)
{
    for (int i = 0; l[i]; i++) if (!strcmp(l[i], n)) return 1;
    return 0;
}

int gvsh_toybox(int argc, char **argv)
{
    return gvsh_toybox_main(argc, argv);
}

static void usage(void)
{
    fprintf(stderr, "usage: gvsh [sh arguments]   (the shell)\n       gvsh COMMAND [arguments]\n       gvsh --list\ncommands: sh");
    for (int i = 0; toybox_names[i]; i++) fprintf(stderr, " %s", toybox_names[i]);
    for (int i = 0; gvsh_solaris_names[i]; i++) if (!listed(toybox_names, gvsh_solaris_names[i])) fprintf(stderr, " %s", gvsh_solaris_names[i]);
    fprintf(stderr, "\n");
}

static void unregister(void)
{
    struct gvx_layout L;
    char d[VFS_PATH_MAX];
    if (gvx_layout_from_env(&L) == 1) gvx_pid_unregister(gvx_layout_path(&L, L.run, "pids", d, sizeof d), getpid());
}

int main(int argc, char **argv)
{
    if (argc < 1 || !argv[0]) return 127;
    const char *b = strrchr(argv[0], '/');
    char name[64];
    snprintf(name, sizeof name, "%s", b ? b + 1 : argv[0]);
    if (name[0] == '-') memmove(name, name + 1, strlen(name));   /* (a login shell's "-sh") */
    if (!strcmp(name, "gvsh")) {
        if (argc > 1 && !strcmp(argv[1], "--help")) {
            usage();
            return 0;
        }
        if (argc > 1 && !strcmp(argv[1], "--list")) {
            /* every name gvsh answers to, one a line (build.sh links them) */
            printf("sh\n");
            for (unsigned i = 0; i < sizeof aliases / sizeof *aliases; i++) printf("%s\n", aliases[i].alias);
            for (int i = 0; toybox_names[i]; i++) printf("%s\n", toybox_names[i]);
            for (int i = 0; gvsh_solaris_names[i]; i++) if (!listed(toybox_names, gvsh_solaris_names[i])) printf("%s\n", gvsh_solaris_names[i]);
            return 0;
        }
        if (argc > 1 && argv[1][0] != '-' && strchr(argv[1], '/') == NULL) {
            argc--, argv++;
            snprintf(name, sizeof name, "%s", argv[0]);
        } else
            snprintf(name, sizeof name, "sh");
    }
    for (unsigned i = 0; i < sizeof aliases / sizeof *aliases; i++)
        if (!strcmp(name, aliases[i].alias)) snprintf(name, sizeof name, "%s", aliases[i].name);
    if (gvx_r_active()) atexit(unregister);
    if (!strcmp(name, "sh")) {
        if (!strcmp(argv[0], "gvsh") || (b && !strcmp(b + 1, "gvsh"))) argv[0] = "sh";
        return gvsh_dash_main(argc, argv);
    }
    int rc = gvsh_solaris(name, argc, argv);
    if (rc >= 0) return rc;
    if (listed(toybox_names, name)) {
        char *a0 = argv[0];
        argv[0] = name;     /* (toybox finds its command by this name) */
        (void)a0;
        return gvsh_toybox(argc, argv);
    }
    fprintf(stderr, "gvsh: %s: not a command of the guest's shell\n", name);
    usage();
    return 127;
}
