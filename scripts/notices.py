#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later

"""Pision: the notices of the parts from others that no other step of the build collects.

  notices.py rust REIMS_VGPU TARGET   of libreims_vgpu.so and reims-vgpu-compile: reims-vgpu and metal2vulkan, every
                                      crate built into them and Rust's standard library, on standard output. jemalloc
                                      has its own (build-gpu.sh, lib_notices)
  notices.py apk NOTICES NDK          completes the package's file in place: Pision and iDroid first, then what is
                                      there, then what comes from the NDK and from app/notices. A second copy of the
                                      same long license is a word on where the first one stands

A part starts with a line "== name", as the app's page of the notices reads it. A crate or a file that names no terms
stops the build: a part without its notice must not go out."""

import html
import json
import os
import pathlib
import re
import subprocess
import sys

REPO = pathlib.Path(__file__).resolve().parent.parent
OURS = ('GPL-2.0-or-later OR LGPL-3.0-or-later',)  # reims-vgpu's and metal2vulkan's own crates
OWN_NOTICES = ('tikv-jemalloc-sys', 'tikv-jemallocator')
HOLDER = re.compile(r'(?i)^\W*(copyright\b.*(\d{4}|\(c\)|©)|\(c\)\s*\d{4}|all rights reserved\W*$)')
# Of the standard library's crates, those from Rust's own tree. app/notices/rust-library.txt has what their page leaves out.
RUST_TREE = {'alloc', 'core', 'panic_abort', 'panic_unwind', 'proc_macro', 'profiler_builtins', 'rustc_std_workspace_alloc',
             'rustc_std_workspace_core', 'rustc_std_workspace_std', 'std', 'std_detect', 'sysroot', 'test', 'unwind'}
RUST_KEPT = {'addr2line', 'compiler_builtins'}


def stop(why):
    sys.exit(f'notices.py: {why}')


def read(path):
    text = pathlib.Path(path).read_text(encoding='utf-8', errors='replace').strip('\n')
    return text if text.strip() else stop(f'{path} is empty')


def words(text):
    return ' '.join(text.split()).lower()


def part(name, text):
    print(f'== {name}\n{text}\n')


# ---- Rust ----

def cargo(root, *args):
    done = subprocess.run(['cargo', *args], cwd=root, capture_output=True, text=True)
    return done.stdout if done.returncode == 0 else stop(f'cargo {args[0]}: {done.stderr}')


def license_files(root, expression):
    """A crate's license files: the MIT one alone where the crate gives the choice, else all of them."""
    files = sorted(p for p in root.iterdir() if p.is_file() and re.match(r'(?i)(licen[cs]e|copying|unlicense|notice)', p.name))
    mit = [p for p in files if 'mit' in p.name.lower()]
    if mit and re.search(r'\bMIT\b', expression):
        return mit
    return files


def comments_with_terms(root):
    """The comments in a crate's sources that carry somebody's copyright: Khronos's tables, SDL's font."""
    found = {}
    for path in sorted(root.rglob('*.rs')):
        block = []
        for line in path.read_text(encoding='utf-8', errors='replace').split('\n') + ['']:
            comment = re.match(r'\s*//[/!]?\s?(.*)', line)
            if comment:
                block.append(comment[1].rstrip())
                continue
            text = '\n'.join(block).strip('\n')
            block = []
            if not re.search(r'(?i)copyright\W.*\d{4}.*permission is hereby granted', text, re.S):  # only words on whose it is
                text = '\n\n'.join(p for p in text.split('\n\n') if re.search(r'(?i)copyright\W.*\d{4}|public domain', p))
            if text:
                found.setdefault(words(text), (path.name, text))
    return found.values()


