# fopen/popen and fclose/pclose chosen as function pointers are the host's: call them by name
# (vfs/redirect.h; a pipe runs the guest's /bin/sh)
s/(file_or_pipe ? fopen : popen)(fn, mode)/(file_or_pipe ? fopen(fn, mode) : popen(fn, mode))/
s/(p->file_or_pipe ? fclose : pclose)(p->fp)/(p->file_or_pipe ? fclose(p->fp) : pclose(p->fp))/
