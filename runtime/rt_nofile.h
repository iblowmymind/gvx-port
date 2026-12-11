/* rt_nofile.h - the runtime's own short-lived descriptors kept out of the guest's budget.
 *
 * The host's soft RLIMIT_NOFILE is the guest's descriptor limit (rt_apply_nofile).  A guest
 * may use every descriptor below it: GlobalView's NS file system keeps files open up to the
 * limit (about 1,000 with the usual 1024), and then every XNS ioctl failed with EMFILE,
 * because the runtime opens a lock file and a control connection to xnskernel for each one;
 * the Clearinghouse could not export its Courier programs (InitCH -> MakeCHAvailToNetwork
 * -> StartServing -> ExportRemoteProgram).  While lifted, the soft limit leaves room above
 * the guest's limit (up to the runtime's reserved range); the descriptors made meanwhile
 * are the runtime's and are closed again before the guest runs.  Lifting nests.
 */
#ifndef GVX_RT_NOFILE_H
#define GVX_RT_NOFILE_H
#include <sys/resource.h>

static inline void rt_nofile_lift_impl(int *depth, int on, rlim_t guest_limit, rlim_t reserved)
{
    if (on ? (*depth)++ : --*depth) return;
    struct rlimit rl;
    if (getrlimit(RLIMIT_NOFILE, &rl) < 0) return;
    rlim_t want = on ? reserved : guest_limit;
    if (rl.rlim_max != RLIM_INFINITY && want > rl.rlim_max) want = rl.rlim_max;
    if (rl.rlim_cur == want) return;
    rl.rlim_cur = want;
    setrlimit(RLIMIT_NOFILE, &rl);
}
#endif
