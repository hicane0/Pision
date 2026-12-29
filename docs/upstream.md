<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# Following iDroid

Pision renamed iDroid's Java package and the app's name. Merged as it is, every such line would be a conflict. So a script makes the
same renaming on iDroid's side first, and the merge sees only real differences. Our own tree does not change for it.

The branch `upstream` holds iDroid's tree as Pision wants it: renamed, without its front pages, website and workflows, and
without nine more documents about phones and its other systems. Each commit on it has two parents, the last one of `upstream` and iDroid's own
commit, so iDroid's authors stay in the history.

Our repository has no such branch. The script makes it in your clone when a release is merged, and goes on from the last
"upstream: iDroid …" commit in the history of `dev`.

## When

- **Releases only.** Pision follows iDroid's releases and never its `main` between two of them.
- **Not each one.** iDroid releases several times a week. Pision takes one about once a month, or one that has something Pision needs,
  and never just before a release of ours.
- **Code and GPU sources go together,** in one pull request: iDroid's code, `gpu/sources.lock` and the series in `gpu/patches`. Never one
  without the other, for `gpu-host`, the bundle and the library are made for each other.
- **iDroid's other systems** (iOS, iPadOS, watchOS and more) are not supported here. Their code stays in the tree for now, so that merges stay
  easy, and the app does not list them (`Device.listed`).
- **A repair of a severe fault** may be taken by itself in between, as a commit that names iDroid's (`git cherry-pick -x`, or iDroid's
  commit in the message where it had to be written anew).

**Next.** After each move our GPU patches get repairs only until the move to iDroid's next release, no new features: each one more has
to be carried over.

## Deleted here on purpose

14 of iDroid's documents: its README, known issues, agents' guide and list of documents, and ten about phones and other systems. `GONE` in
`scripts/upstream.sh` names them and keeps them out of `upstream`, so a merge neither brings them back nor stops at them. Links to them
lead to iDroid at the commit below; a merge moves those links to the new release.

## What Pision is based on

| Pision | iDroid | GPU sources |
| --- | --- | --- |
| 0.1.0 | 0.12.0 and the 67 commits after it, to f24c02b3 of 23 December 2026 | the commits that 0.12.0 names in `gpu/sources.lock` |
| 0.2.0 | 0.13.0 (4303b0f1) | the commits that 0.13.0 names there |

**Each release of Pision has its row here,** and the front pages ([README.md](../README.md), [README.zh.md](../README.zh.md)) name the base of
the present one in a line. Whoever merges a release of iDroid's changes both in the same pull request. The first row is not a release of
iDroid's: it is from before this rule.

## How

1. Once in a clone:

   ```sh
   git remote add idroid https://github.com/tiann/iDroid.git
   git remote set-url --push idroid DISABLED      # nothing is ever pushed there
   git config remote.idroid.tagOpt --no-tags      # iDroid's tags stay out of ours ...
   git config --add remote.idroid.fetch '+refs/tags/*:refs/idroid/tags/*'   # ... and lie in a place of their own
   git config rerere.enabled true                 # git remembers how a conflict was solved
   ```

2. Fetch, start a branch for the merge, and let the script make the commit from the release's tag. It changes the branch `upstream` in
   your clone and nothing else:

   ```sh
   git fetch origin
   git fetch idroid
   git for-each-ref refs/idroid/tags              # the releases there are
   git switch --no-track -c merge/idroid-0.13.0 origin/dev   # the one to take, here as an example
   scripts/upstream.sh v0.13.0
   ```

   If the script cannot tell where to go on, it says how to make the branch by hand.

3. Merge:

   ```sh
   git merge upstream
   ```

   **If the last merge did not go through this script**, git compares with a tree that has the old names and finds twice the conflicts.
   Then say first what is already in: run `scripts/upstream.sh COMMIT` with the last commit of iDroid's that `dev` holds (the table above),
   and `git merge -s ours upstream` on the new branch, which changes no file. After that step 2 with the release, and the merge.

   If the script says that `upstream` has gone beyond that commit, set the branch back to it first (`git branch -f upstream COMMIT`) and
   run it again. **Never use `-s ours` with a later state:** git would take everything up to there for merged, and iDroid's changes would
   be missing without a word.

4. **Code first.** Where iDroid has repaired the same fault in its own way, take iDroid's. Read what both sides changed; do not take one side
   of a file blindly.
5. **Then the GPU sources** in the same pull request. Take the release's `gpu/sources.lock`, `series` and patches together.
   For `metal2vulkan` and `reims-vgpu`, replay `series.pision` after `series`. Drop our patches that the sources have by now.
   `scripts/gpu-sources.sh save` writes our list again
   ([gpu/README.md](../gpu/README.md)).
6. Run the tests, build everything ([dev-setup.md](dev-setup.md)), and give it one short check on the headset.
7. One pull request to `dev` that lists what was solved by hand. It is merged as a merge commit, never squashed: only so does git
   know the next time what is already in.

Do not push `upstream`: the merge brings its commits. Never push anything to iDroid.
