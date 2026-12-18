"""Gamebryo 1.2.2 for the modern build: the engine source ported to the installed compiler, x64 and x86.

The game was linked against Gamebryo 1.1.2, which exists only as x86 VC7.1 libraries. The modern
build needs an engine the installed compiler can build for x64, and the nearest source is 1.2.2
(third_party/gamebryo-1.2.2/source, checked in as it came). The source stays as it is; what this
project adds is a patch beside it, third_party/gamebryo-1.2.2/port.patch.

    python tools/gamebryo/port.py prepare [--force]   copy the libraries the game links to build/gamebryo/src
                                                      and apply the patch
    python tools/gamebryo/port.py check [--x86] [--lib L] [--sites]
                                                      compile everything syntax-only and tally the errors;
                                                      pointer truncations (C4311, C4312, C4302) are errors
    python tools/gamebryo/port.py diff                rewrite the patch from the working copy
    python tools/gamebryo/port.py build [--x86]       compile and archive -> build/gamebryo/<arch>/<Lib>.lib
    python tools/gamebryo/port.py includes            the include directories, one per line

Which files make up a library, and its defines and include directories, come from its VC7.1 project
(the Release configuration; the DX9 one for the shader libraries), so nothing here lists files.
"""
import collections, difflib, glob, os, re, shutil, subprocess, sys
import xml.etree.ElementTree as ET

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), 'pirlib'))
import paths

PRISTINE = os.path.join(paths.ROOT, 'third_party', 'gamebryo-1.2.2', 'source')
WORK = os.path.join(paths.BUILD, 'gamebryo', 'src')
PATCH = os.path.join(paths.ROOT, 'third_party', 'gamebryo-1.2.2', 'port.patch')
# library -> (directory under the source root, project configuration)
LIBS = collections.OrderedDict([
    ('NiSystem', ('CoreLibs/NiSystem', 'Release|Win32')),
    ('NiMain', ('CoreLibs/NiMain', 'Release|Win32')),
    ('NiAnimation', ('CoreLibs/NiAnimation', 'Release|Win32')),
    ('NiCollision', ('CoreLibs/NiCollision', 'Release|Win32')),
    ('NiParticle', ('CoreLibs/NiParticle', 'Release|Win32')),
    # the pre-NiPSys particle classes (NiParticleSystemController and its modifiers): the game's effect NIFs use them
    # and the image links them (1.1.2's NiOldParticle.lib)
    ('NiOldParticle', ('CoreLibs/NiOldParticle', 'Release|Win32')),
    ('NiDX9Renderer', ('CoreLibs/NiDX9Renderer', 'Release|Win32')),
    ('NSBShaderLib', ('ToolLibs/D3DShaderLibs/NSBShaderLib', 'DX9 Release|Win32')),
    ('NiBinaryShaderLib', ('ToolLibs/D3DShaderLibs/NiBinaryShaderLib', 'DX9 Release|Win32')),
    ('NiD3DXEffectShaderLib', ('ToolLibs/D3DShaderLibs/NiD3DXEffectShaderLib', 'DX9 Release|Win32')),
])
LANG = ['/nologo', '/c', '/permissive', '/std:c++17', '/Zc:strictStrings-', '/EHs-c-', '/GR-',
        '/D_CRT_SECURE_NO_WARNINGS', '/D_HAS_EXCEPTIONS=0', '/wd4996',
        # the x64 questions, as errors: a pointer cut down to 32 bits, or made from 32
        '/W2', '/we4311', '/we4312', '/we4302']
OPT = ['/O2', '/MT', '/Zi', '/Gy', '/Gw', '/fp:fast']


def vcenv(arch):
    vswhere = os.path.join(os.environ.get('ProgramFiles(x86)', r'C:\Program Files (x86)'),
                           'Microsoft Visual Studio', 'Installer', 'vswhere.exe')
    root = subprocess.run([vswhere, '-latest', '-prerelease', '-products', '*', '-property', 'installationPath'],
                          capture_output=True, text=True).stdout.strip().splitlines()[0]
    bat = os.path.join(root, 'VC', 'Auxiliary', 'Build', 'vcvars64.bat' if arch == 'x64' else 'vcvars32.bat')
    out = subprocess.run('"%s" >nul 2>&1 && set' % bat, shell=True, capture_output=True, text=True).stdout
    env = {}
    for line in out.splitlines():
        k, _, v = line.partition('=')
        if k:
            env[k] = v
    return env


