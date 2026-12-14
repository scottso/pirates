#!/usr/bin/env python3
"""Builds the "High Res Assets" folder from texup's upscaled textures.

usage: build_highres.py <texup-out> <unpacked> <dest-game-folder> [--dry-run] [--src <src dir>]

  <texup-out>  texup's output, <texup-out>/PakN/<name> (flat per pack)
  <unpacked>   the unpacked game, <unpacked>/PakN/<name> with the member list in <unpacked>/index.tsv
  <dest>       the game folder; the textures are copied (not linked) into <dest>/High Res Assets/<name>

World textures only (the game serves the folder to the engine's texture uploads and nothing else). A texture is a
candidate when
  - a .nif / .kf / .kfm member names it (source "nif"), or
  - Landscape.ini / LandscapeHills.ini / WaterSparkle.ini name it (source "ini"), or
  - a row of include.tsv matches it (names the code builds; source "include").
Then it is dropped when
  - an exclude.tsv row matches it (data images, interface art and families), or
  - an interface NIF references it (see ui_nif_patterns: the NIFs src/ loads under g_spInterfaceRoot or from the
    ui/, menu/, pedia/ sources, plus ui_nifs.tsv), even when a world NIF uses it too (the game's texture palette
    shares a texture by name, so the interface would get the dense one), or
  - a .fnt names it as the font's texture, or
  - a string literal in src/ passed to an interface loader (or in an interface source file) matches it, or
  - its original is an 8-bit paletted image.
Python 3, standard library only.
"""
import argparse
import fnmatch
import os
import re
import shutil
import struct
import sys
from collections import Counter, defaultdict

TEXTURE_EXTENSIONS = ('.dds', '.tga', '.bmp', '.jpg')
HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))

RUN_RE = re.compile(rb'[\x20-\x7e]+')

# Source files whose texture literals are interface art, and the calls that load an interface texture.
UI_FILE_PREFIXES = ('ui/', 'menu/', 'pedia/', 'platform/', 'quest/', 'sailing/', 'town/', 'game/GameGlobals.cpp',
                    'scene/PlunderScene.cpp', 'scene/PirateCaptainEncounter.cpp', 'render/HudDraw.cpp',
                    'render/InterfaceTexture.cpp', 'render/ScreenShot')
UI_CALLS = ('SceneModel', 'LoadInterfaceTexture', 'ShowMessageBox', 'NewIconModel', 'PlayIntroTavernShot',
            'DrawDefeatedTopPirateCross', 'ReplaceTexture', 'CreateFromImage', 'LoadQuad', 'outsideTexture.Format',
            'backdrop.Format', 'background->Format', 'FxPane')
NOT_A_LOAD = ('EnumerateCustom',)  # a file-name filter for the custom folder, not a load


def base_name(name):
    return re.split(r'[\\/]', name)[-1].lower()


def textures_in(data):
    """Texture file names in a NIF / KF / KFM. NiSourceTexture stores its name as a length-prefixed string, which
    is printable text; a prefix byte of 0x20 or more would glue to it, so the length word before it picks the
    start. Without a matching length word the whole printable run is taken."""
    found = set()
    for run in RUN_RE.finditer(data):
        text = run.group()
        for m in re.finditer(rb'\.(?:dds|tga|bmp|jpg)', text, re.I):
            end = run.start() + m.end()
            start = None
            for s in range(run.start(), end):
                if s >= 4 and struct.unpack_from('<I', data, s - 4)[0] == end - s:
                    start = s
                    break
            if start is None:
                start = run.start()
                prev = text.rfind(b'.', 0, m.start())
                if prev >= 0 and re.match(rb'\.(?:dds|tga|bmp|jpg)', text[prev:prev + 4], re.I):
                    start = run.start() + prev + 4
            found.add(base_name(data[start:end].decode('latin-1')))
    return found


def read_members(unpacked):
    members = []  # (pack, name)
    with open(os.path.join(unpacked, 'index.tsv'), encoding='utf-8') as f:
        next(f)
        for line in f:
            parts = line.rstrip('\n').split('\t')
            if len(parts) >= 2:
                members.append((parts[0], parts[1]))
    return members


def load_rows(name):
    rows = []
    with open(os.path.join(HERE, name), encoding='utf-8') as f:
        for line in f:
            if line.startswith('#') or not line.strip():
                continue
            parts = line.rstrip('\n').split('\t')
            rows.append((parts[0].lower(), parts[1] if len(parts) > 1 else '', parts[2] if len(parts) > 2 else ''))
    return rows


