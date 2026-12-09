#!/usr/bin/env python3
"""Print the ABI stamp for cached native translations.

Cached executables link the runtime statically, and cached modules depend on the
translator's generated-code interface, so either kind of cache entry is invalid when
one of these inputs changes.  This is deliberately narrower than RELEASE_ABI: xnskernel
and install-time tools do not affect cached translations.
"""
import hashlib, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)


def files():
    pats = [
        os.path.join(REPO, 'translator', '*.py'),
        os.path.join(REPO, 'runtime', '*.[chS]'),
    ]
    import glob
    out = []
    for pat in pats:
        out.extend(glob.glob(pat))
    out.extend(os.path.join(REPO, 'tools', n) for n in
               ('cache_abi.py', 'hostcc.py', 'modport.py', 'prebuild_ns.py'))
    return sorted(set(out))


def abi():
    h = hashlib.sha1()
    for p in files():
        h.update(os.path.relpath(p, REPO).encode() + b'\0')
        with open(p, 'rb') as f:
            h.update(f.read())
    return h.hexdigest()


if __name__ == '__main__':
    sys.stdout.write(abi() + '\n')
