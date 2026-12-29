#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later

# Pision: puts a release of iDroid's on the branch `upstream` as our tree wants it, so that `git merge upstream` meets real
# differences only (docs/upstream.md):
#   - the Java package is dev.pision.app, and the app's texts say Pision;
#   - its front pages, its website, its workflows and the documents we do without are left out.
# The commit has two parents, the last one of `upstream` and iDroid's own, so iDroid's authors stay in the history.
# It changes that branch of this clone and nothing else: no file, no other branch, and nothing is sent anywhere. Our repository
# has no such branch: this goes on from the last commit it made that is in the history of what is checked out.
#   scripts/upstream.sh v0.12.0         a tag of iDroid's (refs/idroid/tags, or this clone's own), or a commit
#   scripts/upstream.sh --tree REV      only the tree's id, no commit
set -eu
cd "$(dirname "$0")/.."
only_tree=
if [ "${1:-}" = --tree ]; then only_tree=1; shift; fi
[ $# = 1 ] || { echo "usage: $0 [--tree] TAG|COMMIT   (docs/upstream.md says how to fetch iDroid's tags)" >&2; exit 2; }
rev=$(git rev-parse --verify --quiet "refs/idroid/tags/$1^{commit}" || git rev-parse --verify --quiet "$1^{commit}") ||
  { echo "upstream.sh: no tag of iDroid's and no commit $1: fetch it first (docs/upstream.md)" >&2; exit 1; }

tree=$(python3 - "$rev" <<'PY'
import os
import re
import subprocess
import sys
import tempfile

RENAME = ((b'dev/idroid/panel', b'dev/pision/app'), (b'dev.idroid.panel', b'dev.pision.app'),
          (b'dev_idroid_panel', b'dev_pision_app'), (b'"dev" / "idroid" / "panel"', b'"dev" / "pision" / "app"'))
RENAME_IN = (b'app/', b'tests/android/', b'tests/host/', b'scripts/', b'tools/')
DROP = re.compile(rb'(site/|\.github/|scripts/(test_ci_plan|build-site|test_build_site)\.py$)')
# Documents of iDroid's that are deleted here on purpose. README.md, AGENTS.md and docs/README.md have ours in their place.
GONE = {b'README.md', b'KNOWN-ISSUES.md', b'AGENTS.md', b'docs/README.md',
        b'docs/homeview.md', b'docs/pacga.md', b'docs/tvos.md',
        b'docs/gpu/adreno-740-turnip.md', b'docs/gpu/mali-panvk.md', b'docs/gpu/powervr.md',
        b'guest/airplay/README.md', b'guest/camera/README.md', b'guest/carplay/README.md',
        b'tests/companion/README.md'}


def git(*args, data=None, env=None):
    return subprocess.run(['git', *args], input=data, stdout=subprocess.PIPE, check=True, env=env).stdout


rev = sys.argv[1]
files = []
for line in git('ls-tree', '-rz', rev).split(b'\0'):
    if line:
        entry, path = line.split(b'\t', 1)
        mode, kind, blob = entry.split()
        if kind == b'blob':
            files.append((mode, blob, path))

# The content of every file that may hold one of the names, in one call.
read = [f for f in files if f[0] != b'120000' and f[2].startswith(RENAME_IN) and not DROP.match(f[2])]
batch = git('cat-file', '--batch', data=b''.join(blob + b'\n' for _, blob, _ in read))
content, at = {}, 0
for _, _, path in read:
    end = batch.index(b'\n', at)
    size = int(batch[at:end].split()[2])
    content[path] = batch[end + 1:end + 1 + size]
    at = end + 2 + size

changes = []
with tempfile.TemporaryDirectory() as tmp:
    written = []
    for mode, blob, path in files:
        if DROP.match(path) or path in GONE:
            changes.append((b'0', b'0' * 40, path))
            continue
        new_path = path.replace(*RENAME[0])
        old = new = content.get(path)
        if old is not None and b'\0' not in old[:8000]:
            for a, b in RENAME:
                new = new.replace(a, b)
            if re.match(rb'app/res/values[^/]*/', path):
                new = new.replace(b'iDroid', b'Pision')
        if new_path != path:
            changes.append((b'0', b'0' * 40, path))
        if new != old:
            name = os.path.join(tmp, str(len(written)))
            with open(name, 'wb') as f:
                f.write(new)
            changes.append((mode, len(written), new_path))
            written.append(name)
        elif new_path != path:
            changes.append((mode, blob, new_path))
    blobs = git('hash-object', '-w', '--no-filters', '--stdin-paths', data='\n'.join(written).encode() + b'\n').split() \
        if written else []
    # An index of its own: the one of the working copy stays as it is.
    env = dict(os.environ, GIT_INDEX_FILE=os.path.join(tmp, 'index'))
    git('read-tree', rev, env=env)
    git('update-index', '-z', '--index-info', env=env, data=b''.join(
        mode + b' ' + (blobs[blob] if isinstance(blob, int) else blob) + b'\t' + path + b'\0' for mode, blob, path in changes))
    print(git('write-tree', env=env).decode().strip())
PY
)
if [ -n "$only_tree" ]; then echo "$tree"; exit 0; fi

# The last commit of this script's that is merged here. It names iDroid's commit, which is its last parent: a commit that only has
# such a title does not count.
merged=
for c in $(git log --format=%H --grep='^upstream: iDroid ' HEAD); do
  named=$(git log -1 --format=%B "$c" | sed -n "s/.*ade by scripts\/upstream\.sh from iDroid's commit \([0-9a-f]\{8,40\}\).*/\1/p")
  case "$(git rev-parse "$c^@" | tail -1)" in "${named:-none}"*) merged="$merged $c" ;; esac
