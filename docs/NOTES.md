# GVX port – engineering notes

## Media
* GVX 2.1 (600E68551, media 2.1j, 1995-07) – complete ISO.
* GVX 2.3.3 (1999-04-22) – ISO dump on bitsavers is **truncated** (387 MB of 452 MB).
  The lost tail holds `*/installdir.*/XIST/{Doc,dsscripts,gvscripts,install_scripts,messages,system}`
  for all languages plus the whole `Francais/installdir.SunOS`: 94 English/Solaris XIST
  files (installer scripts, messages, help), no payload.  `mock/mockinstall.py` re-enacts
  those scripts itself, so they are not needed; the one decision it used to read from one
  (`install_scripts/install_bwsdata.csh` removing `bwsdata/StandardSNI.Icons` on a 2.2+
  upgrade) is built in.  (They are on GVX 2.3.2, 1998-07-21, whose 123 XIST files present
  on both CDs are byte-identical to 2.3.3's; that CD is no longer used.)
* PCR 3.4 / 4.4 sources (bitsavers PARC/PCR) used as reference for the runtime.

## Installer (XIST) flow – re-enacted by `mock/mockinstall.py`
`start`/`installgvx` → `xist` (csh initiator) → `xistgui`/`ipmain` (GUI) → `IPinstall.csh`
→ `gvconfig.common` (addids: xwssysu/xwssysg = 26784, timezone) →
`inst_expand_dependencies | inst_lookup_modules` (moduledepends/moduleparams) →
`installdriver` → `createdir.common` (dir skeleton, /XSoft→/opt/XSoft link, License,
`test.o` → `system/timestamp.tmp` = `time ^ 0x032F4F75`) → per file
`prescript; cp -p; chown; chgrp; chmod; postscript` → `copylicensefile.csh`,
systemversion language, standalone `U` boot switch, USEL WorkstationProfile swap.
2.3.3 is a *Partial/Both* upgrade (requires 2.1), uses `sharedxwsS26`/`gvx2.6`/`etcxnsS26`
on Solaris 2.6.  We emulate **Solaris 2.6 (uname -r 5.6)**.
Full install = every menu item of every family; only exclusive choice is the local
printer engine (and GVDS print-service engine): **HP LaserJet III** (PCL5).

## Runtime layout
`startgvx` (csh) → `/opt/XSoft/bin/gvx` (initiator, setuid, dynamic SPARC ELF) →
`XWSScript` → `$XWS_TOPDIR/system/bin/GVXPackage -vp N <pcrargs> -- -@`

## GVXPackage (2.6 build, Feb 24 1998)
* ELF32 SPARC, *dynamic*, but libc is linked statically; only 18 PLT imports
  (libxnet sockets).  .text 0x59370..0xb05d50 (11.2 MB, ~2.88 M insns), 42 266 symbols.
* Traps: `ta 8` syscalls (≈90 distinct Solaris syscalls), `ta 3` flush windows,
  `ta 2` div0, `ta 0x20/0x21` get/set cc, `ta 0x27` gethrestime, one `tvc`.
* Data tables live inside .text (libm) → code discovery must be recursive, not linear.
* PCR = Xerox Portable Common Runtime 4.x: threads switched with `ta 3` + `%sp/%i7`
  rewrite + `ret/restore` (XR_setjmp/XR_longjmp/XR_Jump3/5); virtual processors and IOPs
  are forked Unix processes sharing SysV shm; preemption = SIGALRM tick → SIGUSR1 to VPs,
  handler calls XR_Switch *inside* the handler; optional mprotect-based virtual dirty bits.
* Apps in newAppls are NS-file containers (records magic 0x17EE) embedding SPARC ELF
  relocatables loaded by PCR's incremental loader (XR_IncrementalLoadELF).

## Translation strategy (static, no emulator)
* Each guest function region → C function `uint32_t F(cpu*, entry_pc)`; branches → goto;
  `call` → native C call, then continue only if returned PC equals the continuation
  (pc+8, or pc+12 for struct-return `unimp`), else propagate PC upward. This makes
  longjmp / thread switches / setcontext correct without native stack magic.
* Register windows: real SPARC semantics (spill/fill to the guest stack, `ta 3` flush).
* Guest memory: 4 GB reservation, big-endian accessors; fork() works natively;
  SysV shm attached at guest addresses.
* Signals: host handler marks pending; guest delivery at safe points with a synthesized
  Solaris siginfo/ucontext; return via setcontext.
* The translator is `gvxtranslate` (translator/gvxtranslate.c, the translation proper in
  translator/sparc2c.c): `c` (ELF to C), `program` (a native twin), `module`/`modules`
  (the module cache), `ns`, `port`, `xnskernel`, `images`, `nsls`.  The build uses it, and
  the release ships it in port-services/bin with the runtime's headers and objects
  (port-services/{runtime,vfs,rtobj}) for the run-time fallback.  It replaced the Python
  translator (sparc2c.py and the tools around it), which was deleted once the C version gave
  byte-identical C on the whole corpus (every program, driver and NS module of both
  variants); its unit test compares a set of assembled ELFs with golden output in
  tests/fixtures/gvxtranslate.

## Licensing (FLEXlm 2.x client inside gvx.initiator)

* `gvx.initiator` is GVX's license broker.  `LicenseBrokerInitialization` sets up the
  vendor code (`LMcode`) and calls `lm_init`; GVXPackage asks it for features over the
  command channel and `do_checkout` calls `lm_checkout(feature, 1.0, 1, 0, &LMcode, 0x4000)`.
* The supplied `license.dat` has only uncounted (`0`), permanent (`1-jan-0`), hostid `ANY`
  FEATURE lines and no SERVER/DAEMON lines: FLEXlm validates them locally from the file.
  No lmgrd/xsoft_lmd is started and no socket is opened (verified: 53/53 features check
  out, zero socket/connect syscalls).  CRLF line endings in the file are fine.
* Grace: if `lm_checkout` fails, `timeStamp()` accepts it anyway while
  `time() < installationTime + 6 days` (installationTime = timestamp.tmp XOR 0x32f4f75).
  Before the fixes below *every* checkout failed, so GVX silently ran on that grace period.
* `startgvx` must not reject a missing `license.dat` itself: without the file the broker's
  checkout fails with `LM_NOCONFFILE`, and the same grace fallback applies until it expires.
* Bugs found and fixed:
  1. runtime stdio: FLEXlm rewinds the license file behind stdio's back (`lseek` on
     `fp->_file`, then clears `_IOEOF|_IOERR` in `fp->_flag`).  Guest FILE flags now mirror
     the host stream and a guest-side clear resynchronises it (`LM_NOFEATURE` before).
  2. runtime scanf: numeric conversions consumed whole words, so `"%d-%[^-]-%d"` failed
     on `1-jan-0` (`LM_BADDATE` before).
  3. Y2K in FLEXlm `l_date`: 2-digit expiry years were taken as 19xx.  sparc2c replaces
     it (OVERRIDES) with a native version that windows 00-69 -> 20xx (permanent licenses
     were not affected).  `l_start_ok` compares against `tm_year` and is Y2K-safe.