def project(root, lib):
    """-> (source files, defines, include directories) of a library, from its VC7.1 project."""
    sub, config = LIBS[lib]
    d = os.path.join(root, *sub.split('/'), 'Win32', 'VC71')
    proj = glob.glob(os.path.join(d, '*.vcproj'))[0]
    tree = ET.parse(proj)
    files = []
    for f in tree.iter('File'):
        rel = f.get('RelativePath')
        if not rel.lower().endswith('.cpp'):
            continue
        skip = False
        for fc in f.findall('FileConfiguration'):
            if fc.get('Name') == config and (fc.get('ExcludedFromBuild') or '').upper() == 'TRUE':
                skip = True
        path = os.path.normpath(os.path.join(d, rel))
        if not skip and not os.path.basename(path).lower().endswith('pch.cpp') and os.path.exists(path):
            files.append(path)
    defs, incs = [], []
    for c in tree.iter('Configuration'):
        if c.get('Name') != config:
            continue
        for t in c.findall('Tool'):
            if t.get('Name') == 'VCCLCompilerTool':
                defs = [x for x in re.split(r'[;,]', t.get('PreprocessorDefinitions') or '') if x]
                incs = [os.path.normpath(os.path.join(d, x)) for x in re.split(r'[;,]', t.get('AdditionalIncludeDirectories') or '') if x]
    return sorted(files), defs, incs


def include_dirs(root):
    """Every header directory of the libraries. The shader libraries' projects expect the
    installed SDK's flat Include folder; this list stands in for it."""
    out = []
    for lib, (sub, _) in LIBS.items():
        _, _, incs = project(root, lib)
        d = os.path.join(root, *sub.split('/'))
        for i in incs + [d, os.path.join(d, 'Win32'), os.path.join(d, 'DX9')]:
            if i not in out and os.path.isdir(i):
                out.append(i)
    return out


def cl(env, flags, files, cwd):
    exe = shutil.which('cl', path=env.get('PATH') or env.get('Path'))
    rsp = os.path.join(cwd, 'files.rsp')
    with open(rsp, 'w') as f:
        f.write('\n'.join('"%s"' % x for x in files))
    return subprocess.run([exe] + flags + ['@' + rsp], env=env, capture_output=True, text=True, cwd=cwd)


def setup(arch, root):
    env = vcenv(arch)
    env['INCLUDE'] = env['INCLUDE'] + ';' + os.path.join(paths.D3DX, 'include')   # after the installed SDK: d3dx9.h
    return env


def errors(text):
    return re.findall(r'^(.*?)\((\d+)(?:,\d+)?\)\s*:\s*(?:fatal )?error (C\d+): (.*)$', text, re.M)


def cmd_prepare(args):
    if os.path.isdir(WORK):
        if '--force' not in args:
            sys.exit('%s exists (unsaved edits? run diff first); --force replaces it' % WORK)
        shutil.rmtree(WORK)
    for lib, (sub, _) in LIBS.items():
        shutil.copytree(os.path.join(PRISTINE, *sub.split('/')), os.path.join(WORK, *sub.split('/')),
                        ignore=shutil.ignore_patterns('PS2'))
    if os.path.exists(PATCH):
        r = subprocess.run(['git', 'apply', '--whitespace=nowarn', '-p1', '--directory',
                            os.path.relpath(WORK, paths.ROOT).replace('\\', '/'), PATCH],
                           cwd=paths.ROOT, capture_output=True, text=True)
        if r.returncode:
            sys.exit('patch failed:\n' + r.stderr)
        print('patch applied')
    print('-> %s' % WORK)


def cmd_diff(args):
    out, n = [], 0
    found = []
    for dirpath, _, names in os.walk(WORK):
        for name in names:
            found.append(os.path.relpath(os.path.join(dirpath, name), WORK))
    # by path component, the same order on every file system
    for rel in sorted(found, key=lambda r: r.replace('\\', '/').split('/')):
        name = os.path.basename(rel)
        w = os.path.join(WORK, rel)
        p = os.path.join(PRISTINE, rel)
        if not name.lower().endswith(('.cpp', '.h', '.inl')):
            continue
        # a file the project adds (no original) goes in as a new file
        a, b = (open(p, 'rb').read() if os.path.exists(p) else b''), open(w, 'rb').read()
        if a == b:
            continue
        al, bl = a.decode('latin1').splitlines(True), b.decode('latin1').splitlines(True)
        r = rel.replace('\\', '/')
        out.extend(difflib.unified_diff(al, bl, 'a/' + r if a else '/dev/null', 'b/' + r, n=3))
        if not out[-1].endswith('\n'):
            out[-1] += '\n\\ No newline at end of file\n'
        n += 1
    os.makedirs(os.path.dirname(PATCH), exist_ok=True)
    with open(PATCH, 'w', encoding='latin1', newline='') as f:
        f.write(''.join(out))
    print('%d files differ -> %s' % (n, PATCH))