done
# shellcheck disable=SC2086  # one word for each commit
[ -z "$merged" ] || merged=$(git merge-base --independent $merged)
by_hand="Make the branch from the last \"upstream: iDroid ...\" commit that dev holds: git branch -f upstream COMMIT"
case "$merged" in *"
"*) echo "upstream.sh: more than one commit here may be the last of iDroid's:" $merged >&2; echo "$by_hand" >&2; exit 1 ;; esac
if ! last=$(git rev-parse --verify --quiet refs/heads/upstream); then
  last=$merged
  [ -n "$last" ] || { echo "upstream.sh: no commit of this script's in the history of $(git rev-parse --short HEAD)." \
    "Is this a branch from dev, and the clone a whole one (git fetch --unshallow)?" >&2; echo "$by_hand" >&2; exit 1; }
elif [ -n "$merged" ] && ! git merge-base --is-ancestor "$merged" "$last"; then
  # An older branch from the last time goes on; one that went another way is for a person to look at.
  git merge-base --is-ancestor "$last" "$merged" ||
    { echo "upstream.sh: the branch upstream here does not hold $(git rev-parse --short "$merged"), which is merged." >&2
      echo "$by_hand" >&2; exit 1; }
  last=$merged
fi
# iDroid's commit that `upstream` holds now may be done once more: the first time, when the last merge did not go through this
# script, and after a change of the rules above. It is the last parent of a commit of this script's, or the branch itself. An older
# one would take back what came after it.
held=$last
case "$(git log -1 --format=%s "$last")" in "upstream: iDroid "*) held=$(git rev-parse "$last^@" | tail -1) ;; esac
again=
[ "$rev" != "$held" ] || again=1
if git merge-base --is-ancestor "$rev" "$last" && { [ -z "$again" ] || [ "$tree" = "$(git rev-parse "$last^{tree}")" ]; }; then
  # Whoever merges `upstream` now would take more than was asked for.
  [ -n "$again" ] || { echo "upstream.sh: upstream has gone beyond $1 already: $(git log -1 --format='%h %s' "$last")" >&2; exit 1; }
  git update-ref -m "upstream.sh" refs/heads/upstream "$last"  # it may not have been here
  echo "upstream.sh: $1 is on upstream already"
  exit 0
fi
short=$(git rev-parse --short "$rev")
case "$rev" in "$1"*) name=$short ;; *) name="$1 ($short)" ;; esac
set -- -p "$last"
[ "$rev" = "$last" ] || set -- "$@" -p "$rev"
commit=$(git commit-tree "$tree" "$@" <<MSG
upstream: iDroid $name, as Pision's tree wants it

Made by scripts/upstream.sh from iDroid's commit $rev; no line was written by hand.

Signed-off-by: $(git config user.name) <$(git config user.email)>
MSG
)
git update-ref -m "upstream.sh $short" refs/heads/upstream "$commit" "$(git rev-parse --verify --quiet refs/heads/upstream || printf '%040d' 0)"
git log -1 --format='upstream is now %h: %s' upstream