def strip_comments(text):
    """The text with // and /* */ comments blanked; string and character literals are kept."""
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c == '"' or c == "'":
            j = i + 1
            while j < n and text[j] != c:
                j += 2 if text[j] == '\\' else 1
            out.append(text[i:j + 1])
            i = j + 1
        elif text.startswith('//', i):
            j = text.find('\n', i)
            i = n if j < 0 else j
        elif text.startswith('/*', i):
            j = text.find('*/', i + 2)
            j = n if j < 0 else j + 2
            out.append(' ' * 0 + '\n' * text.count('\n', i, j))
            i = j
        else:
            out.append(c)
            i += 1
    return ''.join(out)


def interface_literal_patterns(src):
    """Globs for texture names in src/ literals that an interface loader gets (or that sit in an interface source
    file); printf conversions become *. Returns {pattern: 'file: call'}."""
    patterns = {}
    lit = re.compile(r'"((?:[^"\\\n]|\\.)*\.(?:dds|tga|bmp|jpg))"', re.I)
    for root, _, files in os.walk(src):
        for name in files:
            if not name.endswith(('.cpp', '.h', '.inl')):
                continue
            path = os.path.join(root, name)
            rel = os.path.relpath(path, src).replace(os.sep, '/')
            with open(path, encoding='utf-8', errors='replace') as f:
                text = strip_comments(f.read())
            for m in lit.finditer(text):
                pre = text[max(0, m.start() - 100):m.start()]
                call = re.search(r'([A-Za-z_][\w:>.\-]*)\s*\(\s*(?:[^()"]*,\s*)*$', pre)
                fn = call.group(1) if call else '?'
                if fn in NOT_A_LOAD:
                    continue
                is_ui = rel.startswith(UI_FILE_PREFIXES) or any(fn == c or fn.endswith('.' + c) or fn.endswith(c)
                                                                 for c in UI_CALLS)
                if not is_ui:
                    continue
                b = base_name(m.group(1))
                b = re.sub(r'%[-+ #0-9.]*[a-z]', '*', b)
                b = re.sub(r'\*+', '*', b).lstrip(';')
                # a pattern with next to nothing fixed before its first wildcard would exclude a whole class
                if '*' in b and len(b.split('*')[0]) < 3:
                    continue
                patterns.setdefault(b, '%s: %s' % (rel, fn))
    return patterns


# Sources whose every NIF / KFM literal is an interface model (buttons, scroll bars, item pictures in message boxes).
# Not the whole of ui/ or menu/: the career and retirement screens name the duel's 3D deck and sky NIFs, and the
# intro scene its 3D tavern.
UI_NIF_FILES = ('ui/MessageBox.cpp', 'ui/StatusScreen.cpp', 'ui/MapScreen.cpp', 'ui/FleetStatusScreen.cpp',
                'menu/LoadSaveMenu.cpp', 'menu/OptionsMenu.cpp', 'menu/PauseMenu.cpp', 'pedia/PediaPages.cpp')


def ui_nif_patterns(src):
    """Globs for the NIF / KFM names src/ loads as interface models. {pattern: 'file'}. A name counts when its
    statement mentions g_spInterfaceRoot, or it sits in one of UI_NIF_FILES; printf
    conversions become *. ui_nifs.tsv adds names the source reaches through a helper."""
    patterns = {}
    lit = re.compile(r'"((?:[^"\\\n]|\\.)*\.(?:nif|kfm|kf))"', re.I)
    for root, _, files in os.walk(src):
        for name in files:
            if not name.endswith(('.cpp', '.h', '.inl')):
                continue
            path = os.path.join(root, name)
            rel = os.path.relpath(path, src).replace(os.sep, '/')
            with open(path, encoding='utf-8', errors='replace') as f:
                text = strip_comments(f.read())
            for m in lit.finditer(text):
                start = max(text.rfind(';', 0, m.start()), text.rfind('{', 0, m.start()), text.rfind('}', 0, m.start())) + 1
                end = text.find(';', m.end())
                statement = text[start:len(text) if end < 0 else end]
                in_ui_file = rel in UI_NIF_FILES
                if 'g_spInterfaceRoot' not in statement and not in_ui_file:
                    continue
                b = re.sub(r'%[-+ #0-9.]*[a-z]', '*', base_name(m.group(1)))
                b = re.sub(r'\*+', '*', b)
                if b.startswith('.') or ('*' in b and len(b.split('*')[0]) < 3):
                    continue  # a bare extension or a name with next to nothing fixed: a filter, not a model
                patterns.setdefault(b, rel)
    for pattern, why, _ in load_rows('ui_nifs.tsv'):
        patterns.setdefault(pattern, 'ui_nifs.tsv: ' + why)
    return patterns


