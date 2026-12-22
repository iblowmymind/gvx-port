/* rt_resize.h - GlobalView's bookkeeping of a resize: the boxes its inner windows are still
 * to get, and the lock that keeps it from drawing between the sizes of frame and window
 *
 * Boxes.  WindowImplA lays out a window's inner windows by noting the box each is to get (its target);
 * the background thread then asks X for it.  When X reports a window's box (ConfigureNotify)
 * the target is cleared as done.  In a fast resize the frame has a newer size by then: the
 * order of events is
 *
 *     frame 400x300 -> target 400x300 -> asked for
 *     frame 420x310 -> target 420x310
 *     inner window reported at 400x300 -> target cleared
 *
 * and the inner windows stay at 400x300, with a blank strip or missing contents beside them
 * until the next resize.  So a target is done only when the box reported is the one X makes
 * of it, and a window whose target is not done is validated again.
 *
 * Frame lock.  A window manager's frame and the window in it are resized one after the other,
 * and WindowImplA locks its display at the first of the two reports and unlocks it at the
 * second, counting +1 for a frame and -1 for a window.  EnterDisplay waits for the unlocking;
 * if the lock is on after the wait, the wait has timed out, it thinks: the other report never
 * came, and the count goes back to 0.  But the thread may have been woken as it should, and
 * the next step of a fast resize have locked again before it ran.  The count is then reset in
 * the middle of a pair, and from there on each pair locks where it should unlock: the resize
 * ends with the display locked, and nothing is laid out or drawn until the wait does time
 * out, seconds later.  So the unlockings are counted, and a wait that has seen one is not a
 * timeout.
 */
#ifndef RT_RESIZE_H
#define RT_RESIZE_H
#include <stdint.h>

/* is a box set?  (all 0: none, GlobalView's own convention) */
static inline int rt_resize_set(const uint32_t t[4]) { return (t[0] | t[1] | t[2] | t[3]) != 0; }

/* is target set, and another box than the one reported?  Compared as GlobalView's request
   (Validate) and the X protocol change it: y at least -32145, sizes at least 1, 16 bits */
static inline int rt_resize_newer(const uint32_t target[4], const uint32_t box[4])
{
    if (!rt_resize_set(target)) return 0;
    int32_t y = (int32_t)target[1] < -32145 ? -32145 : (int32_t)target[1];
    uint32_t w = (int32_t)target[2] < 1 ? 1 : target[2], h = (int32_t)target[3] < 1 ? 1 : target[3];
    return (uint16_t)target[0] != (uint16_t)box[0] || (uint16_t)y != (uint16_t)box[1] ||
           (uint16_t)w != (uint16_t)box[2] || (uint16_t)h != (uint16_t)box[3];
}

/* EnterDisplay, after its wait: has the wait timed out, with the lock still on?  released: the
   count of unlockings, now and when the wait began */
static inline int rt_resize_timed_out(uint32_t lock, uint32_t released, uint32_t released_before)
{
    return lock != 0 && released == released_before;
}
#endif
