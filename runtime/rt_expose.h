/* rt_expose.h - which Expose events GlobalView's two readers have both seen.
 *
 * Every X event reaches two threads of GlobalView by separate queues.  WindowImplA's
 * XNotifyProc notes the damage of an Expose and announces the event (NotifyXExpose); the
 * foreground thread repaints when it comes to the same event (ForegroundHandler ->
 * SyncXExpose), and first waits for the announcement when it is ahead.  Xerox's code keeps
 * a count (announced minus handled) and a copy of the last event announced, and takes "my
 * event equals that copy" to mean "nothing is announced after mine": the count is set to 0.
 * But events can be equal, all 40 bytes of them: while a window is being resized and
 * GlobalView sends no request, each step exposes the same rectangle under the same serial
 * number.  The first of them then clears the count of all that follow, and at the end of
 * the resize the foreground waits for announcements that have long been made: the window
 * stays blank, and all input is ignored, until the wait times out or another Expose comes.
 *
 * Here the announced events are kept in order, and each event handled is looked up from
 * where the last one was found, so equal events are matched one to one.
 */
#ifndef GVX_RT_EXPOSE_H
#define GVX_RT_EXPOSE_H
#include <stdint.h>
#include <string.h>

#define RT_EXPOSE_WORDS 10            /* XExposeEvent, type to count */
#define RT_EXPOSE_RING 4096u          /* events kept (a power of two) */

typedef struct {
    uint32_t announced, handled;      /* events so far (they wrap) */
    int waiting;                      /* the foreground waits for the event in want */
    uint32_t want[RT_EXPOSE_WORDS];
    uint32_t ring[RT_EXPOSE_RING][RT_EXPOSE_WORDS];
} rt_expose_t;

/* an event is announced; the count to leave: announced after the foreground's event, 0
   when it is the one the foreground waits for (which is then to be woken) */
static inline int32_t rt_expose_announce(rt_expose_t *x, const uint32_t ev[RT_EXPOSE_WORDS])
{
    memcpy(x->ring[x->announced++ & (RT_EXPOSE_RING - 1)], ev, sizeof x->want);
    if (x->announced - x->handled > RT_EXPOSE_RING) x->handled = x->announced - RT_EXPOSE_RING;
    if (x->waiting && !memcmp(x->want, ev, sizeof x->want)) {
        x->waiting = 0;
        x->handled = x->announced;
    }
    return (int32_t)(x->announced - x->handled);
}

/* the foreground comes to an event: the number announced after it, or -1 when it has not
   been announced yet (the foreground has to wait) */
static inline int32_t rt_expose_handle(rt_expose_t *x, const uint32_t ev[RT_EXPOSE_WORDS])
{
    x->waiting = 0;
    for (uint32_t i = x->handled; i != x->announced; i++)
        if (!memcmp(x->ring[i & (RT_EXPOSE_RING - 1)], ev, sizeof x->want)) {
            x->handled = i + 1;
            return (int32_t)(x->announced - x->handled);
        }
    memcpy(x->want, ev, sizeof x->want);
    x->waiting = 1;
    return -1;
}

/* the wait is over: the number announced after the event, 0 after a timeout */
static inline int32_t rt_expose_waited(rt_expose_t *x)
{
    if (x->waiting) { x->waiting = 0; return 0; }
    return (int32_t)(x->announced - x->handled);
}
#endif