def ini_values(path):
    """(section, key) -> value of an INI file, keys lower case."""
    values = {}
    section = ''
    with open(path, encoding='latin-1') as f:
        for line in f:
            line = line.split(';')[0].strip()
            if line.startswith('['):
                section = line.strip('[]').lower()
            elif '=' in line:
                k, _, v = line.partition('=')
                values[(section, k.strip().lower())] = v.strip()
    return values


def ini_textures(unpacked, members):
    names = set()
    by_name = {n.lower(): (p, n) for p, n in members}
    for ini in ('landscape.ini', 'landscapehills.ini'):
        if ini not in by_name:
            continue
        v = ini_values(os.path.join(unpacked, *by_name[ini]))
        for (section, key), value in v.items():
            if key == 'texturemap' and re.match(r'(lb|lp)?texture\d+$', section):
                names.add(value.lower())
        fmt, count = v.get(('global', 'causticimages')), v.get(('global', 'numcausticimages'))
        if fmt and count:
            names.update((fmt % i).lower() for i in range(int(count)))
    if 'watersparkle.ini' in by_name:
        v = ini_values(os.path.join(unpacked, *by_name['watersparkle.ini']))
        fmt, count = v.get(('watersparkle', 'sparkletextures')), v.get(('watersparkle', 'sparklenumtextures'))
        if fmt and count:
            names.update((fmt % i).lower() for i in range(int(count)))
        for key in ('sparklebasetexture', 'sparkledetailtexture'):
            if v.get(('watersparkle', key)):
                names.add(v[('watersparkle', key)].lower())
    return names


