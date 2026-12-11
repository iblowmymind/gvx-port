#!/usr/bin/env python3
"""
build.py - translate a SPARC/Solaris ELF executable and build the native (Linux or macOS) binary.

  build.py <sparc-elf> <out-binary> [--work DIR] [--jobs N] [--opt -O2]

The original image bytes are linked into the output (data/rodata/text are needed
at their guest addresses); code runs only as translated C.
"""
import argparse, os, subprocess, sys, time, hashlib, concurrent.futures

HERE = os.path.dirname(os.path.abspath(__file__))
RT = os.path.join(os.path.dirname(HERE), 'runtime')
VFS = os.path.join(os.path.dirname(HERE), 'vfs')
sys.path.insert(0, os.path.join(os.path.dirname(HERE), 'tools'))
import hostcc
RT_SRC = ['rt_core.c', 'rt_signals.c', 'sol_syscall.c', 'rt_imports.c', 'rt_libc.c', 'rt_modules.c', 'rt_debug.c', 'rt_xnsdev.c', 'rt_tli.c',
          'rt_fs.c', 'rt_shm.c']
# libgvxvfs: the guest's view of the file system (vfs/), linked into every program
VFS_SRC = ['vfs.c', 'vfs_index.c', 'vfs_disk.c', 'sha256.c', 'sha1.c', 'layout.c', 'exec.c', 'pidreg.c', 'accounts.c']


def gen_stamp(elf):
    """what the generated C depends on: the program and the translator"""
    h = hashlib.sha1()
    with open(elf, 'rb') as f:
        h.update(f.read())
    for n in sorted(os.listdir(HERE)):
        if n.endswith('.py') and n != 'build.py':
            with open(os.path.join(HERE, n), 'rb') as f:
                h.update(n.encode() + f.read())
    return h.hexdigest()


def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        sys.stderr.write(' '.join(cmd) + '\n' + r.stdout + r.stderr)
        raise SystemExit(1)
    return r


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('elf')
    ap.add_argument('out')
    ap.add_argument('--work')
    ap.add_argument('--jobs', type=int, default=os.cpu_count())
    ap.add_argument('--opt', default='-O2')
    ap.add_argument('--cc', default=os.environ.get('CC', 'clang'))
    ap.add_argument('--max-per-file', type=int, default=20000)
    a = ap.parse_args()
    work = a.work or (a.out + '.build')
    gen = os.path.join(work, 'gen')
    obj = os.path.join(work, 'obj')
    os.makedirs(obj, exist_ok=True)
    t0 = time.time()
    stamp = gen_stamp(a.elf) + f' {a.max_per_file}'
    stampf = os.path.join(gen, '.stamp')
    if os.path.exists(stampf) and open(stampf).read() == stamp:
        print('translation up to date')
    else:
        if os.path.exists(stampf):
            os.unlink(stampf)
        run([sys.executable, '-I', os.path.join(HERE, 'sparc2c.py'), a.elf, gen, '--max-per-file', str(a.max_per_file)])
        with open(stampf, 'w') as f:
            f.write(stamp)
        print(f'translated in {time.time() - t0:.1f}s')
    with open(os.path.join(gen, 'image.S'), 'w') as f:
        f.write(hostcc.image_asm(a.elf))
    srcs = sorted(os.path.join(gen, f) for f in os.listdir(gen) if f.endswith('.c') or f.endswith('.S'))
    srcs += [os.path.join(RT, f) for f in RT_SRC] + [os.path.join(VFS, f) for f in VFS_SRC]
    cflags = [a.opt, '-g0', '-fno-strict-aliasing', '-fwrapv', '-w', '-I', RT, '-I', VFS, '-I', gen,
              '-fno-stack-protector', '-fomit-frame-pointer'] + hostcc.x11_cflags() + os.environ.get('GVX_CFLAGS', '').split()

    # the runtime's and libgvxvfs's objects are the same for every program: with
    # GVX_RTOBJ=DIR they are compiled once there and shared
    shared = os.environ.get('GVX_RTOBJ')
    if shared:
        os.makedirs(shared, exist_ok=True)
    lib_hdrs = [os.path.join(RT, h) for h in os.listdir(RT) if h.endswith('.h')] + \
               [os.path.join(VFS, h) for h in os.listdir(VFS) if h.endswith('.h')]

    def comp(src):
        lib = src.startswith(RT) or src.startswith(VFS)
        odir = shared if lib and shared else obj
        prefix = 'vfs_' if src.startswith(VFS) else ''
        o = os.path.join(odir, prefix + os.path.basename(src).replace('/', '_') + '.o')
        deps = [src] + (lib_hdrs if lib else [os.path.join(RT, 'cpu.h')])
        if not lib and os.path.exists(os.path.join(gen, 'decls.h')):
            deps.append(os.path.join(gen, 'decls.h'))
        if os.path.exists(o) and all(os.path.getmtime(o) > os.path.getmtime(d) for d in deps):
            return o
        opt = cflags if not lib else [x if x != a.opt else '-O2' for x in cflags] + ['-Wall', '-Wno-unused']
        if src.startswith(VFS) and sys.platform != 'darwin':
            opt = opt + ['-D_GNU_SOURCE']
        tmp = f'{o}.{os.getpid()}.tmp'
        run(hostcc.launcher() + [a.cc] + opt + ['-c', src, '-o', tmp])
        os.replace(tmp, o)
        return o
    t0 = time.time()
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as ex:
        objs = list(ex.map(comp, srcs))
    print(f'compiled {len(srcs)} files in {time.time() - t0:.1f}s')
    run([a.cc, '-o', a.out] + objs + hostcc.exe_ldflags())
    print(f'linked {a.out}')


if __name__ == '__main__':
    main()
