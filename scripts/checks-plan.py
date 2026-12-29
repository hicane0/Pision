#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Says which jobs of .github/workflows/checks.yml a change needs, from the files it touches.

  scripts/checks-plan.py [--base REV] [--head REV]   the work here against origin/dev, or REV; with --head only what is committed
  scripts/checks-plan.py --files FILE...             these files
  scripts/checks-plan.py --github                    in the workflow: reads the event, writes the answer to $GITHUB_OUTPUT
  scripts/checks-plan.py --result                    in the workflow's last job: did all that had to run succeed? ($NEEDS)

The workflow decides nothing by itself. The job `repository` always runs, so documents need no more than that. A file gets the
jobs of every rule it fits; one that no rule knows gets all of them. So does a run started by hand, and a push whose changes
cannot be told. A push to main gets all but `installer`: GitHub has few Macs, and a job that waits 15 minutes for one in vain
makes the whole run red. It runs only where the files it reads change. scripts/test_checks_plan.py compares the rules with what
the tests name and include.
"""
from __future__ import annotations

import argparse
import http.client
import json
import os
import re
import subprocess
import sys
import time
import urllib.request

# The jobs that a change may leave out. ikernel-tests runs what ikernel has built.
JOBS = ('gpu-series', 'tests', 'fwprep', 'ikernel', 'ikernel-tests', 'installer')
KERNEL = ('ikernel', 'ikernel-tests')
MAC = 'installer'

RULES: list[tuple[str, tuple[str, ...]]] = [(rf'(?:{pattern})', jobs) for pattern, jobs in [
    # Documents, pictures and forms.
    (r'.*\.md|LICENSE|assets/.*|docs/.*|\.github/ISSUE_TEMPLATE/.*', ()),

    # Two tests in tests/host read whole folders for names that must not be there: test_app_id.py and test_shared_names.py.
    # That is why `tests` runs for the kernel, the guest's programs for visionOS and fwprep, too. Others cut functions out of
    # kernel/*.cpp, gpu-host.cpp and guest/dns, or compile a header.
    (r'kernel/.*', KERNEL + ('tests',)),
    (r'app/.*|scripts/.*|docker/.*|fw/.*|tools/.*', ('tests',)),
    (r'guest/(arkit|dns|share|vision)/.*', ('tests',)),
    (r'docs/contracts/numbers\.toml|gpu/env\.sh', ('tests',)),  # the numbers of the links, compared with the code
    (r'gpu/(host|perf)/.*|gpu/bundle/gpu_end_clock\.h', ('tests',)),
    (r'tests/(android|host)/.*\.(java|py)|tests/host/xrhoststub\.c', ('tests',)),

    # ikernel, and its tests: they include code of the app, the GPU's host and the guest's programs, and one runs triage-log.sh.
    (r'CMakeLists\.txt|scripts/(build|test-host|vision-host-tests|device|release-paths|triage-log)\.sh|tests/host/triagelogtest\.sh', KERNEL),
    (r'tests/host/[^/]*\.(c|cpp|h)', KERNEL + ('tests',)),
    (r'app/jni/.*|app/xr/jni/xr_(direct_vk|draw)\.h|gpu/host/.*|guest/(arkit|carplay|hooks|installer|vision)/.*\.h', KERNEL),

    (r'tools/fwprep/.*', ('fwprep',)),

    # VisionAppsTest.java reads the installer's sources as well, those in guest/installer among them.
    (r'guest/installer/.*', ('installer', 'tests')),
    (r'guest/vision/installer/.*|tests/host/VisionInstallTest\.m|scripts/build-vision-installer\.sh', ('installer',)),
    (r'\.github/workflows/checks\.yml', ('installer',)),

    # The patches are applied to the sources they name, and one test compiles two headers of the GPU's host against them.
    (r'gpu/patches/.*|gpu/sources\.lock|gpu/env\.sh|scripts/(gpu-sources|test-gpu-patches|device)\.sh', ('gpu-series',)),
    (r'gpu/host/(create_parts|ring_place)\.hpp|tests/host/test_gpu_create_parts\.py', ('gpu-series',)),

    # No job builds or reads these: they need the headset, a Mac with Xcode, or iDroid's other systems.
    (r'guest/(airdrop|airplay|audio|camera|carplay|cellular|clipboard|daemon|gamepad|hooks|location|maps|panel|stopwatch)/.*', ()),
    (r'gpu/(bundle|record|tests)/.*|spikes/.*|tests/(abi|companion|guest|perf)/.*', ()),
    (r'tests/host/(testapphands|trackingmeter)/.*|tests/host/(?!VisionInstall)\w+\.m|tests/host/(docker-headers|install-ipa)\.sh', ()),
    (r'Dockerfile|docker-compose\.yml|\.dockerignore', ()),
]]
# These decide what runs, or all jobs use them. The Mac is asked only by the rules above.
EVERYTHING = re.compile(r'\.github/workflows/.*|scripts/(test_checks_plan|checks-plan)\.py|\.gitattributes|\.gitignore')


def jobs_of(path: str) -> tuple[set[str], bool]:
    """The jobs for one file, and whether a rule knows it."""
    fitting = [jobs for pattern, jobs in RULES if re.fullmatch(pattern, path)]
    asked = {job for jobs in fitting for job in jobs}
    if EVERYTHING.fullmatch(path):
        return asked | set(JOBS) - {MAC}, True
    return asked if fitting else set(JOBS), bool(fitting)


def plan(files: list[str]) -> dict[str, list[str]]:
    """Each job with the files that ask for it."""
    return {job: [f for f in files if job in jobs_of(f)[0]] for job in JOBS}


def git(*args: str) -> str:
    return subprocess.run(['git', *args], check=True, stdout=subprocess.PIPE, text=True).stdout


def changed(*revisions: str) -> list[str]:
    # Without renames: a file that moved is asked for at both places.
    return [f for f in git('diff', '--name-only', '--no-renames', '-z', *revisions).split('\0') if f]


MAIN = 'refs/heads/main'


def of_event(name: str, ref: str, event: dict) -> tuple[list[str] | None, str]:
    """The files that the workflow's event changed and where they are from; None for everything."""
    if name == 'pull_request':  # checked out merged: the first parent is the target branch
        return changed('HEAD^1', 'HEAD'), 'what the pull request changes'
    if name == 'push' and ref in ('refs/heads/dev', MAIN):
        before = event.get('before') or ''
        if not before.strip('0') or event.get('forced'):
            return None, 'a push whose changes cannot be told'
        return changed(before, 'HEAD'), 'what the push changed'
    return None, f'{name} on {ref}'


