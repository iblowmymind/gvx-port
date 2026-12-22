/* test_x8proxy.c - x8proxy's quartz-wm workarounds against a server that looks like XQuartz.
 *
 * An Xvfb of the test's own, with the root properties by which the proxy knows XQuartz and
 * quartz-wm, set at the moments they appear in a real session: XQuartz's own before any
 * client, quartz-wm's some time after.  Without Xvfb the tests are skipped. */
#include "harness.h"
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

static pid_t xvfb = -1, proxy = -1;
static Display *server;        /* straight to the Xvfb */
static char server_name[32];

/* start a program that prints a display number on fd; the number, or -1 */
static int start(pid_t *pid, char *const argv[], int fd)
{
    int p[2];
    char b[32] = "";
    size_t n = 0;
    if (pipe(p) < 0) return -1;
    if ((*pid = fork()) == 0) {
        close(p[0]);
        if (p[1] != fd) { dup2(p[1], fd); close(p[1]); }
        if (!getenv("TEST_VERBOSE") && !freopen("/dev/null", "w", stderr)) _exit(126);
        execvp(argv[0], argv);
        _exit(127);
    }
    close(p[1]);
    while (n < sizeof b - 1 && !strchr(b, '\n')) {
        ssize_t r = read(p[0], b + n, sizeof b - 1 - n);
        if (r <= 0) break;
        n += (size_t)r;
        b[n] = 0;
    }
    close(p[0]);
    return strchr(b, '\n') ? atoi(b + (b[0] == ':')) : -1;
}
static void stop(pid_t *pid)
{
    if (*pid > 0) { kill(*pid, SIGTERM); waitpid(*pid, NULL, 0); }
    *pid = -1;
}

static Window wm_window;
static void set_origin(int there)
{
    Atom a = XInternAtom(server, "_NATIVE_SCREEN_ORIGIN", False);
    long v[2] = {0, 0};
    if (there) XChangeProperty(server, DefaultRootWindow(server), a, XA_INTEGER, 32, PropModeReplace, (unsigned char *)v, 2);
    else XDeleteProperty(server, DefaultRootWindow(server), a);
    XSync(server, False);
}
/* what quartz-wm does when it starts (x-screen.m); name: another window manager */
static void start_wm(const char *name)
{
    Atom a = XInternAtom(server, "_NET_SUPPORTING_WM_CHECK", False);
    wm_window = XCreateSimpleWindow(server, DefaultRootWindow(server), 0, 0, 1, 1, 0, 0, 0);
    if (name)
        XChangeProperty(server, wm_window, XInternAtom(server, "_NET_WM_NAME", False), XA_STRING, 8, PropModeReplace,
                        (const unsigned char *)name, (int)strlen(name));
    XChangeProperty(server, wm_window, a, XA_WINDOW, 32, PropModeReplace, (unsigned char *)&wm_window, 1);
    XChangeProperty(server, DefaultRootWindow(server), a, XA_WINDOW, 32, PropModeReplace, (unsigned char *)&wm_window, 1);
    XSync(server, False);
}
static void stop_wm(void)
{
    XDeleteProperty(server, DefaultRootWindow(server), XInternAtom(server, "_NET_SUPPORTING_WM_CHECK", False));
    if (wm_window) XDestroyWindow(server, wm_window);
    wm_window = None;
    XSync(server, False);
}

static Display *start_proxy(void)
{
    char *av[] = {X8PROXY_BIN, "-display", server_name, "-idle", "0", NULL}, name[32];
    int n = start(&proxy, av, 1);
    if (n < 0) return NULL;
    snprintf(name, sizeof name, ":%d", n);
    return XOpenDisplay(name);
}
/* a confirmation window as GlobalView makes them: transient, of fixed size, input False */
static Window make_dialog(Display *d)
{
    Window root = DefaultRootWindow(d);
    Window w = XCreateSimpleWindow(d, root, 10, 10, 200, 100, 0, 0, 0);
    XSizeHints sh = {.flags = PMinSize | PMaxSize, .min_width = 200, .max_width = 200, .min_height = 100, .max_height = 100};
    XWMHints wh = {.flags = InputHint, .input = False};
    XSetTransientForHint(d, w, root);
    XSetWMNormalHints(d, w, &sh);
    XSetWMHints(d, w, &wh);
    XSync(d, False);
    return w;
}
static int unmanaged(Window w)   /* as the server has it: override-redirect, input True */
{
    XWindowAttributes a;
    XWMHints *h = XGetWMHints(server, w);
    int input = h && h->input;
    if (h) XFree(h);
    return XGetWindowAttributes(server, w, &a) && a.override_redirect && input;
}
static void end_session(Display *d)
{
    if (d) XCloseDisplay(d);
    stop(&proxy);
    stop_wm();
}

TEST(wm_before_proxy)
{
    set_origin(1);
    start_wm(NULL);
    Display *d = start_proxy();
    REQUIRE(d);
    CHECK(unmanaged(make_dialog(d)));
    end_session(d);
}
TEST(wm_after_proxy)
{
    set_origin(1);
    Display *d = start_proxy();
    REQUIRE(d);
    start_wm(NULL);
    CHECK(unmanaged(make_dialog(d)));
    end_session(d);
}
/* the dialog was made before quartz-wm came, and is mapped after */
TEST(wm_after_dialog)
{
    set_origin(1);
    Display *d = start_proxy();
    REQUIRE(d);
    Window w = make_dialog(d);
    CHECK(!unmanaged(w));
    start_wm(NULL);
    XMapWindow(d, w);
    XSync(d, False);
    CHECK(unmanaged(w));
    end_session(d);
}
/* the proxy does not look for quartz-wm while its client has the server grabbed: that
   would wait for ever */
TEST(grabbed_server)
{
    set_origin(1);
    Display *d = start_proxy();
    REQUIRE(d);
    alarm(20);
    XGrabServer(d);
    Window w = make_dialog(d);
    XUngrabServer(d);
    XSync(d, False);
    start_wm(NULL);
    XMapWindow(d, w);
    XSync(d, False);
    CHECK(unmanaged(w));
    alarm(0);
    end_session(d);
}
TEST(other_wm)
{
    set_origin(1);
    Display *d = start_proxy();
    REQUIRE(d);
    start_wm("another");
    CHECK(!unmanaged(make_dialog(d)));
    end_session(d);
}
TEST(not_xquartz)
{
    set_origin(0);
    Display *d = start_proxy();
    REQUIRE(d);
    start_wm(NULL);
    CHECK(!unmanaged(make_dialog(d)));
    end_session(d);
}

int main(void)
{
    char *av[] = {"Xvfb", "-displayfd", "3", "-screen", "0", "640x480x24", "-nolisten", "tcp", "-noreset", NULL};
    unsetenv("X8PROXY_QUARTZ_WM");
    unsetenv("X8PROXY_QUARTZ_FIXES");
    int n = start(&xvfb, av, 3);
    if (n < 0) {
        fprintf(stderr, "skipped: no Xvfb\n");
        stop(&xvfb);
        return 0;
    }
    snprintf(server_name, sizeof server_name, ":%d", n);
    if ((server = XOpenDisplay(server_name))) {
        RUN(wm_before_proxy);
        RUN(wm_after_proxy);
        RUN(wm_after_dialog);
        RUN(grabbed_server);
        RUN(other_wm);
        RUN(not_xquartz);
        XCloseDisplay(server);
    } else {
        fprintf(stderr, "cannot open the Xvfb's display %s\n", server_name);
        harness_failed_tests++;
    }
    stop(&proxy);
    stop(&xvfb);
    return harness_done();
}
