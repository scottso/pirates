#!/usr/bin/env python3
"""Release packager for the modern build: builds pirates64.exe, stages it with its runtime DLLs and packs release/Pirates64.7z.

    python build.py [-b] [-d] [--no-pdb]
    python build.py --dev [-p x64|Win32] [--debug] [--compile] [-v]
    python build.py --matching [--compile] [-v]
    python build.py --mac [-v] [-- <ninja or make arguments>]
      -b, --build     build Release|x64 first
      -d, --dir       stage release/Pirates64/ only, no archive
      --no-pdb        leave pirates64.pdb out (it ships by default)
      --dev           only build the game, for iterating and tests: build/msbuild/<platform>/<configuration>/ with its
                      DLLs and junctions to the assets (run it from there); nothing is packaged
      -p, --platform  with --dev: x64 (default) or Win32
      --debug         with --dev: the Debug configuration
      --matching      Release|Win32 with the original toolchain (cl 13.10 /GL, link 7.10 /LTCG): the gate's oracle,
                      not a game
      --compile       with --dev or --matching: compile only, no link
      --mac           the native macOS (arm64) build: macos/CMakeLists.txt into build/macos (Ninja when installed),
                      after the engine working copy is made (docs/features/macos_port.md); extra arguments go to the build
      -v              MSBuild's normal verbosity instead of minimal

The package (release/Pirates64.7z) is self-contained and unpacks straight into a Sid Meier's Pirates! install:
pirates64.exe next to the original exe, its DLLs, miles9/, the readme and the changelog (tools/package/package.py,
manifest.toml; 7-Zip in C:/Program Files/7-Zip). Nothing of the game's own files is replaced.
"""
import argparse
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent


def msbuild():
    vswhere = Path(os.environ.get('ProgramFiles(x86)', r'C:\Program Files (x86)')) / \
        'Microsoft Visual Studio' / 'Installer' / 'vswhere.exe'
    if vswhere.exists():
        # -products *: without it vswhere skips the Build Tools edition
        out = subprocess.run([str(vswhere), '-latest', '-prerelease', '-products', '*', '-requires',
                              'Microsoft.Component.MSBuild',
                              '-find', r'MSBuild\**\Bin\amd64\MSBuild.exe'], capture_output=True, text=True).stdout
        for line in out.splitlines():
            if Path(line.strip()).exists():
                return line.strip()
    sys.exit('MSBuild not found (vswhere)')


def engine(platform):
    """The modern build's Gamebryo 1.2.2 (tools/gamebryo/port.py), made once per architecture when it is missing:
    the patched working copy, the libraries, and the props file pirates.vcxproj imports."""
    sys.path.insert(0, str(ROOT / 'tools' / 'gamebryo'))
    import port
    arch = 'x64' if platform == 'x64' else 'x86'
    gb = ROOT / 'build' / 'gamebryo'
    steps = []
    if not (gb / 'src').is_dir():
        steps.append(['prepare'])
    if not all((gb / arch / (lib + '.lib')).exists() for lib in port.LIBS):
        steps.append(['build'] + (['--x86'] if arch == 'x86' else []))
    if not (gb / 'gamebryo.props').exists():
        steps.append(['props'])
    for s in steps:
        print('engine: port.py ' + ' '.join(s))
        if subprocess.run([sys.executable, str(ROOT / 'tools' / 'gamebryo' / 'port.py')] + s, cwd=ROOT).returncode:
            sys.exit('engine: port.py %s failed' % s[0])


def build(configuration, platform, matching=False, compile_only=False, verbose=False):
    props = ['Configuration=' + configuration, 'Platform=' + platform]
    if matching:
        props.append('PiratesMatching=true')
    else:
        engine(platform)
    cmd = [msbuild(), str(ROOT / 'pirates.vcxproj'), '/nologo', '/m', '/v:' + ('n' if verbose else 'm'),
           '/p:' + ';'.join(props)]
    if compile_only:
        cmd.append('/t:ClCompile')
    return subprocess.run(cmd, cwd=ROOT).returncode


