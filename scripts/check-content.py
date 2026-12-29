#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Looks for what must never be in this repository, in every tracked file.

  scripts/check-content.py                  the files git tracks here
  scripts/check-content.py --base REV       and the messages of the commits REV..HEAD

It looks for private keys and access tokens, home directories, private network addresses, mail addresses, files that
belong to a firmware, an app or a signature, and binary files that are not on the list below. It names the place and
the kind, never what stands there: its output may end up in a public log. A place it is wrong about goes into one of the
lists below, with a reason.

It finds what has a known form. It does not know a serial number, a name or a piece of Apple's text: read what you add.
"""
from __future__ import annotations

import argparse
import fnmatch
import re
import subprocess
import sys
from pathlib import Path

# Never tracked, whatever is in them.
NAMES = {
    'firmware or an app': ('*.ipsw', '*.ipa', '*.aea', '*.im4p', '*.img4', '*.dmg', '*.car', '*.dylib'),
    'a built program': ('*.apk', '*.aab', '*.so', '*.a', '*.o', '*.dex'),
    'a key or a certificate': ('*.keystore', '*.jks', '*.p12', '*.pfx', '*.pem', '*.key', '*.cer', '*.mobileprovision', '.env', '*.env'),
    'a note for one machine': ('*.local.md', '*.local.json', 'local.properties'),
}

# Binary files we know: their source or licence stands beside them.
BINARIES = (
    'app/libs/runtime/*.jar',               # app/libs/LICENSES.txt
    'gpu/record/adreno840.igdv',            # a list of Vulkan features, made by our own tool
    'tools/fwprep/lzraven/testdata/*.rav',  # test data made for the decoder
    'tools/fwprep/shaders/composite.metallib',  # our own shader, README there
)

KEY = re.compile(r'-----BEGIN [A-Z ]*PRIVATE KEY|\bAKIA[0-9A-Z]{16}\b|\bgh[pousr]_[A-Za-z0-9]{30,}|'
                 r'\bgithub_pat_[A-Za-z0-9_]{30,}|\bsk-[A-Za-z0-9_-]{30,}')
# iOS's own and made-up accounts, and those of GitHub's machines.
HOME = re.compile(r'/(?:Users|home)/(?!(?:mobile|darwin|app|u|you|me|user|USER|runner|Shared|SharedUser)\b)[A-Za-z][\w.-]*')
LAN = re.compile(r'(?<![\d.])(?:192\.168\.\d{1,3}|10\.\d{1,3}\.\d{1,3}|172\.(?:1[6-9]|2\d|3[01])\.\d{1,3})\.\d{1,3}(?![\d.]*\d)')
MAIL = re.compile(r'[A-Za-z0-9][\w.%+-]*@((?:[A-Za-z0-9-]+\.)+[A-Za-z]{2,})\b')
MAIL_DOMAINS = re.compile(r'(?:.*\.)?(?:example(?:\.\w+)?|invalid|test|local|noreply\.github\.com)|anthropic\.com|lists\.webkit\.org', re.I)

ALLOWED = {
    'a private network address': ('tools/fwprep/macnet_test.go', 'tests/host/wifitest.cpp'),  # made-up networks
}
# Somebody who signs a patch or a commit gives their address on purpose.
SIGNED = re.compile(r'^(?:From|Author|[A-Z][A-Za-z-]*-(?:[Bb]y|[Tt]o)):? ')


def git(*args: str) -> bytes:
    return subprocess.run(['git', *args], stdout=subprocess.PIPE, check=True).stdout


def look(text: str, patch: bool = False, allowed: tuple[str, ...] = ()) -> list[tuple[int, str]]:
    """The places in a text, as (line, kind)."""
    found = []
    for number, line in enumerate(text.split('\n'), 1):
        if KEY.search(line):
            found.append((number, 'a private key or an access token'))
        if HOME.search(line):
            found.append((number, "somebody's home directory"))
        if LAN.search(line):
            found.append((number, 'a private network address'))
        # A long name of a patch's author puts the address on the line after From:.
        if not (patch and (SIGNED.match(line) or number <= 6 and line.startswith(' <'))):
            for mail in MAIL.finditer(line):
                # git@github.com:..., user@host.name.of.code: no address of a person
                if mail[1] == 'github.com' or MAIL_DOMAINS.fullmatch(mail[1]):
                    continue
                if not patch and mail[1].count('.') > 2:
                    continue
                found.append((number, 'a mail address'))
                break
    return [(number, kind) for number, kind in found if kind not in allowed]


def check_file(path: str, data: bytes) -> list[str]:
    name = path.rsplit('/', 1)[-1]
    for kind, patterns in NAMES.items():
        if any(fnmatch.fnmatchcase(name.lower(), p) for p in patterns):
            return [f'{path}: {kind}']
    if b'\0' in data:
        known = any(fnmatch.fnmatchcase(path, p) for p in BINARIES)
        return [] if known else [f'{path}: a binary file that is not on the list in scripts/check-content.py']
    allowed = tuple(kind for kind, paths in ALLOWED.items() if path in paths)
    text = data.decode('utf-8', 'replace')
    return [f'{path}:{number}: {kind}' for number, kind in look(text, path.endswith('.patch'), allowed)]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--base', help='also the messages of the commits BASE..HEAD')
    parser.add_argument('--head', default='HEAD')
    args = parser.parse_args()
    root = Path(git('rev-parse', '--show-toplevel').decode().strip())
    found, files = [], 0
    for path in git('-C', str(root), 'ls-files', '-z').decode().split('\0'):
        file = root / path
        if path and file.is_file() and not file.is_symlink():
            files += 1
            found += check_file(path, file.read_bytes())
    if args.base:
        for commit in git('rev-list', f'{args.base}..{args.head}').decode().split():
            message = git('log', '-1', '--format=%B', commit).decode('utf-8', 'replace')
            found += [f'the message of {commit[:12]}, line {number}: {kind}' for number, kind in look(message, True)]
    for place in found:
        print(place)
    print(f'check-content.py: {files} files, {len(found)} places' + (': see the lists in this script' if found else ''))
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main())
