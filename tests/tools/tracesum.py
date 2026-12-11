#!/usr/bin/env python3
"""tracesum.py [--root DIR] LOG... - summarize a GVX_TRACE=files runtime log.

Prints, per (normalized) guest path, which process did which operation how often; then
the operations on relative paths per process, then the programs executed.  --root is the
host directory the install root was at (stripped from host paths so that they read as
guest paths).  A development aid for the session tests, not part of a release.
"""
import collections, re, sys

args = sys.argv[1:]
R = ''
if len(args) >= 2 and args[0] == '--root':
    R = args[1].rstrip('/')
    args = args[2:]
pat = re.compile(r'\[(\S+) \d+\] (\w+)\("([^"]*)"(?:, (0x[0-9a-f]+))?')
agg = collections.defaultdict(collections.Counter)
rel = collections.Counter()
ex = collections.Counter()


def norm(p):
    if R and p.startswith(R):
        p = p[len(R):] or '/'
    p = re.sub(r'/+', '/', p)
    p = re.sub(r'/system/ns/.*', '/system/ns/*', p)
    p = re.sub(r'/printingVol/.*', '/printingVol/*', p)
    p = re.sub(r'/desktops/(.).*', r'/desktops/\1*', p)
    p = re.sub(r'/newAppls/.+', '/newAppls/*', p)
    p = re.sub(r'/native/[0-9a-f]{16}-[0-9a-f]+\.so', '/native/<mod>.so', p)
    p = re.sub(r'\d{3,}', 'N', p)
    p = re.sub(r'/bwsdata/.+', lambda m: m.group(0) if len(m.group(0)) < 40 else '/bwsdata/*', p)
    return p


for fn in args:
    for line in open(fn, errors='replace'):
        m = pat.search(line)
        if not m:
            continue
        proc, op, p, fl = m.groups()
        if op == 'connect':
            continue
        if op in ('execve', 'execl', 'execv'):
            ex[(proc, norm(p))] += 1
        if not p.startswith('/'):
            rel[(proc, op)] += 1
            continue
        w = op
        if op == 'open' and fl:
            # O_WRONLY|O_RDWR|O_CREAT|O_TRUNC (Solaris 0x100, 0x200)
            w = 'open-' + ('w' if int(fl, 16) & 0x303 else 'r')
        agg[norm(p)][proc + ':' + w] += 1
for p in sorted(agg):
    print(p, ' '.join('%s=%d' % kv for kv in sorted(agg[p].items())))
print('== RELATIVE')
for k, v in sorted(rel.items()):
    print(k, v)
print('== EXEC')
for k, v in sorted(ex.items()):
    print(k, v)