* Logging: every broker checkout and any use of the grace fallback is written to
  gvxport.log (`license: ...`).  Test harness without starting GVX:
  `GVX_PRECALL_EXIT=1 GVX_PRECALL='environ_init("/opt/XSoft/GVX/bin/gvx.initiator");LicenseBrokerInitialization();do_checkout("GVX_Write")' /opt/XSoft/GVX/bin/gvx.initiator`

## Runtime debugging aids

* `GVX_BREAK=sym|0xaddr,...` - backtrace at translated safe points; `GVX_BREAK_PEEK="o0:0+8;0xADDR:off:off"`
  follows pointer chains / dumps words at each hit; `GVX_BREAK_STR` filters on a string in %o0.
* `GVX_WATCH=0xaddr,...` - data watchpoints checked at every safe point (logs value changes + backtrace).
* `GVX_PRECALL="fn(args);..."` (+ `GVX_PRECALL_EXIT=1`) - call guest functions before the entry point.
* `GVX_TRACE=signals` logs every delivery/setcontext with %o0/%sp and armed depth; EFAULTs are always logged.
* `[debug] trace` in the configuration sets GVX_TRACE for a session; logs are in `<home>/logs`.
* `GVX_HEAPWATCH=addr` (hex) logs the allocation and release of that heap block with the guest
  caller.  `GVX_TEST_PAGESIZE=16384` makes the runtime act on a 16 KB page host anywhere;
  `GVX_DIR_SNAPSHOT=1` lists directories the way macOS has to (no getdents64);
  `GVX_WAKE_PIPE=0` turns the signal wake-up pipe off (for comparison).  `GVX_SHM_ARENA`
  names a session's shared memory arena for its later programs (set by the runtime).
* `GVX_TRACE=...,only=PROG:PROG` traces only the named programs of the session (e.g.
  `files,only=tihelper:58adm`); the others stay quiet.

## statvfs on large disks

GVX's NS volume (`VolumeOpsImpl.ReservePages`) computes bytes as blocks * frsize in 32 bits.  On a
multi-GB host disk that wraps and, depending on current usage, reports "volume full" (Uncaught error
from ReservePages while creating files).  statvfs/statfs now report at most 2 GB total/free.

## Keyboard (MappableKeysImpl.InitKeyMappings)

GVX picks a `bwsdata/*Keyboard.data` file (Star key -> raw X keycode) from, in order:
`$XR_KEYBOARD`, the workstation profile `[System] KeyboardFile`, or X keycode probing
(`XKeysymToKeycode(Return)`: 0x60 Sun type3/4/5, 0x33 IBM PC-101 (AIX), 0x3a SGI, 0xbd Molokini).
On X.Org (evdev keycodes, Return = 36) nothing matches, no key mappings are loaded, the soft-key
count stays 0 and `KeyboardKeyImpl.InitLabelArray` writes before a zero-sized allocation,
destroying the neighbouring heap zone header (later `VM.WriteProtectFault` at address 4 in
`XR_MonitorEntry` from `FreeNormalNode`).  Fix: gvxctl (`gvxctl/keyboard.c`) derives
`LinuxPC101Keyboard.data` from `IBMUS101Keyboard.data` via XKB key names
(`ibm(rs6k-101)` -> `evdev`) into run/gen at every start, and sets
`XR_KEYBOARD` when the X server reports Return at keycode 36.

## Milestone: logon screen

With the XNS STREAMS host running (gvxctl starts it), GVX boots through PCR/Cedar,
loads ~133 application modules natively and shows the Logon Option Sheet.  Also on screen: the
GVDS "Server Log" saying the Genesis file is missing in /xws/svc/SYS (run SDS init_genesis).
Fixes on the way there: blocking STREAMS waits must ignore O_NONBLOCK (PCR sets it on every
descriptor); XNS descriptors must fstat as S_IFCHR (PCR classifies channels by fstat); the module
cache must be (re)filled after newAppls install (now `gvxtranslate modules`).

## Status notes (Dec 4, afternoon)

- XNS userland complete: native TLI library (runtime/rt_tli.c), I_FDINSERT in xnskernel,
  named stream-head queues (courmux's dispmod inspects its neighbour's mi_idname),
  xnsup at activation (xnsstart + tihelper, domain Home, organization Xerox), init_genesis.