def github() -> int:
    try:
        with open(os.environ['GITHUB_EVENT_PATH'], encoding='utf-8') as f:
            event = json.load(f)
        files, why = of_event(os.environ['GITHUB_EVENT_NAME'], os.environ['GITHUB_REF'], event)
    except (KeyError, OSError, ValueError, subprocess.CalledProcessError) as e:
        files, why = None, f'the changes cannot be told ({type(e).__name__})'
    print(f'{why}: {"everything" if files is None else f"{len(files)} files"}')
    jobs = list(JOBS) if files is None else say(files)
    if os.environ.get('GITHUB_REF') == MAIN:
        jobs = [job for job in JOBS if job in jobs or job != MAC]
        print(f'main: {", ".join(jobs)}')
    with open(os.environ['GITHUB_OUTPUT'], 'a', encoding='utf-8') as f:
        f.write(f'jobs={json.dumps(jobs)}\n')
    return 0


def say(files: list[str]) -> list[str]:
    for f in files:
        if not jobs_of(f)[1]:
            print(f'no rule knows {f}: everything runs')
    asked = plan(files)
    for job, by in asked.items():
        print(f'{job:14}' + (f'runs: {by[0]}' + (f' and {len(by) - 1} more' if len(by) > 1 else '') if by else '-'))
    return [job for job, by in asked.items() if by]