def mac(args, verbose=False):
    """The native macOS build (macos/CMakeLists.txt), as linux/build.sh does the Linux one: the engine working copy
    (port.py prepare, the Linux patch, the macOS patch) when it is missing or its input stamp differs, cmake once, then the build tool. CMAKE_ARGS adds
    cmake options, e.g. -DPIRATES_MAC_DEPS=<dir>. Direct3D 9 is Metal (macos/d3d9metal) unless CMAKE_ARGS has
    -DPIRATES_MAC_RENDERER=dxvk (DXVK, for development comparisons); the renderer is cmake cache state of the build
    directory, so give DXVK a directory of its own (BUILD_DIR=build/macos-dxvk)."""
    import shutil
    # the working copy is a function of these files; a stamp of their hash says which state it was made from
    import hashlib
    gb = ROOT / 'build' / 'gamebryo'
    h = hashlib.sha256()
    for f in ('third_party/gamebryo-1.2.2/port.patch', 'linux/gamebryo-linux.patch', 'macos/gamebryo-macos.patch',
              'tools/gamebryo/port.py', 'linux/tools/enginepatch.py'):
        h.update(f.encode() + (ROOT / f).read_bytes())
    stamp = gb / 'src.stamp'
    have = (gb / 'src').is_dir()
    if not have or not stamp.is_file() or stamp.read_text().strip() != h.hexdigest():
        old = gb / 'src.stale'
        if have:
            print('engine: working copy is stale (patch inputs changed or no stamp), re-preparing build/gamebryo/src')
            shutil.rmtree(old, ignore_errors=True)
            (gb / 'src').rename(old)
        stamp.unlink(missing_ok=True)
        for script in ('tools/gamebryo/port.py prepare', 'linux/tools/enginepatch.py apply', 'linux/tools/enginepatch.py apply-mac'):
            print('engine: ' + script)
            if subprocess.run([sys.executable] + [str(ROOT / script.split()[0])] + script.split()[1:], cwd=ROOT).returncode:
                if have:
                    shutil.rmtree(gb / 'src', ignore_errors=True)
                    old.rename(gb / 'src')
                sys.exit('engine: %s failed' % script)
        stamp.write_text(h.hexdigest() + '\n')
        shutil.rmtree(old, ignore_errors=True)
    out = ROOT / os.environ.get('BUILD_DIR', 'build/macos')
    # The renderer: PIRATES_MAC_RENDERER is a cmake cache variable, so a directory configured earlier keeps its own
    # (cmake is not run again for it, and a -D here would not change it): an explicit request that differs is an error,
    # no request builds what the directory has, with a note when that is not the default
    cargs = os.environ.get('CMAKE_ARGS', '')
    m = re.search(r'-DPIRATES_MAC_RENDERER(?::\w+)?=(\w+)', cargs)
    asked = m.group(1) if m else None
    cache = out / 'CMakeCache.txt'
    have_r = None
    if cache.is_file():
        m = re.search(r'^PIRATES_MAC_RENDERER:\w+=(\w+)', cache.read_text(errors='replace'), re.M)
        have_r = m.group(1) if m else None
    if have_r and asked and asked != have_r:
        sys.exit('%s is configured for the %s renderer, not %s (a cmake cache variable): use another BUILD_DIR '
                 '(build/macos-dxvk, build/macos-metal) or delete %s' % (out, have_r, asked, cache))
    renderer = have_r or asked or 'metal'
    if have_r and have_r != 'metal':
        print('note: %s is configured for the %s renderer (the default is metal); '
              'another BUILD_DIR builds the default' % (out, have_r))
    # DXVK (patched, so not checked in): built into build/macos-deps/dxvk, a no-op when its hash stamp is current;
    # only for the dxvk renderer (the default, Metal, is macos/d3d9metal and needs no DXVK)
    if renderer == 'dxvk' and 'DXVK_PREFIX' not in cargs:
        if subprocess.run(['bash', str(ROOT / 'macos/deps/build-deps.sh'), 'dxvk'], cwd=ROOT).returncode:
            sys.exit('dxvk: build failed (needs git, meson, ninja, glslang; network the first time)')
    ninja = shutil.which('ninja')
    if not cache.is_file() or not (out / ('build.ninja' if ninja else 'Makefile')).exists():
        cmd = ['cmake', '-S', str(ROOT / 'macos'), '-B', str(out), '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON']
        cmd += ['-G', 'Ninja'] if ninja else []
        cmd += os.environ.get('CMAKE_ARGS', '').split()
        if subprocess.run(cmd, cwd=ROOT).returncode:
            sys.exit('cmake failed')
    cmd = ['cmake', '--build', str(out)] + (['-v'] if verbose else []) + (['--'] + args if args else [])
    return subprocess.run(cmd, cwd=ROOT).returncode


def main():
    p = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    p.add_argument('-b', '--build', action='store_true')
    p.add_argument('-d', '--dir', action='store_true')
    p.add_argument('--no-pdb', action='store_true')
    p.add_argument('--dev', action='store_true')
    p.add_argument('-p', '--platform', choices=('x64', 'Win32'), default='x64')
    p.add_argument('--debug', action='store_true')
    p.add_argument('--matching', action='store_true')
    p.add_argument('--compile', action='store_true')
    p.add_argument('--mac', action='store_true')
    p.add_argument('-v', '--verbose', action='store_true')
    a, rest = p.parse_known_args()
    if a.mac:
        sys.exit(mac([r for r in rest if r != '--'], a.verbose))
    if rest:
        p.error('unrecognized arguments: ' + ' '.join(rest))

    if a.matching:
        if a.dev or a.build or a.dir or a.no_pdb or a.debug or a.platform != 'x64':
            sys.exit('--matching is Release|Win32; it takes only --compile and -v')
        sys.exit(build('Release', 'Win32', matching=True, compile_only=a.compile, verbose=a.verbose))

    if a.dev:
        if a.build or a.dir or a.no_pdb:
            sys.exit('--dev only builds; -b, -d and --no-pdb go with packaging')
        configuration = 'Debug' if a.debug else 'Release'
        r = build(configuration, a.platform, compile_only=a.compile, verbose=a.verbose)
        if r:
            sys.exit('%s %s failed' % (configuration, a.platform))
        if not a.compile:
            stem = 'pirates64' if a.platform == 'x64' else 'pirates32'
            print(ROOT / 'build' / 'msbuild' / a.platform / configuration / (stem + '.exe'))
        return

    if a.debug or a.compile or a.platform != 'x64':
        sys.exit('the package is Release|x64; -p, --debug and --compile go with --dev')
    if a.build and build('Release', 'x64', verbose=a.verbose):
        sys.exit('Release x64 failed')
    exe = ROOT / 'build' / 'msbuild' / 'x64' / 'Release' / 'pirates64.exe'
    if not exe.exists():
        sys.exit('%s not built (python build.py -b)' % exe)
    cmd = [sys.executable, str(ROOT / 'tools' / 'package' / 'package.py')]
    cmd += ['--no-pdb'] if a.no_pdb else []
    cmd += ['--dir'] if a.dir else []
    sys.exit(subprocess.run(cmd, cwd=ROOT).returncode)


if __name__ == '__main__':
    main()
