# GlobalView for X Port

Xerox GlobalView for X Windows was the ViewPoint/GlobalView software that was written in Mesa ported to the Portable Common Runtime (PCR) to run on UNIX systems.

This project aims to run it natively on Linux and macOS, x86-64 and arm64 by
translating every SPARC program and every loadable application module into C and compiling
it. A small runtime then provides the Solaris system calls, signals, STREAMS and XNS networking. A release can be built from the original CD-ROM images (`build.sh`), or installed prebuilt.

## Requirements

* **Linux**: On Debian/Ubuntu:
  `sudo apt install clang python3 curl libarchive-tools x11-utils x11-xserver-utils xfonts-75dpi xfonts-100dpi libx11-dev libxau-dev`
* **macOS**: Xcode command line tools (`xcode-select --install`), Python 3 and
  [XQuartz](https://www.xquartz.org).
* A prebuilt release needs only the X utilities (`x11-utils`, `x11-xserver-utils` and the
  75/100 dpi fonts on Linux; XQuartz on macOS).  Python 3 is needed to build only (the mock
  install and the CD handling in `mock/`); an installed release has no Python and no shell
  scripts of its own.
* A GlobalView for X license.dat file, without it it will run in a 6-day grace period. After the grace period programs will no longer start.

## Installation

### Installing a prebuilt release

The [Releases](https://github.com/iblowmymind/gvx-port/releases) page has GlobalView
already translated for Linux x86-64, macOS arm64 (Apple silicon) and macOS x86-64.  No
compiler is needed:

```sh
tar xzf gvx-port-<version>-<platform>.tar.gz
cd gvx-port-<version>-<platform>
./install.sh
```

`install.sh` runs the release's own `gvxctl release add`: it checks every file of the
release, installs it in `~/GlobalView` (or `--prefix DIR`), asks whether to install the
Shared Document Services, whether this is a standalone or networked installation, and for a
license file, and offers to put `~/GlobalView/bin` (with `startgvx` and `gvxctl`) on your
PATH.  The answers can be given instead: `--sds yes|no`, `--standalone yes|no`,
`--license FILE` or `--no-license`, `--path yes|no`, `--yes` for the defaults.  The package
itself can also be given to an installed gvxctl: `gvxctl release add gvx-port-<version>-<platform>.tar.gz`.

### Building from source

You need the GlobalView CD-ROMs (the build downloads the 2.1 and 2.3.3 images
from Bitsavers if you do not have them) and a license file.

```sh
git clone https://github.com/iblowmymind/gvx-port && cd gvx-port
./build.sh
```

`build.sh` makes the same thing a prebuilt release holds, in `build/`:

1. fetches and extracts the CDs,
2. installs 2.1 + the 2.3.3 upgrade,
3. translates GVX into native code (this takes a while: about an hour on a 4-core machine),
4. runs `build/install.sh`, which asks the questions above (`--no-install` stops before
   this; the `install.sh` options can be given to `build.sh`).

Running it again rebuilds only what changed in the sources.  The version is in the
`VERSION` file; a build from a git checkout with uncommitted changes is version
`X.Y.Z+dirty`.

## Updating, releases and backups

An install keeps its releases side by side in `~/GlobalView/releases`, read-only, and your
settings and data apart from them (`config/`, `data/`).  Updating adds the new release and
switches to it; nothing of yours is changed, and switching back works the same way.  The
session has to be stopped.

```sh
./install.sh                          # in the newer package: release add + release use
gvxctl release add PACKAGE.tar.gz     # or add a release (a package or build/) ...
gvxctl release use ID                 # ... and switch to it
gvxctl release list                   # the installed releases; * is the current one
gvxctl release remove ID              # delete a release that is not the current one
gvxctl backup create [NAME]           # config/ and data/ in backups/<time>-<release>[-NAME].tar.gz
gvxctl backup list
gvxctl backup restore NAME            # the present config/ and data/ go to backups/pre-restore-<time>/
gvxctl doctor                         # check the install and the current release
gvxctl license FILE                   # install a license file
```

From source: `git pull` and `./build.sh`.  Installs made before the release layout
(`~/GlobalView/root`) are not converted: install afresh.

## Usage

```sh
startgvx [-display host:n] [switches]   # start GlobalView
```

| Flag | Description |
|---|---|
| (none) | Start GlobalView on `$DISPLAY` (macOS: XQuartz is started when `DISPLAY` is not set) |
| `-display host:n` | Use this X display instead of `$DISPLAY` |
| `-cleanup` | End the session and everything it started (the same as `gvxctl stop`) |
| `-reset` | Clean up behind a crashed GlobalView |
| `-quit` | Terminate a suspended GlobalView |
| `-status` | Show the current GlobalView status |
| `-terminate` | Terminate GlobalView and write an `XWSCrashSummary` with full thread stacks |
| `-version` | Show the GlobalView version |
| `-help`, `-usage` | GlobalView's own summary of these flags and switches |
| `-fileservice` | Administration of the SDS File Service (`58adm`; `gvxctl fileservice`); without a running session the network services are started for it |
| `-services [server/service]` | Services Executive of the SDS Clearinghouse, Mail and Print Services (`gvxctl services`); GlobalView has to be running |

`startgvx` is `gvxctl start`.  `gvxctl stop` ends a session (`--force` without waiting for it), `gvxctl status` tells whether one is running and cleans up behind one that was killed, `gvxctl sh` is a shell with GlobalView's view of the file system, `gvxctl version` names the release, and `gvxctl config default | check | show` prints the default settings, checks yours, or prints every setting in effect.  GlobalView, gvxctl and the installer do not run as root.

Startup switches are single letters given together without a dash, for example `startgvx Nz`. They are case sensitive and all default to off:

| Switch | Description |
|---|---|
| `c` | Do not run auto-run Common applications |
| `s` | Do not run auto-run Services applications |
| `w` | Do not run auto-run Workstation applications |
| `N` | Do not run any auto-run applications |
| `V` | Bring up the Workstation Administration option sheet before logon |
| `l` | Empty the Basic Icons folder during startup |
| `r` | Allow multiple instances of applications (development only) |
| `d` | Debugging log to the terminal instead of `pcr.log`; no crash summaries |
| `A` | Write full thread stacks in `XWSCrashSummary` |
| `z` | Turn off the confirmation for these switches |

### Set up as a Services server

Log on with a local workstation account, open the Network Initialization Utility from the desktop menu and initialize the first Clearinghouse.  This takes about 20 minutes; when the sheet turns read-only, quit and start GlobalView again.

### Networking

`xnskernel` connects GlobalView's XNS stack to one of two networks, chosen in `config/gvx-port.toml` under your GlobalView installation directory (`~/GlobalView` by default). The installer writes this file with the defaults and comments and an upgrade keeps yours; `gvxctl config check` tests a change and `gvxctl config show` prints every setting in effect:

- `nethub` (the default): a virtual Ethernet over TCP with the protocol of the [Dodo](https://github.com/devhawala/dodo) project's NetHub (each frame is a 2-byte big-endian length and the frame; the hub sends it to every other client).  The port bundles a hub: `startgvx` starts it on `127.0.0.1:3333`, or joins as a client when another install's hub already has the port, so the installs on one computer share a network.  `server = "off"` makes an install a client only, for example of a hub on another computer.
- `pcap`: raw Ethernet on a host interface through libpcap (Npcap is the same interface). XNS frames (Ethernet type 0x0600) are captured from and sent on the interface, so GlobalView talks to real XNS machines and to other GVX instances on the same Ethernet.

```toml
[network]
backend = "nethub"          # or "pcap"

[xns]
domain = "Home"             # the default Clearinghouse domain
organization = "Xerox"      # and organization

[pcap]
interface = "en0"           # default: the first interface that is up and not loopback

[nethub]
host = "localhost"
port = 3333
server = "on"               # start the bundled hub when the port is free; "off": client only
listen = "127.0.0.1"        # the address the bundled hub listens on
max_frame = 1024            # longer frames are not sent; 1514 for hubs that forward full frames
```

The `pcap` backend needs read/write access to `/dev/bpf*` on macOS (for example Wireshark's ChmodBPF) or `CAP_NET_RAW` or root and libpcap installed on Linux. The interface is opened promiscuous so pcap might not work on Wi-Fi. If the backend cannot start, `startgvx` stops with the error. `standalone = true` under `[session]` runs without XNS networking.

The same file holds the other settings: `[session]` (SDS, default boot switches, keyboard, time zone), `[display]` (display, x8proxy, window size), `[printing]` (what happens to a printed page), `[vfs]` (host directories GlobalView may see besides your home directory) and `[debug]`.

### Printing

You may either use the Local Printer (emulated LJ3, uses Interpress fonts, makes a PDF) or a UNIX Printer (uses PostScript fonts, worse quality; GlobalView_PDF makes a PDF with Ghostscript, a host printer named in `[printing] printer` gets the PostScript).

**The local printer is recommended.**

To set it up:
1. Download the GVX 2.1 ISO from BitSavers and mount it.
2. Copy the Local Printer device from Workstation > Local Devices to your desktop
3. Right click it and choose Printer File Directory, navigate to FNT. Click "Edit Directory".
4. On a "Window to UNIX File System", PROP'S and enter the path to the mounted ISO.
5. Open it and navigate to "InterpressPrinterFonts".
6. From the root of the folder and all the subfolders, copy all the files (except the YMTRANS.TBL's) into the FNT dir.
7. Click "Save Directory" and wait for "Font processing completed." on the Printing System Administration window.
8. You may now print documents to the emulated LJ3.  Each job becomes a PDF in `data/port-services/print-jobs` under the installation directory; `[printing] action` says what happens next: `open` (the Linux default: your PDF viewer), `dialog` (the macOS default: the system print dialog), `save` (moved to your Desktop) or `lp` (printed with the host's `lp`).  You may also customize the paper size from Printer Media tab of Printing System Administration.

### Keyboard

The default keyboard mapping is for a US English keyboard.

| PC key | GlobalView key |
|---|---|
| F1 | CENTER |
| F2 | BOLD |
| F3 | ITALIC |
| F4 | CASE |
| F5 | STRIKEOUT |
| F6 | UNDERLINE |
| F7 | SUPER/SUB |
| F8 | LARGER/SMALLER |
| F9 | MARGINS |
| F10 | FONT |
| F11 | OPEN |
| F12 | PROPS |
| Print Screen (Linux) / Right Cmd (Mac) | UNDO |
| Esc | STOP |
| Insert | AGAIN |
| Home | SAME |
| Page Up | COPY |
| Delete | DELETE |
| End | FIND |
| Page Down | MOVE |
| Right Ctrl | DEF/EXP |
| Left&Right Alt | KEYBOARD |
| Left | CURSOR LEFT |
| Up | CURSOR UP |
| Down | CURSOR DOWN |
| Right | CURSOR RIGHT |
| Keypad Enter | SKIP/NEXT |
| Pause | ESC (for VT) |

## Documentation

See [docs/NOTES.md](docs/NOTES.md) for engineering notes about the translator
(`translator/`), the Solaris/PCR runtime, the XNS STREAMS host, the X proxy, printing, the
install layout (read-only releases seen through `libgvxvfs`, `gvxctl`, virtual
credentials), releases, upgrades and backups, the tests and the macOS port.

## License

The port itself and the custom code in this repository is licensed under the MIT license, see [LICENSE](/LICENSE).

Xerox GlobalView for X Windows is proprietary software, © Xerox Corporation and XSoft. "Xerox", "XSoft" and "GlobalView" are trademarks of Xerox Corporation. This project is not affiliated with or endorsed by Xerox.

`gvxctl/xkbtables.h` holds keycode tables taken from the X.Org xkeyboard-config project, distributed under its own permissive license; see [gvxctl/xkb.COPYING](/gvxctl/xkb.COPYING).