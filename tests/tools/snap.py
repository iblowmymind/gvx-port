#!/usr/bin/env python3
"""snap.py take OUT DIR...   - record every path under the DIRs (type, mode, uid:gid, size, sha1, link target)
   snap.py diff OLD NEW    - print added / removed / modified paths, grouped"""
import hashlib, json, os, stat, sys

def take(out, dirs):
    rec = {}
    for top in dirs:
        for d, ds, fs in os.walk(top):
            for n in ds + fs:
                p = os.path.join(d, n)
                try:
                    st = os.lstat(p)
                except OSError:
                    continue
                e = {'m': oct(st.st_mode & 0o7777), 'o': '%d:%d' % (st.st_uid, st.st_gid)}
                if stat.S_ISLNK(st.st_mode):
                    e['t'] = 'l'; e['to'] = os.readlink(p)
                elif stat.S_ISDIR(st.st_mode):
                    e['t'] = 'd'
                elif stat.S_ISREG(st.st_mode):
                    e['t'] = 'f'; e['s'] = st.st_size; e['mt'] = int(st.st_mtime)
                    h = hashlib.sha1()
                    try:
                        with open(p, 'rb') as f:
                            for b in iter(lambda: f.read(1 << 20), b''):
                                h.update(b)
                        e['h'] = h.hexdigest()
                    except OSError:
                        e['h'] = '?'
                else:
                    e['t'] = {stat.S_IFSOCK: 's', stat.S_IFIFO: 'p'}.get(stat.S_IFMT(st.st_mode), 'o')
                rec[p] = e
    json.dump(rec, open(out, 'w'))
    print(out, len(rec), 'paths')

def diff(a, b):
    A = json.load(open(a)); B = json.load(open(b))
    add = sorted(set(B) - set(A)); rem = sorted(set(A) - set(B))
    mod = sorted(p for p in set(A) & set(B) if {k: v for k, v in A[p].items() if k != 'mt'} != {k: v for k, v in B[p].items() if k != 'mt'})
    # collapse added paths under an added directory
    def collapse(paths, R):
        out = []; cur = None
        for p in paths:
            if cur and p.startswith(cur + '/'):
                out[-1][1] += 1; continue
            out.append([p, 0]); cur = p if R[p]['t'] == 'd' else None
        return out
    print('ADDED %d' % len(add))
    for p, n in collapse(add, B):
        e = B[p]; print('  +', e['t'], e['m'], e['o'], p, ('(+%d inside)' % n) if n else e.get('s', e.get('to', '')))
    print('REMOVED %d' % len(rem))
    for p, n in collapse(rem, A):
        print('  -', A[p]['t'], p, ('(+%d inside)' % n) if n else '')
    print('MODIFIED %d' % len(mod))
    for p in mod:
        x, y = A[p], B[p]
        ch = [k for k in ('t', 'm', 'o', 's', 'h', 'to') if x.get(k) != y.get(k)]
        print('  *', y['t'], p, ' '.join('%s:%s->%s' % (k, x.get(k), y.get(k)) for k in ch if k != 'h') + (' content' if 'h' in ch else ''))

if sys.argv[1] == 'take':
    take(sys.argv[2], sys.argv[3:])
else:
    diff(sys.argv[2], sys.argv[3])