def rust(root, target):
    root = pathlib.Path(root).resolve()
    tree = cargo(root, 'tree', '--target', target, '-p', 'reims-vgpu-c', '-p', 'reims-vgpu-vulkan', '--no-default-features',
                 '-e', 'normal,no-proc-macro', '--prefix', 'none', '-f', '{p}')
    linked = {tuple(line.split()[:2]) for line in tree.splitlines() if line.strip()}
    packages = {(p['name'], 'v' + p['version']): p for p in json.loads(
        cargo(root, 'metadata', '--filter-platform', target, '--format-version', '1'))['packages']}
    own, others = [], {}
    for key in sorted(linked):
        package = packages.get(key) or stop(f'cargo metadata has no {" ".join(key)}')
        where, expression = pathlib.Path(package['manifest_path']).parent, package['license'] or ''
        if expression in OURS and package['source'] is None:
            own.append((package['name'], where))
        elif package['name'] not in OWN_NOTICES:
            files = license_files(where, expression) or stop(f'{" ".join(key)} ({expression}) has no license file')
            text = '\n\n'.join(read(f) for f in files)
            others.setdefault(words(text), (text, []))[1].append(f'{package["name"]} {package["version"]} ({expression})')
    if not own or not others:
        stop('cargo tree names no crates')
    lock = dict(line.split()[:3:2] for line in read(REPO / 'gpu/sources.lock').split('\n') if line and line[0] != '#')
    part('reims-vgpu and metal2vulkan (libreims_vgpu.so, reims-vgpu-compile, the guest\'s Metal bundle)',
         f'https://github.com/steelbrain/reims-vgpu at {lock["reims-vgpu"]}\n\n'
         f'https://github.com/steelbrain/metal2vulkan at {lock["metal2vulkan"]}\n\n'
         'Changed by iDroid and Pision: the changes are in gpu/patches of the source.\n\n' + read(root / 'LICENSE')
         + '\n\nVersion 3 of the GNU General Public License is under "GNU General Public License" among the licenses.\n\n'
         + read(root / 'LICENSES/LGPL-3.0-or-later.txt') + '\n\n' + read(root / 'LICENSES/GPL-2.0-or-later.txt'))
    seen = set()
    for name, where in own:
        for file, text in comments_with_terms(where):
            if words(text) not in seen:
                seen.add(words(text))
                part(f'In {name}: {file}', text)
    for text, names in sorted(others.values(), key=lambda o: o[1]):
        part(', '.join(names), text)
    standard_library(root, target)


def standard_library(root, target):
    sysroot = pathlib.Path(subprocess.run(['rustc', '--print', 'sysroot'], cwd=root, capture_output=True, text=True,
                                          check=True).stdout.strip())
    page = read(sysroot / 'share/doc/rust/COPYRIGHT-library.html')

    def plain(part_of_page):
        return re.sub(r'\n\s*\n+', '\n', html.unescape(re.sub(r'<[^>]+>', '', part_of_page))).strip('\n')

    licenses = sysroot / 'share/doc/rust/licenses'
    tree = page[page.index('In-tree files</h2>') + len('In-tree files</h2>'):page.index('Out-of-tree dependencies</h2>')]
    lines = '\n\n'.join(line.strip() for line in plain(tree).split('\n'))
    version = subprocess.run(['rustc', '--version'], cwd=root, capture_output=True, text=True, check=True).stdout.strip()
    part(f'Rust\'s standard library ({version})', lines + ''.join(
        '\n\n' + read(licenses / f'{name}.txt') for name in ('MIT', 'Unicode-3.0', 'Apache-2.0', 'LLVM-exception')))
    # The crates of others in it: those the target's library is made of.
    names = {re.match(r'lib(.+)-[0-9a-f]+\.rlib$', p.name) for p in (sysroot / 'lib/rustlib' / target / 'lib').iterdir()}
    names = {m[1] for m in names if m} or stop(f'no standard library for {target}')
    sections = re.split(r'<h3>[^<]*?([\w-]+)-(\d[^<]*)</h3>', page)
    texts, known = {}, RUST_TREE | RUST_KEPT
    for name, number, body in zip(sections[1::3], sections[2::3], sections[3::3]):
        if name.replace('-', '_') not in names:
            continue
        files = dict(re.findall(r'<summary><code>([^<]*)</code></summary>\s*<pre>(.*?)</pre>', body, re.S))
        mit = {k: v for k, v in files.items() if 'mit' in k.lower()}
        text = '\n\n'.join(html.unescape(v).strip('\n') for v in (mit or files).values())
        if not text.strip():
            stop(f'Rust\'s own page has no license for {name} {number}')
        texts.setdefault(words(text), (text, []))[1].append(f'{name} {number}')
        known.add(name.replace('-', '_'))
    if names - known:
        stop(f'no license for these crates of Rust\'s standard library: {", ".join(sorted(names - known))}')
    for text, crates in texts.values():
        part(f'In Rust\'s standard library: {", ".join(crates)}', text)
    print(read(REPO / 'app/notices/rust-library.txt') + '\n')