def jobs_of_run() -> list[dict]:
    """What GitHub says about the jobs of this try of the run. The token needs no more than `actions: read`."""
    env = os.environ
    url = (f'{env["GITHUB_API_URL"]}/repos/{env["GITHUB_REPOSITORY"]}/actions/runs/{env["GITHUB_RUN_ID"]}'
           f'/attempts/{env["GITHUB_RUN_ATTEMPT"]}/jobs?per_page=100')
    request = urllib.request.Request(url, headers={'Accept': 'application/vnd.github+json', 'Authorization': f'Bearer {env["GITHUB_TOKEN"]}'})
    for wait in (3, 10, 0):
        try:
            with urllib.request.urlopen(request, timeout=20) as answer:
                return json.load(answer)['jobs']
        except (OSError, http.client.HTTPException, ValueError, KeyError) as e:
            print(f'the jobs of this run cannot be read: {e}')
            time.sleep(wait)
    return []


def had_no_runner(name: str, jobs: list[dict]) -> bool:
    """Whether GitHub ended this job without ever giving it a machine. One that hung or was stopped has a runner and steps."""
    found = [job for job in jobs if job.get('name') == name]
    if len(found) != 1:
        return False
    job = found[0]
    return (job.get('status'), job.get('conclusion')) == ('completed', 'cancelled') and job.get('steps') == [] \
        and job.get('runner_id', 1) in (0, None) and job.get('runner_name', '?') in ('', None)


def result(needs: dict, read_jobs=jobs_of_run) -> tuple[list[str], bool]:
    """What is wrong with the run; nothing if all that had to run succeeded and the rest was left out. And whether the Mac's
    tests were left out because GitHub had no Mac, which is no fault of the change."""
    try:
        planned = set(json.loads(needs['plan']['outputs']['jobs']))
    except (KeyError, TypeError, ValueError):
        return ['the plan gave no answer'], False
    bad = [f'{job} has no result' for job in JOBS if job not in needs]
    no_mac = False
    for job, it in needs.items():
        had_to = job not in JOBS or job in planned
        if it['result'] == 'success' or it['result'] == 'skipped' and not had_to:
            continue
        if job == MAC and it['result'] == 'cancelled' and had_no_runner(job, read_jobs()):
            no_mac = True
            continue
        bad.append(f'{job}: {it["result"]}' + (', and it had to run' if it['result'] == 'skipped' else ''))
    return bad, no_mac


NOT_RUN = ("The tests of visionOS's app installer did NOT run: GitHub never gave the job `installer` a Mac. This says nothing about "
           'the change, good or bad. GitHub still shows that job, and with it the run, as failed. To run them: start the job again, '
           'or `scripts/build-vision-installer.sh test` on a Mac.')


def tell_not_run() -> None:
    """On the run's page: as an annotation and in its summary."""
    print(f"::warning title=The installer's tests did NOT run::{NOT_RUN}")
    if os.environ.get('GITHUB_STEP_SUMMARY'):
        with open(os.environ['GITHUB_STEP_SUMMARY'], 'a', encoding='utf-8') as f:
            f.write(f"### The installer's tests did NOT run\n\n{NOT_RUN}\n")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('--base', default='origin/dev')
    parser.add_argument('--head')
    parser.add_argument('--files', nargs='+')
    parser.add_argument('--github', action='store_true')
    parser.add_argument('--result', action='store_true')
    args = parser.parse_args()
    if args.github:
        return github()
    if args.result:
        bad, no_mac = result(json.loads(os.environ['NEEDS']))
        if no_mac:
            tell_not_run()
        print('\n'.join(bad) or ('all the others that had to run succeeded' if no_mac else 'all that had to run succeeded'))
        return 1 if bad else 0
    if args.files:
        files = args.files
    else:
        since = git('merge-base', args.base, args.head or 'HEAD').strip()
        new = [] if args.head else [f for f in git('ls-files', '--others', '--exclude-standard', '-z').split('\0') if f]
        files = changed(since, *([args.head] if args.head else [])) + new
    print(f'{len(files)} files')
    say(files)
    print('repository    always runs')
    return 0


if __name__ == '__main__':
    sys.exit(main())
