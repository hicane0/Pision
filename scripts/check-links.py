#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Finds links that lead nowhere: links between the Markdown files (with their headings), and the documents that comments
in the code name.

  scripts/check-links.py

A comment names a document by its path from the top (docs/vision/tracking.md), by its path from the file that names it, or
by its name alone where a document of that name exists under docs/. Addresses on the network are not tried.
"""
from __future__ import annotations

import re
import subprocess
import sys
from pathlib import Path, PurePosixPath
from posixpath import normpath

# iDroid's own texts, word for word: their links start where the file stood there.
IDROID = re.compile(r'docs/((architecture|building|development|layers|settings-and-translations)|contracts/\w+)\.md')
# Patches are other people's sources, with documents of their own, and so is much of iDroid's daemon; and names that are no
# document of ours.
CODE_SKIP = re.compile(r'gpu/patches/.*\.patch|guest/daemon/.*|\.gitignore|scripts/((test_)?check[-_](links|content|pr[-_]hygiene)\.py|upstream\.sh)')
NO_DOCUMENT = {('tools/fwprep/lzraven/lzraven.go', 'SPEC.md')}  # a document of the library it was made from
# Documents that only iDroid has (docs/README.md says where): comments in its code go on naming them.
IDROID_ONLY = {'docs/pacga.md', 'docs/gpu/adreno-740-turnip.md', 'docs/gpu/powervr.md'}

LINK = re.compile(r'\]\(([^)\s]+)\)')
NAMED = re.compile(r'(?<![\w/.-])((?:[\w.-]+/)*[\w.-]+\.md)\b')


def slug(heading: str) -> str:
    heading = re.sub(r'\[([^\]]*)\]\([^)]*\)', r'\1', heading).replace('`', '').replace('*', '')
    return re.sub(r'[^\w\- ]', '', heading.strip().lower()).replace(' ', '-')


def anchors(text: str) -> set[str]:
    seen: dict[str, int] = {}
    out, code = set(), False
    for line in text.split('\n'):
        if line.startswith('```'):
            code = not code
        heading = re.match(r'#{1,6} (.*)', line)
        if heading and not code:
            name = slug(heading[1])
            count = seen.get(name, 0)
            seen[name] = count + 1
            out.add(f'{name}-{count}' if count else name)
        out.update(re.findall(r'(?:id|name)="([^"]+)"', line))
    return out


def markdown(path: str, texts: dict[str, str], files: set[str], folders: set[str]) -> list[str]:
    bad, code = [], False
    for number, line in enumerate(texts[path].split('\n'), 1):
        if line.lstrip().startswith('```'):
            code = not code
        if code:
            continue
        for link in LINK.finditer(line):
            target, _, anchor = link[1].partition('#')
            if re.match(r'\w+:', target):
                continue
            to = normpath(str(PurePosixPath(path).parent / target)) if target else path
            if to not in files and to not in folders:
                bad.append(f'{path}:{number}: no file {to}')
            elif anchor and to in texts and anchor not in anchors(texts[to]):
                bad.append(f'{path}:{number}: no heading #{anchor} in {to}')
    return bad


def named(path: str, text: str, files: set[str], names: set[str]) -> list[str]:
    bad = []
    for number, line in enumerate(text.split('\n'), 1):
        for name in NAMED.findall(line):
            here = normpath(str(PurePosixPath(path).parent / name))
            if name in files or here in files or name in IDROID_ONLY or ('/' not in name and name in names) or (path, name) in NO_DOCUMENT:
                continue
            bad.append(f'{path}:{number}: no document {name}')
    return bad


def check(root: Path, paths: list[str]) -> list[str]:
    files = set(paths)
    folders = {str(parent) for p in paths for parent in PurePosixPath(p).parents}
    names = {PurePosixPath(p).name for p in paths if p.startswith('docs/') and p.endswith('.md')}
    texts, bad = {}, []
    for path in paths:
        if path.endswith('.md') and (root / path).is_file():
            texts[path] = (root / path).read_text(encoding='utf-8', errors='replace')
    for path in paths:
        if path in texts:
            if not IDROID.fullmatch(path):
                bad += markdown(path, texts, files, folders)
        elif not CODE_SKIP.fullmatch(path) and (root / path).is_file():
            data = (root / path).read_bytes()
            if b'\0' not in data and b'.md' in data:
                bad += named(path, data.decode('utf-8', 'replace'), files, names)
    return bad


def main() -> int:
    root = Path(subprocess.run(['git', 'rev-parse', '--show-toplevel'], stdout=subprocess.PIPE, check=True, text=True).stdout.strip())
    listed = subprocess.run(['git', '-C', str(root), 'ls-files', '-z'], stdout=subprocess.PIPE, check=True, text=True).stdout
    paths = [p for p in listed.split('\0') if p and (root / p).exists()]
    bad = check(root, paths)
    print('\n'.join(bad + [f'check-links.py: {len(bad)} links lead nowhere']))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