# ---- the package ----

def blocks_once(text):
    """The NDK's file of Android's C library: a block for each source, most with the same terms. Every notice stays, and
    each distinct text of terms stands once, below the notices of all the sources that have it."""
    found = {}
    for block in re.split(r'\n-{20,}\n', text):
        lines = block.strip('\n').split('\n')
        # Only the notices a block begins with: one further down belongs to the terms that follow it there.
        first = next((i for i, line in enumerate(lines) if line.strip(' *#') and not HOLDER.match(line)), len(lines))
        terms = '\n'.join(lines[first:]).strip('\n')
        same = found.setdefault(words(terms), (terms, []))[1]
        same += [line for line in (x.strip(' *#') for x in lines[:first]) if line and line not in same]
    return ('\n\n' + '-' * 60 + '\n\n').join(
        '\n\n'.join(holders) + '\n\n' + terms for terms, holders in found.values())


APACHE = re.compile(r'[ \t]*Apache License\s+Version 2\.0, January 2004.*?END OF TERMS AND CONDITIONS', re.S)
GPL2 = re.compile(r'[ \t]*GNU GENERAL PUBLIC LICENSE\s+Version 2, June 1991.*?END OF TERMS AND CONDITIONS', re.S)


def fold(text):
    """The Apache License and version 2 of the GPL, each in full once."""
    for pattern, name in (APACHE, 'Apache License, Version 2.0'), (GPL2, 'GNU General Public License, version 2'):
        first = []

        def again(match):
            if first and first[0] == words(match[0]):
                return f'    [{name}. Its text is the same as in the part "{where}".]'
            if not first:
                first.append(words(match[0]))
            return match[0]

        begin = pattern.search(text)
        if begin:
            where = re.findall(r'(?m)^== (.*)$', text[:begin.start()])[-1]
            text = pattern.sub(again, text)
    return text


def apk(notices, ndk):
    notices, ndk = pathlib.Path(notices), pathlib.Path(ndk)
    prebuilt = next((ndk / 'toolchains/llvm/prebuilt').iterdir())
    kept = REPO / 'app/notices'
    texts = [
        read(kept / 'pision.txt'), read(notices),
        '== blacktop\'s AEA code (in libfwprep.so)\n' + read(REPO / 'tools/fwprep/aea/LICENSE'),
        read(kept / 'fwprep.txt'), read(kept / 'openxr-loader.txt'),
        '== Android\'s C library (static in libikernel.so)\n' + blocks_once(read(prebuilt / 'sysroot/NOTICE')),
        '== LLVM: libc++, libunwind and compiler-rt (in the native libraries)\n' + read(prebuilt / 'NOTICE'),
    ]
    notices.write_text(fold('\n\n'.join(texts) + '\n'), encoding='utf-8')


if __name__ == '__main__':
    if len(sys.argv) == 4 and sys.argv[1] in ('rust', 'apk'):
        {'rust': rust, 'apk': apk}[sys.argv[1]](*sys.argv[2:])
    else:
        sys.exit(__doc__)
