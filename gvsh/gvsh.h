/* gvsh.h - the guest's shell and commands, one program (the reorganization plan, section 8):
 * dash as sh, toybox's commands, and the Solaris commands of solaris.c, chosen by the name
 * the program is called by. */
#ifndef GVX_GVSH_H
#define GVX_GVSH_H
/* the Solaris commands: the exit status, or -1 if name is not one of them */
int gvsh_solaris(const char *name, int argc, char **argv);
extern const char *const gvsh_solaris_names[];
/* toybox's command argv[0] (its basename) */
int gvsh_toybox(int argc, char **argv);
#endif