def is_paletted(path):
    """True for an 8-bit paletted BMP / TGA / DDS (read as data or turned into a different format)."""
    try:
        with open(path, 'rb') as f:
            head = f.read(128)
    except OSError:
        return False
    low = path.lower()
    if low.endswith('.bmp') and len(head) >= 30:
        return struct.unpack_from('<H', head, 28)[0] <= 8
    if low.endswith('.tga') and len(head) >= 3:
        return head[1] == 1 or head[2] in (1, 9)
    if low.endswith('.dds') and len(head) >= 88:
        return bool(struct.unpack_from('<I', head, 80)[0] & 0x20)
    return False


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('texup_out')
    ap.add_argument('unpacked')
    ap.add_argument('dest')
    ap.add_argument('--dry-run', action='store_true')
    ap.add_argument('--src', default=os.path.join(REPO, 'src'))
    args = ap.parse_args()

    members = read_members(args.unpacked)
    texture_members = {n.lower(): (p, n) for p, n in members if n.lower().endswith(TEXTURE_EXTENSIONS)}

    ui_patterns = ui_nif_patterns(args.src)
    nif_members = {n.lower() for _, n in members if n.lower().endswith('.nif')}
    ui_nifs = {n for n in nif_members for p in ui_patterns if fnmatch.fnmatchcase(n, p)}
    referenced, fonts = set(), set()
    ui_textures, world_textures = defaultdict(set), set()  # texture -> interface NIFs naming it
    kfm_models = {}
    for pack, name in members:
        low = name.lower()
        if low.endswith('.kfm'):
            with open(os.path.join(args.unpacked, pack, name), 'rb') as f:
                kfm_models[low] = [base_name(x.decode('latin-1')) for x in re.findall(rb'MODEL#([^#]+)#', f.read())]
    for pattern in ui_patterns:  # a UI KFM names its NIF model(s)
        for kfm, models in kfm_models.items():
            if fnmatch.fnmatchcase(kfm, pattern):
                ui_nifs.update(m for m in models if m in nif_members)
    ui_kfms = {k for k in kfm_models for p in ui_patterns if fnmatch.fnmatchcase(k, p)}
    for pack, name in members:
        low = name.lower()
        if low.endswith(('.nif', '.kf', '.kfm')):
            with open(os.path.join(args.unpacked, pack, name), 'rb') as f:
                found = textures_in(f.read())
            referenced |= found
            if low in ui_nifs or low in ui_kfms:
                for t in found:
                    ui_textures[t].add(low)
            else:
                world_textures |= found
        elif low.endswith('.fnt'):
            fonts.add(low[:-4] + '.dds')
            fonts.add(low[:-4] + '.tga')

    source = {}  # name -> first source
    for n in sorted(referenced):
        if n in texture_members:
            source.setdefault(n, 'nif')
    for n in sorted(ini_textures(args.unpacked, members)):
        if n in texture_members:
            source.setdefault(n, 'ini')
    includes = load_rows('include.tsv')
    include_hits = Counter()
    for n in sorted(texture_members):
        for pattern, _, _ in includes:
            if fnmatch.fnmatchcase(n, pattern):
                include_hits[pattern] += 1
                source.setdefault(n, 'include')
                break
    candidates = sorted(source)

    rules = load_rows('exclude.tsv')
    ui_literals = interface_literal_patterns(args.src)
    excluded = defaultdict(list)  # reason group -> names
    kept = []
    for name in candidates:
        reason = None
        for pattern, why, _ in rules:
            if fnmatch.fnmatchcase(name, pattern):
                reason = why
                break
        if reason is None and name in ui_textures:
            reason = 'ui-nif: referenced by an interface NIF' + (' and a world NIF' if name in world_textures else '')
        if reason is None and name in fonts:
            reason = 'ui: font texture named by a .fnt'
        if reason is None:
            for pattern in ui_literals:
                if fnmatch.fnmatchcase(name, pattern):
                    reason = 'src: interface-loader literal in src/'
                    break
        if reason is None:
            pack, orig = texture_members[name]
            if is_paletted(os.path.join(args.unpacked, pack, orig)):
                reason = 'data: 8-bit paletted original'
        if reason is None:
            kept.append(name)
        else:
            excluded[reason].append((name, source[name]))

    print('interface NIFs: %d (patterns %d); textures they reference: %d, of which also in a world NIF: %d' % (
        len(ui_nifs), len(ui_patterns), len(ui_textures), sum(1 for t in ui_textures if t in world_textures)))
    # the final set against the interface-loader literals: must be empty
    intersection = sorted(n for n in kept for p in ui_literals if fnmatch.fnmatchcase(n, p))

    missing, to_copy = [], []
    for name in kept:
        pack, orig = texture_members[name]
        src_file = os.path.join(args.texup_out, pack, orig)
        if os.path.isfile(src_file):
            to_copy.append((src_file, orig))
        else:
            missing.append(name)

    out = os.path.join(args.dest, 'High Res Assets')
    written = 0
    if not args.dry_run:
        os.makedirs(out, exist_ok=True)
        for src_file, orig in to_copy:
            shutil.copyfile(src_file, os.path.join(out, orig))
            written += 1

    print('texture members in the pack index: %d' % len(texture_members))
    print('candidates: %d  (nif %d, ini %d, include %d)' % (
        len(candidates), sum(1 for v in source.values() if v == 'nif'), sum(1 for v in source.values() if v == 'ini'),
        sum(1 for v in source.values() if v == 'include')))
    print('excluded: %d' % sum(len(v) for v in excluded.values()))
    for reason, names in sorted(excluded.items(), key=lambda kv: -len(kv[1])):
        by = Counter(s for _, s in names)
        print('  %5d  %-45s (%s)' % (len(names), reason, ', '.join('%s %d' % kv for kv in sorted(by.items()))))
    kept_by = Counter(source[n] for n in kept)
    print('kept: %d  (nif %d, ini %d, include %d)' % (len(kept), kept_by['nif'], kept_by['ini'], kept_by['include']))
    print('include.tsv rows matching nothing: ' + (', '.join(p for p, _, _ in includes if include_hits[p] == 0) or 'none'))
    print('interface-loader literal patterns from src/: %d (wildcards: %s)' % (
        len(ui_literals), ' '.join(sorted(p for p in ui_literals if '*' in p))))
    print('final set matching an interface-loader literal: %d%s' % (
        len(intersection), (' ' + ' '.join(intersection)) if intersection else ''))
    srcx = sorted(n for n, _ in excluded.get('src: interface-loader literal in src/', []))
    print('excluded by interface-loader literals only (%d): %s' % (len(srcx), ' '.join(srcx)))
    print('missing from texup: %d' % len(missing))
    for n in missing[:20]:
        print('    ' + n)
    for label, pattern in (('caribbeanmap', 'caribbeanmap*'), ('terrain _h/_t .bmp', '*_[ht].bmp'), ('terrain _n/_b .tga', '*_[nb].tga'), ('fonts', '* *pt.*'),
                           ('keypad', 'keypad*'), ('titlescreen', 'titlescreen*')):
        print('kept matching %s: %d' % (label, sum(1 for n in kept if fnmatch.fnmatchcase(n, pattern))))
    if args.dry_run:
        print('dry run: nothing written')
    else:
        print('written: %d into %s' % (written, out))


if __name__ == '__main__':
    sys.exit(main())
