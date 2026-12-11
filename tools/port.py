#!/usr/bin/env python3
"""
port.py - translate the SPARC/Solaris executables of a mock-installed GVX tree into native
executables for this host, as the native twins of a release (port-root/.gvx-native).

  port.py --root TREE --native DIR --build BUILD [--only NAME ...] [--list]

TREE is not changed.  Each SPARC ELF executable TREE/<rel> is translated with
translator/build.py (working files in BUILD/<rel>.build, shared runtime objects in
BUILD/.rtobj) into DIR/<rel>; programs whose translation is up to date are kept.
GlobalView's NS volume (system/ns) is skipped: SPARC programs stored there are translated
by the exec dispatch (vfs/exec.c) or ahead of time by prebuild_ns.py.
"""
import argparse, os, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
BUILD_PY = os.path.join(os.path.dirname(HERE), 'translator', 'build.py')


def is_sparc_exec(p):
    try:
        with open(p, 'rb') as f:
            h = f.read(20)
    except OSError:
        return False
    return len(h) == 20 and h[:4] == b'\x7fELF' and h[4] == 1 and h[5] == 2 and h[16:18] == b'\x00\x02' and h[18:20] == b'\x00\x02'


def programs(root):
    for dp, dns, fns in os.walk(root):
        dns[:] = sorted(d for d in dns if not (os.path.basename(dp) == 'system' and d == 'ns'))
        for fn in sorted(fns):
            p = os.path.join(dp, fn)
            if not os.path.islink(p) and is_sparc_exec(p):
                yield os.path.relpath(p, root)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--root', required=True)
    ap.add_argument('--native', required=True)
    ap.add_argument('--build', required=True)
    ap.add_argument('--only', nargs='*')
    ap.add_argument('--list', action='store_true')
    a = ap.parse_args()
    root = os.path.abspath(a.root)
    native = os.path.abspath(a.native)
    build = os.path.abspath(a.build)
    env = dict(os.environ, GVX_RTOBJ=os.path.join(build, '.rtobj'))
    failed = 0
    for rel in programs(root):
        if a.only and os.path.basename(rel) not in a.only and rel not in a.only:
            continue
        if a.list:
            print(rel)
            continue
        src = os.path.join(root, rel)
        out = os.path.join(build, rel)
        os.makedirs(os.path.dirname(out), exist_ok=True)
        print(f'== {rel}', flush=True)
        r = subprocess.run([sys.executable, BUILD_PY, src, out, '--work', out + '.build'],
                           capture_output=True, text=True, env=env)
        if r.returncode:
            print(r.stdout + r.stderr)
            print(f'!! failed to port {rel}')
            failed += 1
            continue
        dst = os.path.join(native, rel)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copyfile(out, dst + '.new')
        os.chmod(dst + '.new', 0o755)
        os.replace(dst + '.new', dst)
    if failed:
        print(f'port.py: {failed} program(s) failed')
        sys.exit(1)


if __name__ == '__main__':
    main()