def cmd_check(args):
    arch = 'x86' if '--x86' in args else 'x64'
    only = args[args.index('--lib') + 1] if '--lib' in args else None
    env = setup(arch, WORK)
    scratch = os.path.join(paths.BUILD, 'gamebryo', 'check')
    os.makedirs(scratch, exist_ok=True)
    allsites = set()
    for lib in ([only] if only else LIBS):
        files, defs, incs = project(WORK, lib)
        flags = LANG + ['/Zs', '/MP'] + ['/D' + d for d in defs] + ['/I' + i for i in incs + [x for x in include_dirs(WORK) if x not in incs]]
        r = cl(env, flags, files, scratch)
        errs = errors(r.stdout)
        if r.returncode and not errs:
            print(r.stdout[-2000:])
            sys.exit('%s: cl exited %d with no parsed error' % (lib, r.returncode))
        sites = sorted({(os.path.basename(e[0]), int(e[1]), e[2], e[3][:120]) for e in errs})
        lines = {(s[0], s[1]) for s in sites}
        print('%-22s %4d files  %3d error sites' % (lib, len(files), len(lines)))
        if '--sites' in args:
            seen = set()
            for fn, ln, code, msg in sites:
                if (fn, ln) not in seen:
                    seen.add((fn, ln))
                    print('    %s(%d) %s %s' % (fn, ln, code, msg))
        allsites |= lines
    print('%s: %d distinct error sites' % (arch, len(allsites)))
    return len(allsites)


def cmd_build(args):
    arch = 'x86' if '--x86' in args else 'x64'
    env = setup(arch, WORK)
    out = os.path.join(paths.BUILD, 'gamebryo', arch)
    libexe = shutil.which('lib', path=env.get('PATH') or env.get('Path'))
    for lib in LIBS:
        files, defs, incs = project(WORK, lib)
        objdir = os.path.join(out, 'obj', lib)
        os.makedirs(objdir, exist_ok=True)
        flags = LANG + OPT + ['/MP', '/Fo' + objdir + '\\', '/Fd' + os.path.join(out, lib + '.pdb')] \
            + ['/D' + d for d in defs] + ['/I' + i for i in incs + [x for x in include_dirs(WORK) if x not in incs]]
        r = cl(env, flags, files, objdir)
        if r.returncode:
            for e in errors(r.stdout)[:20]:
                print('  %s(%s): %s %s' % (os.path.basename(e[0]), e[1], e[2], e[3][:140]))
            sys.exit('%s: compile failed' % lib)
        objs = [os.path.join(objdir, os.path.splitext(os.path.basename(f))[0] + '.obj') for f in files]
        rsp = os.path.join(objdir, 'objs.rsp')
        with open(rsp, 'w') as f:
            f.write('\n'.join('"%s"' % o for o in objs))
        r = subprocess.run([libexe, '/nologo', '/OUT:' + os.path.join(out, lib + '.lib'), '@' + rsp],
                           env=env, capture_output=True, text=True)
        if r.returncode:
            print(r.stdout[-1500:])
            sys.exit('%s: lib failed' % lib)
        print('%-22s %4d objects -> %s' % (lib, len(objs), os.path.join(out, lib + '.lib')))


def main():
    args = sys.argv[1:]
    if not args:
        sys.exit(__doc__)
    c = args[0]
    if c == 'prepare':
        cmd_prepare(args)
    elif c == 'diff':
        cmd_diff(args)
    elif c == 'check':
        sys.exit(1 if cmd_check(args) else 0)
    elif c == 'build':
        cmd_build(args)
    elif c == 'includes':
        print('\n'.join(include_dirs(WORK)))
    elif c == 'props':
        # What pirates.vcxproj's modern configurations import: where the ported engine's headers and
        # libraries are. Generated, because the header directories come from the engine's projects.
        p = os.path.join(paths.BUILD, 'gamebryo', 'gamebryo.props')
        with open(p, 'w', encoding='utf-8') as f:
            f.write('<?xml version="1.0" encoding="utf-8"?>\n'
                    '<!-- Generated by tools/gamebryo/port.py props. Do not edit. -->\n'
                    '<Project xmlns="http://schemas.microsoft.com/developer/msbuild/2003">\n  <PropertyGroup>\n'
                    '    <PiratesGamebryo122Include>%s</PiratesGamebryo122Include>\n'
                    '    <PiratesGamebryo122Lib>%s\\</PiratesGamebryo122Lib>\n'
                    '    <PiratesGamebryo122Libs>%s</PiratesGamebryo122Libs>\n'
                    '  </PropertyGroup>\n</Project>\n'
                    % (';'.join(include_dirs(WORK)), os.path.join(paths.BUILD, 'gamebryo'),
                       ';'.join(l + '.lib' for l in LIBS)))
        print('-> %s' % p)
    else:
        sys.exit(__doc__)


if __name__ == '__main__':
    main()