- Time: the port runs no time server.  GlobalView's clock is the host's.  At startup the
  original scripts run `xnstime -sq`, which asks the network for the time: with a time
  server on the network (the GVDS Time Service of an install with Shared Document
  Services, which answers from its own clock, or another server's) it gets an answer and
  runs `date`, which the port never applies; without one it gives up after about 20
  seconds (at once in standalone mode) and GlobalView starts all the same.
- Display: GlobalView's raster code assumes Sun's default colormap (white = pixel 0,
  black = 1) and cannot initialise 24-bit screens; x8proxy presents an 8-bit
  screen when the display does not match (see below).  Test display: Xvfb -blackpixel 1 -whitepixel 0.
- Byte order: GlobalView is a big-endian X client, and x8proxy keeps the client's byte order
  towards the server.  Newer X servers refuse such clients unless started with
  `+byteswappedclients` ("Prohibited client endianness" in XWSCrashSummary, "Unable to open X
  display").  XQuartz 2.8.7's servers do; its app passes the option, a bare Xvfb needs it (ci.yml).
- Keyboard: Star key names are layout positions; the PC file takes its typing block and
  LayoutID 33 from SunType5Keyboard.data (gvxctl/keyboard.c).  Non-typing keys use
  gvx-port's modern layout: F1-F10 are the Type 5 soft keys, F11/F12 OPEN/PROPS,
  Escape STOP, and the editing cluster is AGAIN/SAME/COPY over DELETE/FIND/MOVE.
- Desktop reached: log on (Admin), Workspace created, Directory/Loader open; ~160 modules
  run, including printing (Imaging Basics needed libm's __rint/__huge_val, supplied by
  mock/mksunlib.py as Solaris archives PCR searches).
- Clearinghouse initialization (Initialize Network) crashes: AddNewOrg gets a NIL org
  sorter (CHNameToAddrMapper globalframe+0x34, set by an init process, NoName_Q8052)
  during CHServerColdStart.  The partially initialised MCH volume made every boot crash;
  it is kept in /home/user/MCH.failed-chs-init-* and the Genesis file was reset.
- Intermittent startup crashes: e.g. select() in CirioNubWaitDescriptorReady: after
  poll() fails with EINTR, ___errno() is interrupted at its entry by SIGALRM, PCR switches
  threads, resumes it at the entry with o0 = -1, and select then dereferences -1.  The
  runtime keeps a ring of recent signal deliveries/setcontexts and dumps it on faults at
  wild addresses ("recent signal activity" in gvxport.log).

## Loader check (Dec 4, 14:40)

The Application Loader, opened from a desktop copy of the Loader icon and checked on
every page (plus the rows page-down skips).  All applications are RUNNING with Auto Run;
Document Viewer is IDLE by design (the read-only counterpart of the Document Editor).
Licensing (gvxport.log, gvx.initiator): 19 of 20 checkouts succeed from license.dat with
no grace period; GVX_DBAW (GV Database Access) is not in the supplied license.dat (it has
DocuTeam_DBAW, a different product), so that one feature runs under the 6-day grace period.

## Typing into documents: window manager focus (Dec 4, 16:00)
Keys typed into an open document (Edit mode) used to go nowhere.  Cause: GVX windows are
"globally active" X clients (WM_HINTS input False + WM_TAKE_FOCUS).  On a click, TIP's
SetInputFocus (TIPMatchImpl) calls XSetInputFocus(toplevel, None, click time) and TIP's key
focus follows the X focus.  mwm's default `enforceKeyFocus: True` puts the X focus back
on its own frame window about 300 ms later.  TIP then falls back to a focus window that
has no TIP table, so MatchActions gets a NIL table for every key and no notifier runs.
Clicks still worked because mouse events are matched against the window under the
pointer.  The Installation Guide says the same thing: "tell Motif not to grab the input
focus" (`Mwm.startupKeyFocus: False`).  tests/session/testdisplay.sh and gvxctl (when it
starts the window manager) run
`mwm -xrm 'Mwm*enforceKeyFocus: False' -xrm 'Mwm*startupKeyFocus: False'`.  If you run
GVX under your own mwm, put both resources in ~/.Xdefaults.  With these settings, typing,
Return, shifted characters, `:` and `\` all work in documents.  In the default screen
font, `.` and `:` are drawn with a one-pixel tail; `,` and `;` have a diagonal one.

## Clearinghouse / Initialize Network (Dec 4, 17:10)
Initialize Network (Install First Clearinghouse) used to crash in AddNewOrg on a NIL org
sorter.  The cause was the install, not the code: the mock install re-enacted XIST with
"XNS: no".  For that answer XIST appends boot switch `U` (standalone) to
DefaultStartupSW.data, and `U` makes CHNameToAddrMapper skip Init, so its cache and sorter
are never built.  The install is now networked (xns:yesCell, domain Home, organization
Xerox).  gvxctl writes the startup switches per session: `standalone = true` in the
configuration gives a standalone workstation.  Three more pieces were needed:
- xnsstart -r (first argument) enables XNS routing.  `init_genesis` writes
  `IsGenesis:TRUE` only on a router, and only before GVX runs, since GVX changes the router
  state; a Genesis file with an empty network number is regenerated.
  `router = false` under `[xns]` turns routing off.
- xnskernel's loopback `le` delivers broadcast frames to the sending stream as well, as
  Solaris' le driver does.  Without that, the Clearinghouse never hears its own clients'
  expanding-ring broadcasts (PEX socket 20, client type 2), and Initialize Network retries
  them forever.
- Initialize Network is slow here (about 20 minutes, with the screen not repainting).
  Wait until the sheet turns read-only, then restart XNS and GVX (the "reboot UNIX" step).
  After the restart, the Clearinghouse log says "Clearinghouse Service functions are now
  available".  The logon `Admin` / administrator password then authenticates against the
  Clearinghouse (Admin:Home:Xerox), and Directory > Network lists the Xerox organization.  Before the Clearinghouse exists, the logon
  falls back to the local workstation account.

## Intermittent startup crashes: window after a synchronous fault (Dec 4, 17:45)
The crashes at different places (`select` returning through `___errno` with o0 -1,
XR_SetThreadReady with l1 0 after a call, a guest SIGSEGV in ObjAllocImpl.MarkInterval)
had one cause.  A synchronous fault in translated code, typically a GC
write-protection fault, is delivered to PCR's guest handler, and that handler resumes
through `setcontext()`.  rt_setcontext rebuilds the context in the window the
handler called it from, one window deeper (w0-16).  The host then retries the faulting
instruction, but the translated function keeps using its own window pointer w0.  With
overlapping windows, w0's outs then held the context's ins: %sp became %fp, so the next
`save` overwrote the caller's register save area.  The caller later refilled garbage
locals, and o0..o7 were wrong.  host_handler now moves the rebuilt window back to w0
(memmove 24 words; wtop = w0) before the retry.  Asynchronous delivery at POLL points
was already correct because POLL reloads `w` from C->w.
The crash ring dump also records native depth, armed contexts and a native backtrace.
That fix was real but not the main cause: the harness still saw 4 failures in 11 boots.
The main cause was in sigsuspend(2).  PCR's idle thread waits in sigsuspend.  When its
SIGALRM/SIGUSR1 handler switched to another thread, by setcontext() of that thread's
armed context, rt_deliver_signals returned that thread's pc with the CPU already holding
its registers.  sol_sigsuspend ignored this and returned EINTR.  The sigsuspend stub
then put -1 into the *other* thread's %o0 and `retl`ed through its %o7.  The thread
resumed at o7+8 with o0 = -1, which is exactly every crash signature: `select` at adccfc
(o7 adccf4), XR_SetThreadReady at 6e7d8 (o7 6e7d0), and so on.  sigsuspend now
continues at the redirected pc and leaves the signal mask as the resumed context
restored it.  Crash-rate harness, 12 boots each: before 4 failures in 11, after 0 in 12.

## 24-bit (TrueColor) displays without Xephyr: x8proxy (Dec 4, 19:45)
x8proxy (x8proxy/x8proxy.c) is an X protocol proxy that gives GlobalView an 8-bit
PseudoColor screen with Sun's colormap (white 0, black 1) on any TrueColor display.
GlobalView's windows are ordinary windows on the desktop, managed by the user's window
manager (tested on Xvfb at depth 24 with mwm).
- Setup: root depth 8; one PseudoColor visual that reuses the server's root visual id;
  pixmap formats 1 and 8; max request length cut so that PutImage still fits at 32 bpp.
- Colormaps live in the proxy (Alloc*/Store*/QueryColors).  A request handled locally
  goes upstream as NoOperation or GetInputFocus, so sequence numbers stay aligned, and
  its reply is replaced.
- Pixels in window attributes and GCs are translated, including the GC defaults (0/1).
  GXxor ink becomes white^ink, so inverted selections stay black/white.  Plane masks
  become all ones.
- Depth-8 pixmaps and images are expanded through the colormap; GetImage maps back to
  cells.
- MIT-SHM, BIG-REQUESTS, RENDER, Composite and GLX are hidden.
- On XQuartz the proxy works around quartz-wm (x8proxy.c, "quartz-wm"; dialogs are made
  override-redirect, so they have no title bar and take the first click).  XQuartz accepts
  connections before its xinitrc has started quartz-wm, so the proxy looks for it again
  whenever a workaround is needed, and gvxctl waits up to 10 s for it before it starts a
  window manager of its own.  `logs/x8proxy.log` says when quartz-wm was found
  (tests/unit/test_x8proxy.c).
gvxctl starts the proxy when the display is not already a Sun-style 8-bit screen
(`[display] mode = auto|proxy|no`).  The proxy's socket is mode 0777 because
gvx.initiator runs as xwssysu, and DISPLAY is unix:N because gvx.initiator insists on
host:N (startgvx keeps a "unix:N" display as it is).

## Printing

Two working paths, both ending in a PDF at the job's paper size in
`data/port-services/print-jobs`, made by `gvxprintd` (printd/; started by gvxctl), which
then acts as `[printing] action` says: `open` (Linux default: `xdg-open`), `dialog` (macOS
default: the PDFKit print panel through `osascript`; on Linux the same as open, the port
has no dialog of its own), `save` (moved to the XDG Desktop, else ~/Desktop), `lp` (the
host's lp, to `[printing] printer`).

* **Local Printing (main path).** The HP LaserJet III print manager (`--printer` in
  mockinstall picks another PCL engine) writes PCL to `/dev/bpp0`; the runtime opens
  `run/printer/bpp0` (a FIFO, `GVX_PRINTER_DEV`) instead and answers the bpp ioctls
  (with no reader on the FIFO it spools to `run/printer/spool-*.pcl`, rendered when the
  daemon starts).  `gvxprintd serve` cuts the stream into jobs (the port closed, or 4 s
  without data) and renders them (printd/pcl.c: raster, compression 0-3/9, soft fonts,
  rules and shades, page size/orientation, `&l0H`/`&aG` ejects) as 1-bit 300 dpi images,
  RunLength-encoded.  The interpreter replaced the Python pcl2pdf.py after giving the same
  pages (bitmaps, sizes, page count) on 1500 generated jobs.  GlobalView images every page
  itself at 300 dpi with its own Interpress fonts, so output matches the screen.  Printer
  fonts go into the Local Printer's FNT folder (Printer File Directory > FNT > Edit
  Directory > copy fonts from the CD's InterpressPrinterFonts through the Window to UNIX
  File System > Save Directory).  Paper: Printing System Administration > Display: Printer
  Media > Tray 1 medium (US Letter, A4, Legal, ...); the Printing sheet's "Print on" then
  offers it.  Tested: Letter and A4.
* **UNIX Printing (secondary).** GlobalView lists printers from lpsched's
  `/var/spool/lp/system/pstatus` and `/etc/lp/printers/*/comment` (generated by gvxctl in
  run/gen at each start: `GlobalView_PDF`, and the host printer `[printing] printer` names,
  if any), writes ^D-framed PostScript to /tmp and runs
  `sh -c "LC_ALL=C;export LC_ALL;/usr/bin/lp -c -d<printer> -n1 <file>"`.  `lp`, `lpstat`
  and `cancel` are gvsh's: `lp` passes the job to `gvxprintd lp`, which embeds the Xerox
  Type 1 fonts the job names (printd/psfont.c; XeroxModern-000, ... from the guest's
  /opt/XSoft/GVX/psfonts, copied by mockinstall from the 2.1 CD's PostScriptPrinterFonts,
  which carry a vendor header before the PFB segments) so no interpreter substitutes
  Courier, then either hands the job to the host's `lp` or converts it with Ghostscript to
  PDF and leaves it in `run/printer/jobs/` for the daemon (logged in logs/lp.log).  `lpstat`
  and `cancel` answer from the printer list: jobs are handed on at once, nothing is queued.
  Paper Size Default = Letter (`[printing] paper`), A4/Legal/... are honoured from the job.
* Fonts with no PostScript counterpart (Optima on the CD's samples) raise GlobalView's own
  "Font Interrupt" sheet; on the Local Printer an Error Sheet lists substitutions.

## Install layout, the session's view and the macOS port

An install is owned by an ordinary user, in any directory, with nothing created outside it
(the only way on macOS: read-only system volume, no /opt or / links):

    <home>/releases/<id>/   one release, read-only once added: root/ (the pristine XIST
                            result), variants/sds/ (what SDS adds), port-root/ (the port's
                            own files, .gvx-native/ the translated twins of the SPARC
                            programs), port-services/ (gvxctl, xnskernel, x8proxy, gvxidx,
                            ...), native-cache/, the two indexes vfs-sds.idx / vfs-nosds.idx,
                            manifest.json, release.info, release.sha256
    <home>/releases/current the release that runs (a relative symbolic link)
    <home>/config/          gvx-port.toml, the settings
    <home>/data/            everything a session writes that is kept: root/ (an upper layer
                            over the release), ns/, desktops/, printing/, sds/, license.dat,
                            port-services/ (fixval.stamp, run-time translations, print jobs)
    <home>/run/             one session's files (tmp, gen, pids, locks, shm); emptied at the end
    <home>/logs/, backups/
    <home>/bin/             gvxctl and startgvx (links into releases/current)

- **The view** (`vfs/`, libgvxvfs): a Solaris path is resolved through the mount table of
  `vfs/layout.c` (the release layers under data/root as a union, the volumes as plain
  directories, /tmp and /var/tmp in run/tmp, /proc and the user's home passed through).
  Owners, modes and the native twin of each release file come from the index, so the
  release itself is never written.  Files gvxctl generates per session (passwd, group,
  printers, the startup switches) live in run/gen and shadow the release.
- **Programs** (`vfs/exec.c`): an exec of a SPARC program runs its native twin (or a
  translation cached in native-cache/); a script runs under its interpreter, which is itself
  a program of the view (`#!/bin/sh`: gvsh); a host-native program of the view (gvsh, the
  pinned ones) runs as it is.  A path the view does not have is not found: no host program
  stands in (the guest has no C shell; Xerox's three C shell scripts that can run have
  Bourne shell versions in overlay/port-root).
- **Credentials** (`GVX_FAKEROOT`): gvx.initiator insists on euid 0 and switches to xwssysu.
  The runtime keeps virtual Solaris uids/gids (start as a setuid-root program would,
  setuid/seteuid with Solaris rules, passed on in `GVX_VCRED`); chown/setgroups refused by
  the host succeed without effect.
- **Sessions** (`gvxctl`): `gvxctl start` (or `startgvx`) takes run/session.lock, generates
  the session's files, starts xnskernel (socket in run/), xnsstart and tihelper, the SDS
  Genesis file and File Service, x8proxy and the virtual printer as its children, runs
  startgvx, and when that ends (or on `gvxctl stop`) ends every process in run/pids, the
  services and the System V semaphores, and empties run/.  Locks (`.gxnl-*`) and shared
  memory (file-backed everywhere) are in run/.
- GlobalView expects a **window manager**: gvxctl starts mwm/olwm/twm on a display that has
  none, 8-bit Sun-style displays included.  Without one (or without a framed GlobalView
  window below the one being restacked) logon used to end in VM.AddressFault; see "Logon
  crash in the restack" below.
- Faults in the guest window report **SEGV_MAPERR** where the guest has nothing mapped and
  SEGV_ACCERR only for protection (PCR turns these into VM.AddressFault vs
  VM.WriteProtectFault).
- **macOS**: `runtime/host.h` (memfd, executable path, mount table, statfs/stat fields,
  missing flags), symbolic errno map, binary128 quad floats emulated in double, direct
  stack switch instead of the deprecated ucontext calls (also used on Linux), Mach-O image
  embedding and `-bundle -undefined dynamic_lookup` modules (gvxtranslate), weak
  definitions for the native-program hook, SysV shared memory as mapped files
  (macOS's SysV limits are a few MB, PCR uses 32 MB segments), SIGBUS ->
  SIGSEGV for protection faults, x18 left alone on arm64, getpeereid for xnskernel, an
  XQuartz keyboard file (macOS virtual keycodes + 8; gvxctl/xkbtables.h has the xkb keycode tables
  macOS lacks).  `gvxctl start` starts XQuartz (`open -g -a XQuartz`) when the display is
  not up, and with no DISPLAY uses the one launchd gives XQuartz; printed pages go to the
  system print dialog (`osascript`, `[printing] action = "dialog"`); on a case-insensitive
  volume the VFS escapes names that differ only in case on disk (".gvx~<hex>") whatever
  `[vfs] casefold` says.  `.github/workflows/ci.yml` builds and tests on macos-15 (arm64)
  and macos-15-intel; these macOS paths have not been run in this repository's own checks
  on Linux (the C compiles there only in CI).
- **/tmp**: nothing of a session is in the host's /tmp, with one exception: x8proxy listens
  on the host's X socket directory (`/tmp/.X11-unix/X<n>`, display numbers from 20), which
  the guest sees through a passthrough.  The guest's /tmp is run/tmp.  Both directories are
  named once, in `vfs/layout.h`; `tests/check-repo.sh` fails on any other "/tmp/ string in
  the host programs' sources.

## Building and installing

`build.sh` builds a distribution in `build/` (working files in `build/.work`): the CDs, the
two pristine XIST results (`pristine/nosds`, `pristine/sds`, with every mtime clamped so the
same media give the same bytes), the native stage (the translated twins, xnskernel and its
driver modules, the port's programs) and the release in `build/release/<id>`.  The release
tree is never patched: the port's changes to Xerox files are sed scripts in
`overlay/port-root` applied to copies in port-root/ (each checked against the original's
sha256).  The build-time Python (the mock install, the ISO handling, the Solaris library
members) is in `mock/` and never part of a release.  The last step writes
`release.sha256` (`gvxidx sums`): the sha256 of every file of the release.
`packaging/install.sh` (copied into the distribution as `install.sh`) runs the release's
own `gvxctl release add` and, on an existing install, `gvxctl release use`.
- **Version**: `VERSION` (or `--version`), SemVer.  There is no build number: a build from
  a git checkout is `X.Y.Z+dirty` (the release id too) when a tracked file is changed or
  a source directory holds an untracked file; ignored files, untracked files elsewhere
  and trees without git do not count, and `--version` names the version outright.
  `build.sh --print-version` shows what a build would be.  `RELEASE_STAMP` in release.info is a checksum of the
  sources, by which build.sh sees that a distribution is up to date.
- **Rebuilds**: the stages keep stamps of the sources they depend on and redo only on a
  change; the compiler cache makes the unchanged units cheap.
- Installs made before the reorganization (a patched `root/`) are not converted, and an
  unreleased intermediate configuration (`backend = "local"`) fails `gvxctl config check`.

## Releases, upgrades, backups

`gvxctl/release.c`.  `gvxctl release add PACKAGE.tar.gz|DIR` copies the release (from a
package, a distribution directory such as `build/`, or a release directory) to
`releases/<id>.partial`, checks it (the manifest is what `gvxidx manifest` makes of the
index; every index entry matches its layer file in type, size, sha256, link target and
native twin; every file matches `release.sha256` and no other file is there), makes it
read-only and renames it into place.  The first release added makes the install
(`--prefix`, else `GVX_HOME`, else `~/GlobalView`): `config/gvx-port.toml` with the answers
(`--sds`, `--standalone`), the license (`--license FILE`, `--no-license`), the directories,
`bin/gvxctl` and `bin/startgvx`; it prints the PATH line and edits no shell profile.  A release for another
platform, or one that fails the check, is not added.  `release use ID` points
`releases/current` at another release (a new link renamed over the old one); that is the
whole upgrade, and the stale-shadow rule of the VFS (a copy made from a program of the
older release is ignored when the current release has another program there) does the
rest.  `release remove ID` deletes a release that is not the current one; `release list`.
`use`, `remove`, `backup create` and `backup restore` take the session lock: they refuse
while a session runs.  `gvxctl backup create [NAME]` writes
`backups/<UTC time>-<release id>[-NAME].tar.gz` with config/ and data/ and their extended
attributes, and reads one file's attributes back to check the host's tar kept them;
`backup restore NAME` moves config/ and data/ to `backups/pre-restore-<time>/` and unpacks
the backup; `backup list`.  `gvxctl doctor` checks the configuration, the current release
(as `release add` does), extended attributes in data/, the socket path length, leftovers of
a session or of an interrupted release command, and the host's X utilities.
`gvxctl license FILE` installs data/license.dat.

## Tests

`make -f packaging/Makefile test` runs the unit tests (`tests/unit`, the library and the runtime's file layer with
stubs), the repository checks (`tests/check-env.sh`; `tests/check-repo.sh`: no .py or .sh
in the port's port-root files or a built release, no "/tmp/ in the host programs' sources
outside the mount table) and a short differential fuzz of the VFS in both case modes; `make -f packaging/Makefile fuzz` is the long
fuzz, `make -f packaging/Makefile fuzz-every` the one that compares the whole tree after every step.
`tests/session/run.sh` drives a real session of a fresh install on an X display with a
window manager (xdotool): first boot (every application of newAppls loaded), logon, `gvxctl
stop`, second boot, logon, stop, and then the immutability (the release is as installed)
and confinement (nothing new in /tmp, /var/tmp, /dev/shm, the home directory outside the
install, no System V IPC objects left) comparisons.  It takes about half an hour and is
not part of `make -f packaging/Makefile test`; the logon password comes from `GVX_TEST_PASSWORD`.  On an install
that booted before: `failed-start.sh` (an X display that cannot be opened, `sds = true`
without `variants/sds`), `forced-kill.sh supervisor|both|gvxpackage` (kill -9 of gvxctl, of
gvxctl and its watchdog, of GVXPackage: nothing of the session is left within 15 s) and
`sds.sh` (fixval's stamp, px2.v2, `gvxctl fileservice` with and without a session),
`filedrawer.sh` (Add and Delete File Drawer with the Clearinghouse administrator as owner), `no-port-scripts.sh` (no
shell script of the port in the release, none run in a traced boot) and `data-root.sh`
(what the session wrote into data/root; nothing written into the release).
`upgrade.sh` is the upgrade flip on an install with `sds = true` that booted: it makes a
release B from the current release A (XWSScript, msfilters/w4w611t and one newAppls
application, `GVX_TEST_UPGRADE_APP`, changed, and px2.v2 replaced by the copy fixval stamped
under A, since fixval refuses a program whose version trailer it cannot verify; indexed again
with `gvxidx attrs-of`, `build`, `manifest` and `sums`), checks that a running session refuses
`release use`, `backup create` and `backup restore`, boots B (B's script and programs in
effect over the copies made under A, fixval ran again, the application installed again, the
user's files kept), boots A again, and removes B.

## Session supervision

`gvxctl start` is the supervisor: it takes `run/session.lock`, forks a watchdog (its own
session; it holds the read end of a pipe only the supervisor writes to, and the lock), starts
the services as its children and on Linux is the child subreaper.  Every process of the
session is in `run/pids` (the runtime registers guest processes, gvxctl its services).
The session ends when startgvx failed, when no process of GlobalView is left, when XWSScript
(GlobalView proper, which notes its pid in `misc/XWSScript.pid`) has ended, on `gvxctl
stop` or a signal.  Teardown: SIGTERM to the services' process groups and every registered
process, five seconds, SIGKILL for the rest, the semaphores of `run/ipc.list` removed,
`run/` emptied.  If the supervisor is killed the watchdog does the teardown; if both are,
the next `gvxctl start`, `stop` or `status` finds the stale `run/` and does it.  A step of
the start that fails (xnskernel, tihelper, x8proxy) tears down what was started and exits
non-zero; the display and the SDS variant are checked before anything starts.

## Configuration, generated files, environment

`config/gvx-port.toml` is the only place for settings (`gvxctl config default | check |
show`; unknown keys and values out of range are errors).  gvxctl turns it into the
session's arguments and files: xnskernel gets the network backend as arguments (`-b -i -H
-P -M -x`; there is no xnskernel.cfg), x8proxy `-geometry`, startgvx the default boot
switches, the runtime `[vfs]` through `GVX_SESSION` ("<release>:<sds|nosds>[/on|off]:<home>"
and one more line per host directory).  Generated per session into `run/gen` (a layer
above port-root): `/etc/passwd`, `/etc/group`, `/etc/mnttab`, the boot switches
(`DefaultStartupSW.data`, `U` from `standalone`), the local time zone (`[session] timezone`),
the UNIX Printing printers, and `/opt/XSoft/Comm/bin/xnsup` (an sh script that only states
the XNS settings; gvxctl starts xnsstart and tihelper itself).

gvsh (`gvsh/`) is one C program: dash 0.5.12 as `sh`, commands from toybox 0.8.15
(`gvsh/vendor`, each with a VENDOR file and SHA256SUMS that `make -f packaging/Makefile test` checks) and the
Solaris commands the port answers itself (`swap`, `psrinfo`, `autopush`, `ipcs`, `ipcrm`,
`uname`, `ps`, `date`, `banner`, `line`, `ifconfig`, `mount`, `lp`, ...).  It is compiled
with `vfs/redirect.h`, whose macros send every file, directory, exec and account call to
`vfs/redirect.c`: in a session (GVX_SESSION) they act on the guest's view, outside one on
the host's files.  `tests/gvsh/check-redirect.sh` fails the build's tests when a vendored
object still calls one of those C library functions directly.  dash's `cd` is a special
built-in, as in the Bourne shell: its failure ends a non-interactive shell.  gvsh is in
port-root as `/opt/XSoft/port/bin/gvsh`; the command paths are symbolic links to it, and it
runs the command its name (argv[0]) names (the exec dispatch gives it the name of the path
that was run).  The command lines GlobalView hands to `system()` and `popen()` run under it
untouched (`lp`, `lpstat` and `cancel` are its commands).  No shell script of the port runs
during a session, and no program of the host (tests/session/no-port-scripts.sh).

Environment variables: `tests/check-env.sh` (part of `make -f packaging/Makefile test`) lists every `GVX_` name
the sources use, in groups, and fails on an unlisted one or one this list does not name.
Set by the user: `GVX_HOME` (the install), `GVX_TRACE`, `GVX_CACHE_STRICT` (no translation
at run time: a program without native code fails), `GVX_SHM_EXT_ON` (x8proxy's
shared-memory raster path, an experimental opt-in).  Set by gvxctl for the session's
programs: `GVX_SESSION`, `GVX_CWD`, `GVX_VCRED`, `GVX_FAKEROOT`, `GVX_LOG`,
`GVX_XNSK_SOCKET`, `GVX_VPS`, `GVX_HOST_DISPLAY`, `GVX_PRINTER_DEV`, `GVX_PRINT_DROP`,
`GVX_PRINT_ACTION`, `GVX_PRINTER`, `GVX_PAPER`.  Developer switches of the runtime
("Runtime debugging aids"): `GVX_BREAK`, `GVX_BREAK_PEEK`, `GVX_BREAK_STR`, `GVX_WATCH`,
`GVX_PRECALL`, `GVX_PRECALL_EXIT`, `GVX_HEAPWATCH`, `GVX_SHM_ARENA`, `GVX_TEST_PAGESIZE`,
`GVX_DIR_SNAPSHOT`, `GVX_WAKE_PIPE`.  The build's: `GVX_CC_LAUNCHER`, `GVX_CFLAGS`,
`GVX_RTOBJ`, gvxtranslate's `GVX_RUNTIME`, the mock install's `GVX_STANDALONE`,
`GVX_XNS_DOMAIN`, `GVX_XNS_ORG`, `GVX_PRINTER_MODEL`.  The session tests': `GVX_TEST_WORK`
(their scratch directory), `GVX_TEST_PASSWORD`, `GVX_TEST_USER`, `GVX_TEST_DOMAIN`,
`GVX_TEST_ORG` (the logon), `GVX_TEST_CH_USER`, `GVX_TEST_CH_PASSWORD` (the Clearinghouse
administrator), `GVX_ORG_PASSWORD`, `GVX_HOME2` (the second install of nethub.sh),
`GVX_TEST_UPGRADE_APP` (upgrade.sh).

## File Service with a Clearinghouse

With a Clearinghouse in the session (Initialize Network done, GlobalView running),
`gvxctl fileservice` gets through Logon, Enable, Register Server, Installer > Install
Service, Start Services, Create Volume, Online Volume (which registers the volume as
`<name>:<domain>:<org>`) and Delete Volume.  Everything lands in `data/sds`: `scsx/bs5800`
(adm, bin, .StableData, whiteouts of the installer's FS directory) and `XNSfileServers/`.
Install Service runs Xerox's `FS/install` under gvsh (`cp -r`, `rm -r`, which walk directories
with descriptors: vfs/redirect.c keeps the guest path of every descriptor it opens, its
duplicates included).

Add File Drawer used to stop at "Owner's name" with "User, alias, or group name could not
be validated" for every owner.  The cause is tihelper's Clearinghouse search, not the
lookup: with `TI_force_expanding_ring "5"` (Xerox's tihelper.strings) it widens its
expanding-ring broadcast (PEX, socket 0x14, client type 2) after the first round four more
times with hop counts 1 to 4.  xr_ring_forward sends a ring with hop count h only to the
networks exactly h routers away; a NetHub segment has none, so every one of these rounds
ends with `T_UDERROR_IND` 0x8000003E (ETIME) after three seconds.  tihelper redoes the
search (ch_init, ch_augment_base_chs) before a lookup whenever it knows no Clearinghouse
beyond its base one and the last search is more than 30 s old, i.e. for every validation on
a network with one Clearinghouse.  The answer of the lookup was ready after about 17 s;
courmux drops an upcall after 15 s, so tihelper's reply (ioctl 0x4307) got ENOENT and 58adm
reported the failure.  The overlay `opt/XSoft/Comm/misc/tihelper.strings.sed` sets the
value to 1 (one round, the local network): the owner is validated in about 2 s, Add File
Drawer completes ("Admin:Home:Xerox is granted full access"), and the drawer is listed and
opens on the desktop under Directory > Network > Xerox > Home > Filing > the volume.
tests/session/filedrawer.sh adds and deletes a drawer (GVX_TEST_CH_USER, default Admin,
and GVX_TEST_CH_PASSWORD, the Clearinghouse administrator).  Found with
`GVX_TRACE=files,only=tihelper:58adm:xnskernel` and `GVX_BREAK=ch_local_add`.
xnsstart now gets the network number of the Genesis file (`-n`), so p10 logs "Server is
attached to network number: 1" (it said 0); its "Server entry validation failed" at start
comes before the Clearinghouse is up and is expected.

## Network (NetHub)

xnskernel's backends are `nethub` (the default) and `pcap`; the directory-backed `local`
network is gone (with `/tmp/.gvx-ether`).  `nethub/nethub.c` is the bundled hub, a
single-threaded poll() loop with the protocol of the Dodo project's NetHub
(github.com/devhawala/dodo, BSD-3-Clause): a 2-byte big-endian length and the frame, sent
to every other client and never echoed; a length of 0 or above 1514 is skipped without
dropping the client, and a client that does not read loses frames (64 KB queue) instead of
holding up the others.  With `[nethub] server = "on"` gvxctl starts it (`-l listen -p port
-r fd`: it writes the port to fd once it listens) before xnskernel, as the session's service
`nethub` (logs/nethub.log); exit status 3 means the port is taken, and gvxctl then joins
that hub as a client.  xnskernel (`xnskernel/nethub_frame.h`) pads frames to 60 bytes and
does not send one longer than `max_frame` (1024 by default, the size the Dodo hub
forwards); it logs such drops and the largest frame sent and received so far.
Each install is a host of its own on the hub: the XNS host number made the first time
(data/port-services/xns-hostid) mixes in the install's data directory, not only the host id
and the user.  When the port is taken, gvxctl guesses whether a hub has it
(`nethub/probe.h`: an empty frame; a hub keeps quiet or sends frames, anything that closes
or answers with text is not a hub) and refuses to start otherwise.
tests/unit/test_nethub.c runs the hub: fan-out without echo, bad lengths, split frames,
clients leaving, the port taken, the probe, and the framing with max_frame 1024 and 1514.
tests/session/nethub.sh runs two installs (GVX_HOME2: the second, with sds = true, as a
client through `gvxctl fileservice`); failed-start.sh puts a program that is not a hub on
the port.

## Online help (Dec 5)
The GVX Online Help button (a CUSP button: `EXECUTE UNIX '/online/online'`) runs the
KnowledgeSet reader `krsm` (Motif, translated like every other program) on the help library
online/krslibs/GVX.  It needed 31 more libc imports (abs, atof, __dtou/__ftou, qsort with a
guest comparator, wide-character conversions, readv/writev, fdopen, ungetc, uname,
tempnam, libthread and dl stubs) and a translator fix: a function address built by
`sethi` in a branch's delay slot (`be,a L ; sethi %hi(F),%o2`, `or %o2,%lo(F),%o2` at L)
was never seen, so the callback F had no translated entry.  The reader asks the X server
for 75-dpi bitmap fonts (Debian: xfonts-75dpi; XQuartz has them).
Since 0.1.0 (1440928: guest programs run through gvsh, no host C shell) the button did
nothing: /online/online and /nal/nal are `#!/bin/csh` scripts, so the exec failed with
ENOENT.  overlay/port-root carries Bourne shell versions of both (same steps: LANG=C,
KRSM_PATHS and PATH set to the library, krsm with the arguments); tests/unit/test_gvsh.c runs
them with a stand-in krsm.

## Fast resizes: blank windows, missing contents, VM.AddressFault (Dec 22)
A window resized with its contents shown (quartz-wm, or any manager that resizes in many
steps) could stay half blank, ignore input for a while, or end GlobalView.  Four bugs of
Xerox's WindowImplA, on every platform; both show under mwm on Xvfb when a client sends the
window manager a burst of size changes.
- Blank: each Expose goes to two threads, one that notes the damage (XNotifyProc ->
  NotifyXExpose) and the foreground, which repaints once the other has had the same event
  (SyncXExpose).  They keep in step with a count and a copy of the last event, compared by
  value.  During a resize GlobalView may send no request between two steps, and then the same
  rectangle is exposed again under the same serial number: an earlier event is taken for the
  last one, the count is cleared, and at the end the foreground waits for announcements that
  were made long ago, until a timeout or the next Expose.  The translator puts hooks into
  both procedures (`HOOKS` in translator/sparc2c.c); the runtime then keeps the announced
  events in order and matches them one to one (runtime/rt_expose.h,
  tests/unit/test_expose.c).
- Crash: SIGSEGV at 0x10 in EnumerateInvalidBoxes.  Every 50 boxes of a window's damage it
  checks the list for a loop, and starts at the next box without a look whether there is
  one: damage of exactly 50 boxes (or 100, ...) reads NIL.next.  Two patched instructions
  (`PATCHES`) skip the check there.
- Missing contents: the inner windows (body, scroll bars) stay at an older size than the
  frame, with a blank strip or clipped contents that no repaint mends.  XNotifyProc notes the
  box an inner window is to get (its target, +0xb4), the background thread asks X for it, and
  the window's ConfigureNotify clears the target as done.  When the frame has had another
  step in between, that report is about the older box, and the newer target is lost.  Now a
  report clears only the target it fulfils, and otherwise the window is validated again
  (`rt_hook_box_*`, runtime/rt_resize.h, tests/unit/test_resize.c).  Only for windows inside
  GlobalView's own: a window manager may refuse a box, and must not be asked again for ever.
- Frozen for up to 10 seconds: GlobalView does not draw between the size reports of the
  manager's frame and of the window in it (LockMotifSize, LockOpenLookSize, NotifySlideSize:
  +1 for one, -1 for the other, unlocked at 0).  EnterDisplay waits for the unlocking, and if
  the lock is on afterwards takes that for a timeout and sets the count to 0.  It may as well
  have been woken in time and the next step have locked again: the count is then out of step,
  each pair locks where it should unlock, and the resize ends locked, until the wait really
  times out.  The unlockings are counted now, and the reset is for real timeouts
  (`rt_hook_frame_*`, same files).

To see it: many size changes from a client, a few ms apart, then compare the size of the
window's first child with the window's (width - 2, height - 26 under mwm).  Before: 20 of 54
such resizes ended with an older size; after: 1 of 472 (not explained).  Not tested under quartz-wm.

## Logon crash in the restack; descriptors passed between processes (Dec 12, issue #35)
"*** Uncaught error: VM.AddressFault" right after logon (SIGSEGV at 0x40 in NoName_Q14184,
WindowImplA, from VerifyBuildXtree <- ValidateTree <- StartTMA <- LogonProc).  WindowImplA
mirrors the X stacking of the root's children (CreateNotify, ReparentNotify, ConfigureNotify):
a record's +0x40 is its X parent, +0x94 the next lower sibling, +0x98 the topmost child,
+0x90 the window id, +0x9c set for foreign windows (the window manager's frames, icon
windows).  To put a window below its BWS siblings, Validate walks XSibling down from the
lowest of them for a GlobalView window inside a foreign frame, to stack the window just
above it.  When the walk finds none it ends in NIL and the code reads NIL.parent (on
Solaris too: page 0 is not mapped).  Under mwm and xfwm4 the walk runs at every logon and
finds the small "Global View" window (framed early, so below the later ones); under muffin
it did not run at all (first logon of a fresh install included).  With no window manager
nothing is framed and every logon crashed (gvxctl started none on an 8-bit Sun-style
display: fixed).  With a window manager it takes a stacking in which no framed GlobalView
window is below the lowest sibling, or a manager that does not reparent (not reproduced).  The code after
the walk already handles NIL (no sibling: the stack mode alone, Below); the translator
replaces the two loads that read NIL.parent (`ld [%i5+0x40],%o0`, offsets 0x860 and 0x89c)
by `mov 1,%o0`, which takes that path (`PATCHES` in translator/sparc2c.c, applied only when
the words are as expected).  Without a window manager, logon then works (3 of 3 crashed
before).
"PANIC RecvDescriptorVPOrderProc ... errno 77" while creating a mailbox: the NS file
system keeps files open up to the descriptor limit it reads.  PCR sizes its descriptor
table by getdtablesize() (XR_SetDTableSizeMax raises the soft limit to the hard one, at most
2048), keeps its own descriptors at the top of it and moves every new descriptor into a slot
of the table (dup2 + close: XR_UIOIOPFixDescriptor, XR_RecvDescriptorVPOrderProc), but the
kernel needs a free descriptor for it first.  A descriptor passed with I_RECVFD (SCM_RIGHTS
here) to a process whose table was full was dropped (MSG_CTRUNC; reported as EBADMSG, 77).
Now the guest's limit is 32 below the host's (`RT_NOFILE_SPARE`: hard limit 992 for the
guest), open() stops at the guest's limit, and a dropped descriptor is EMFILE.  In an SDS
session GVXPackage then sits at 992 guest descriptors (top 991); Clearinghouse, File
Service (Directory > Network > ... > file drawer, filedrawer.sh) work.
Session tests: xdotool getwindowgeometry adds the frame's offset once more under xfwm4 and
openbox (clicks landed one field too low: "the logon sheet stays"); lib.sh takes the
corner from xwininfo, and logon.sh waits until a new sheet is drawn.


## Opening another program's file: BoundsFault in AutoRecProc (Dec 22)
Double-clicking an imported file (here a scan named *.xif) asks the registered converters
whether they recognize it (CvRegisterImpl.AutoRecognize).  The one of "Link
To Mastersoft Word For Word" (WFWLinkImpl.AutoRecProc) runs `/wfw/WFWAutoRec FILE` through
a pipe, reads four bytes, a big-endian number (format << 4 | version), and raises BoundsFault
when it is above 65535.  WFWAutoRec printf()s two lines and write(2)s the number to
descriptor 1.  Under Solaris stdio the lines stay in the buffer until exit, so the number is
first in the pipe; the runtime flushed stdout after every printf, GlobalView took "rc =" for
the number, and any file that got this far would end the session, whatever its type.  Now
printed text stays in the buffer when stdout is a pipe (`runtime/rt_stdout.h`), as on
Solaris; terminals and log files still get it at once.  setbuf(stdout, NULL) is honoured.

A file named *.xif gets the "XIF Document" icon, and the Converter Options sheet offers XIF
Document to GlobalView Document.  That XIF is the interchange format that begins with
"MDI/4.0" to "MDI/6.0" (XIF Basics, CheckVersion; also what the w4w* filters write), and
such a file converts and opens.  A Xerox Image File has the same suffix but is a TIFF: with
XIF Document as the source, Start ends without a document or a message.  With Override System
Choice and TIFF as the source, the destination is GlobalView Paint Color Canvas and an
ordinary (uncompressed gray) TIFF opens as a canvas; one named *.tif gets TIFF without the
override.  The scan of this report uses compression 34667 (XIFF 3.0 tokens), which nothing in
GVX reads, and gives a blank canvas.

The Mastersoft filters import bsearch, memchr, strcspn, modf, _fpsetround and _fpsetsticky,
which the runtime lacked (gvxport.log: "has no native implementation yet"): the RTF reader
w4w19f ended with status 1 and an empty file.
