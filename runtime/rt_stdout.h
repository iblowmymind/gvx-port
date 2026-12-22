/* rt_stdout.h - when what a guest program prints leaves the process.
 *
 * Solaris stdio keeps the output to a stdout that is a pipe until the buffer is full,
 * fflush() or exit(), and programs depend on it: Mastersoft's WFWAutoRec prints two lines
 * for its developers and write(2)s its answer, a four-byte number, to descriptor 1.
 * GlobalView reads the first four bytes of the pipe as that number; with the text in front
 * of it, it raised BoundsFault for every file it tried to recognize.  Output to anything
 * else (a terminal, a log file) is written at once, so that nothing is lost with a program
 * that is killed.  The descriptor is looked at every time: a daemon may replace it.
 */
#ifndef GVX_RT_STDOUT_H
#define GVX_RT_STDOUT_H
#include <stdio.h>
#include <sys/stat.h>

static inline void rt_out_flush(FILE *f)
{
    struct stat st;
    if (f == stdout && !fstat(fileno(f), &st) && (S_ISFIFO(st.st_mode) || S_ISSOCK(st.st_mode))) return;
    fflush(f);
}
#endif
