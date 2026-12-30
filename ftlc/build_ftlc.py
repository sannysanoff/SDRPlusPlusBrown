#!/usr/bin/env python3
"""Build the SDR++ client side with ftlc.

Reads the CMake compile_commands.json produced by the clang configuration
(build_ftlc), rewrites each compile command's flags for ftlc, compiles the
client objects with ftlc, and links them with ftlc. The shim server itself is
built with clang by CMake (it dlopens the real libraries).
"""
import glob, json, os, shlex, subprocess, sys, concurrent.futures

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
BUILD = os.path.join(REPO, 'build_ftlc')
OUT = os.path.join(REPO, 'build_ftlc_ftlc')

SKIP_DIRS = ('/shlibs/server/',)
FTLC_INC = os.path.join(REPO, 'shlibs', 'client', 'ftlc_include')

# Extra targets (test runners, CLIs, alternate static libs) that CMake also
# emits compile commands for but that must not end up in the single image.
SKIP_TARGETS = {
    'compat_dl', 'compat_str', 'conv_find_optim_poly',
    'conv_find_optim_poly_annealing', 'convolutional_shim_test_runner',
    'convolutional_test_runner', 'dabplus_decoder_cli', 'error_sim',
    'error_sim_shim', 'faad_cli', 'faad_drm', 'faad_drm_fixed',
    'faad_fixed', 'fec_shim_shared', 'fec_shim_static', 'libsyn123',
    'mbe-shared', 'reed_solomon_shim_interop_test_runner',
    'reed_solomon_test_runner', 'rs_find_primitive_poly',
    'sondedump', 'tinycw_cli',
}

# Only the itpp objects actually pulled in by the BCH code used by
# ch_extravhf_decoder; skipping the rest avoids compiling unrelated itpp
# modules and their BLAS/LAPACK/bessel dependencies.
ITPP_NEEDED = {
    'base/algebra/inv.cpp',
    'base/algebra/schur.cpp',
    'base/binary.cpp',
    'base/converters.cpp',
    'base/copy_vector.cpp',
    'base/itassert.cpp',
    'base/mat.cpp',
    'base/matfunc.cpp',
    'base/specmat.cpp',
    'base/vec.cpp',
    'comm/bch.cpp',
    'comm/galois.cpp',
}

def translate(e):
    toks = shlex.split(e['command'])
    out = ['-I' + FTLC_INC]
    src = None
    out_path = None
    saw_opt = False
    i = 1
    while i < len(toks):
        t = toks[i]
        if t == '-o':
            out_path = toks[i + 1]; i += 2; continue
        if t in ('-arch', '-isysroot', '-mmacosx-version-min', '-target', '--target', '-MF', '-MT', '-MQ', '-framework', '-weak_framework', '-Xclang'):
            i += 2; continue
        if t in ('-F', '-iframework', '-I', '-D', '-isystem', '-iquote'):
            if t in ('-F', '-iframework'):
                i += 2; continue
            out.append(t); out.append(toks[i + 1]); i += 2; continue
        if t in ('-c',):
            out.append(t); i += 1; continue
        if t.startswith('-O'):
            saw_opt = True; i += 1; continue
        if t.startswith('-I') or t.startswith('-D') or t.startswith('-std=') or t == '-g' or t.startswith('-U'):
            out.append(t); i += 1; continue
        if t.startswith('-'):
            i += 1; continue
        src = t
        i += 1
    obj = os.path.join(OUT, 'obj', (out_path or os.path.basename(src) + '.o').replace('CMakeFiles/', '').replace('/', '_'))
    if os.path.basename(src) == 'dab_viterbi_decoder.cpp':
        out.append('-D__ARCH_X86__')
    prelude = []
    if src.endswith(('.cpp', '.cc', '.cxx', '.mm')):
        prelude = ['-include', os.path.join(FTLC_INC, 'ftlc_prelude.h')]
    cmd = ['ftlc'] + (['-Os'] if saw_opt else []) + (['-g'] if os.environ.get('FTLC_DBG') else []) + prelude + out + ['-o', obj, src]
    return cmd, obj, src

def run_one(item):
    cmd, obj, src = item
    os.makedirs(os.path.dirname(obj), exist_ok=True)
    r = subprocess.run(cmd, cwd=BUILD, capture_output=True, text=True)
    return (src, r.returncode, (r.stdout + r.stderr)[-4000:])

def main():
    cc = json.load(open(os.path.join(BUILD, 'compile_commands.json')))
    items = []
    import re
    for e in cc:
        f = e['file']
        if any(d in f for d in SKIP_DIRS):
            continue
        m = re.search(r'CMakeFiles/([^/]+)\.dir', e.get('output', ''))
        target = m.group(1) if m else ''
        if target in SKIP_TARGETS:
            continue
        if '/libcorrect/' in f and not ('correct-reed-solomon.dir' in e['output'] or 'correct-convolutional.dir' in e['output']):
            continue
        if f.endswith('.m') or f.endswith('.S') or f.endswith('.s'):
            continue
        if target == 'noise_reduction_logmmse' and os.path.basename(f) == 'omlsa_mcra.cpp':
            continue
        if '/itpp/itpp/' in f:
            rel = f.split('/itpp/itpp/', 1)[1]
            if rel not in ITPP_NEEDED:
                continue
        items.append(translate(e))
    # LAME is built at configure time by a nested CMake project in
    # build_ftlc/libmp3lame-CMAKE; ftlc cannot link its prebuilt archive, so
    # compile the same sources here.
    lame_root = os.path.join(BUILD, 'libmp3lame-CMAKE', 'libmp3lame-CMAKE-root')
    if os.path.isdir(lame_root):
        lame_defs = ['-DHAVE_STDINT_H', '-DHAVE_MPGLIB', '-DDECODE_ON_THE_FLY',
                     '-DUSE_FAST_LOG', '-DTAKEHIRO_IEEE754_HACK', '-DSTDC_HEADERS',
                     '-Dieee754_float32_t=float']
        lame_includes = ['-I' + os.path.join(lame_root, 'include'), '-I' + lame_root,
                         '-I' + os.path.join(lame_root, 'libmp3lame'),
                         '-I' + os.path.join(lame_root, 'mpglib'),
                         '-I' + os.path.join(BUILD, 'libmp3lame-CMAKE', 'build')]
        for sub in ('libmp3lame', 'libmp3lame/vector', 'mpglib'):
            for src in sorted(glob.glob(os.path.join(lame_root, sub, '*.c'))):
                obj = os.path.join(OUT, 'obj', 'lame_' + sub.replace('/', '_') + '_' + os.path.basename(src) + '.o')
                cmd = ['ftlc', '-Os', '-c'] + lame_defs + lame_includes + ['-o', obj, src]
                items.append((cmd, obj, src))

    print(f'{len(items)} client translation units')
    os.makedirs(os.path.join(OUT, 'obj'), exist_ok=True)
    fails = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=8) as ex:
        for src, rc, log in ex.map(run_one, items):
            if rc != 0:
                fails += 1
                print(f'FAIL {src}')
                print(log)
    if fails:
        print(f'{fails} compile failures')
        return 1
    objs = [it[1] for it in items]
    exe = os.path.join(OUT, 'sdrpp')
    r = subprocess.run(['ftlc'] + objs + ['-o', exe], cwd=BUILD, capture_output=True, text=True)
    print(r.stdout[-2000:])
    print(r.stderr[-8000:])
    print('link rc', r.returncode)
    return r.returncode

if __name__ == '__main__':
    sys.exit(main())
