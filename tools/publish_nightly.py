#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the ScarletNX contributors
# Copyright 2026 the NXAevora contributors
"""Publish a nightly of NXAevora in the nightly repository.

This file ports the nightly path of engine/scripts/publish-builds.py and engine/scripts/nightly-notes.py. It reads the
Windows zip and SOURCES.md that the build uploaded, makes the release of the commit in --to, writes its notes, uploads
the zip with its sha256 file and deletes the nightlies past --keep.

    tools/publish_nightly.py --repo OWNER/REPO --to OWNER/NIGHTLY --sha SHA --artifacts DIR [--keep N] [--dry-run]

The tag is nightly-<date>-<sha7>; the date is the committer date of the commit in UTC. A release with that tag already
there stops the tool without a write. GH_TOKEN reads --repo and NIGHTLY_TOKEN reads and writes --to. The tool uses the
gh command, as the upstream scripts do.

    tools/publish_nightly.py --repo OWNER/REPO --to OWNER/NIGHTLY --find-run

That form writes the newest successful push run of ci.yml on main to GITHUB_OUTPUT (its id and its head sha), for the
workflow to download that run's artifact. It prints one line and exits 0 when there is no such run, or when the commit
of that run has a nightly in --to. GH_TOKEN reads --repo and NIGHTLY_TOKEN reads --to.
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ARTIFACT_ZIP = 'NXAevora-windows-x86_64.zip'
ARTIFACT_SOURCES = 'SOURCES.md'
TAG_PREFIX = 'nightly-'
SHA256_SUFFIX = '.sha256'
# the commits listed in the notes before the line that counts the others
MOST_COMMITS = 50
# how many nightlies stay in the nightly repository when --keep is not given
DEFAULT_KEEP = 10
PAGE_SIZE = 100
WORKFLOW = 'ci.yml'
BRANCH = 'main'
USAGE_URL = 'https://github.com/nxaevora/NXAevora/tree/main/docs/usage'
LICENSE_URL = 'https://github.com/nxaevora/NXAevora/blob/main/LICENSE'
SOURCE = re.compile(
    r'^Source: https://github\.com/[^/\s]+/[^/\s]+/commit/([0-9a-f]{40})$',
    re.MULTILINE,
)
# what every nightly's notes say, in plain prose
FIXED_NOTES = (
    'This program is not signed.',
    '',
    'This nightly passed the build and the ctest suite, but it is not tested in a game run.',
    '',
    'It holds no game files, keys or game code. The player recompiles from their own decrypted game.',
    '',
    f'The DLSS, FSR and XeSS libraries are not included. See {USAGE_URL}.',
    '',
    f'The licence is GPL-3.0-or-later. See {LICENSE_URL}.',
)


def published(release):
    """a release's order: when it was published"""
    return release.get('published_at') or release.get('created_at') or ''


def gh(args, token, data=None, write=False, dry=False):
    """the gh command with token; a dry run prints a write instead of making it"""
    if write and dry:
        print('would run: gh', ' '.join(args), json.dumps(data) if data is not None else '')
        return {}
    command = shutil.which('gh')
    if not command:
        raise RuntimeError('gh is not on PATH: it is needed to read and write the repositories')
    run = subprocess.run(
        [command, *args],
        input=json.dumps(data) if data is not None else None,
        capture_output=True,
        text=True,
        env=dict(os.environ, GH_TOKEN=token),
        check=False,
    )
    if run.returncode:
        raise RuntimeError(f'gh {" ".join(args)}: {run.stderr.strip() or run.stdout.strip()}')
    return json.loads(run.stdout) if run.stdout.strip() else {}


def list_releases(to, token):
    """every release of the nightly repository, 100 a page"""
    items, page = [], 1
    while True:
        got = gh(
            ['api', '-X', 'GET', f'repos/{to}/releases', '-f', f'per_page={PAGE_SIZE}', '-f', f'page={page}'],
            token,
        )
        if isinstance(got, dict):
            got = got.get('releases', [])
        items.extend(got)
        if len(got) < PAGE_SIZE:
            return items
        page += 1


def previous_sha(releases, tag):
    """the full sha of the newest earlier nightly, from the Source: line of its notes"""
    older = [r for r in releases
             if r['tag_name'].startswith(TAG_PREFIX) and r['tag_name'] != tag and not r.get('draft')]
    older.sort(key=published, reverse=True)
    for release in older:
        match = SOURCE.search(release.get('body') or '')
        if match:
            return match.group(1)
    return ''


def commit_date(repo, sha, token):
    """the committer date of the commit in UTC, as YYYY-MM-DD"""
    commit = gh(['api', f'repos/{repo}/commits/{sha}'], token)
    date = ((commit.get('commit') or {}).get('committer') or {}).get('date') or ''
    if not date:
        raise RuntimeError(f'commit {sha} of {repo} has no committer date')
    return date[:10]


def commits_since(repo, previous, sha, token):
    """the commits from previous to sha, newest first, from the compare API"""
    if not previous:
        return []
    data = gh(['api', f'repos/{repo}/compare/{previous}...{sha}'], token)
    commits = []
    for item in data.get('commits', []):
        message = (item.get('commit') or {}).get('message') or ''
        commits.append({'sha': item['sha'], 'subject': message.splitlines()[0] if message else ''})
    commits.reverse()
    return commits


def latest_run(repo, token):
    """the newest successful push run of ci.yml on main, or None"""
    data = gh(
        [
            'api',
            '-X',
            'GET',
            f'repos/{repo}/actions/workflows/{WORKFLOW}/runs',
            '-f',
            'event=push',
            '-f',
            f'branch={BRANCH}',
            '-f',
            'status=success',
            '-f',
            'per_page=1',
        ],
        token,
    )
    runs = data.get('workflow_runs', []) if isinstance(data, dict) else []
    if not runs:
        return None
    return {'run': runs[0]['id'], 'sha': runs[0]['head_sha']}


def nightly_tag(sha, date):
    return f'{TAG_PREFIX}{date}-{sha[:7]}'


def nightly_name(sha, date):
    return f'Nightly {date} ({sha[:7]})'


def sha256_line(name, data):
    """a file's line in the format of sha256sum"""
    return f'{hashlib.sha256(data).hexdigest()}  {name}'


def release_notes(repo, sha, previous, commits, sources):
    """the notes: the source, the changes since the previous nightly, SOURCES.md and the fixed sentences"""
    url = f'https://github.com/{repo}'
    lines = [f'Source: {url}/commit/{sha}', '']
    if previous:
        lines += [f'Changes since the previous nightly ({previous[:7]}):', '']
        for commit in commits[:MOST_COMMITS]:
            lines.append(f'- {commit["sha"][:7]} {commit["subject"]}')
        if len(commits) > MOST_COMMITS:
            lines.append(f'- and {len(commits) - MOST_COMMITS} more: {url}/compare/{previous}...{sha}')
        lines.append('')
    lines += [sources.rstrip(), '']
    lines += FIXED_NOTES
    return '\n'.join(lines) + '\n'


def artifact_file(folder, name):
    """the file of the downloaded artifact, which stops the tool when it is not there"""
    path = Path(folder) / name
    if not path.is_file():
        raise RuntimeError(f'{path} is missing: the run did not upload {name}')
    return path


def nightly_branch(to, token):
    """the default branch of the nightly repository, which the release stands on"""
    info = gh(['api', f'repos/{to}'], token)
    branch = info.get('default_branch') or ''
    if not branch:
        raise RuntimeError(f'{to} has no default branch: a nightly release needs a target')
    if not gh(['api', f'repos/{to}/commits?per_page=1'], token):
        raise RuntimeError(f'{to} has no commit: a nightly release needs a commit to stand on')
    return branch


def create_release(to, tag, name, body, branch, files, token, dry):
    """a draft release of tag, then its files, then the published release"""
    fields = {
        'tag_name': tag,
        'target_commitish': branch,
        'name': name,
        'body': body,
        'prerelease': False,
        'draft': True,
    }
    made = gh(['api', '-X', 'POST', f'repos/{to}/releases', '--input', '-'], token, data=fields, write=True, dry=dry)
    gh(['release', 'upload', tag, *map(str, files), '--repo', to, '--clobber'], token, write=True, dry=dry)
    release_id = made.get('id', 'RELEASE_ID') if isinstance(made, dict) else 'RELEASE_ID'
    gh(['api', '-X', 'PATCH', f'repos/{to}/releases/{release_id}', '--input', '-'], token,
       data={'draft': False, 'make_latest': 'true'}, write=True, dry=dry)


def delete_release(to, release, token, dry):
    """a release and its tag"""
    gh(['api', '-X', 'DELETE', f'repos/{to}/releases/{release["id"]}'], token, write=True, dry=dry)
    try:
        gh(['api', '-X', 'DELETE', f'repos/{to}/git/refs/tags/{release["tag_name"]}'], token, write=True, dry=dry)
    except RuntimeError as error:
        if 'Reference does not exist' not in str(error):
            raise


def prune(to, token, keep, dry):
    """delete the nightlies past the newest keep, and no other release"""
    nightly = [release for release in list_releases(to, token)
               if release['tag_name'].startswith(TAG_PREFIX) and not release.get('draft')]
    nightly.sort(key=published, reverse=True)
    for release in nightly[keep:]:
        delete_release(to, release, token, dry)


def write_output(values):
    """the step outputs of GitHub Actions, when it runs there"""
    path = os.environ.get('GITHUB_OUTPUT', '')
    if not path:
        return
    with open(path, 'a', encoding='utf-8') as handle:
        for key, value in values.items():
            handle.write(f'{key}={value}\n')


def find_run(args):
    """write the newest successful push run to the step outputs, or say there is none"""
    repo_token = os.environ.get('GH_TOKEN', '')
    nightly_token = os.environ.get('NIGHTLY_TOKEN', '')
    if not nightly_token:
        raise SystemExit('NIGHTLY_TOKEN is not set: the secret is needed to read the nightly repository')
    run = latest_run(args.repo, repo_token)
    if not run:
        print(f'no successful push run of {WORKFLOW} on {BRANCH}: nothing to publish')
        return 0
    date = commit_date(args.repo, run['sha'], repo_token)
    tag = nightly_tag(run['sha'], date)
    if any(release['tag_name'] == tag for release in list_releases(args.to, nightly_token)
           if not release.get('draft')):
        print(f'{tag} is already published: nothing to do')
        return 0
    write_output({'run': run['run'], 'sha': run['sha']})
    print(f'run {run["run"]} of {WORKFLOW} at {run["sha"]}')
    return 0


def publish(args):
    nightly_token = os.environ.get('NIGHTLY_TOKEN', '')
    if not nightly_token:
        raise SystemExit('NIGHTLY_TOKEN is not set: the secret is needed to write in the nightly repository')
    repo_token = os.environ.get('GH_TOKEN', '')
    date = commit_date(args.repo, args.sha, repo_token)
    tag = nightly_tag(args.sha, date)
    name = nightly_name(args.sha, date)
    releases = list_releases(args.to, nightly_token)
    existing = next((release for release in releases if release['tag_name'] == tag), None)
    if existing and not existing.get('draft'):
        print(f'{tag} is already published: nothing to do')
        return 0
    if existing:
        delete_release(args.to, existing, nightly_token, args.dry_run)
        releases = [release for release in releases if release['tag_name'] != tag]
    branch = nightly_branch(args.to, nightly_token)
    previous = previous_sha(releases, tag)
    commits = commits_since(args.repo, previous, args.sha, repo_token)
    sources = artifact_file(args.artifacts, ARTIFACT_SOURCES).read_text(encoding='utf-8')
    body = release_notes(args.repo, args.sha, previous, commits, sources)
    zip_path = artifact_file(args.artifacts, ARTIFACT_ZIP)
    digest_path = Path(args.artifacts) / f'{ARTIFACT_ZIP}{SHA256_SUFFIX}'
    if not args.dry_run:
        digest_path.write_text(f'{sha256_line(ARTIFACT_ZIP, zip_path.read_bytes())}\n', encoding='utf-8')
    create_release(args.to, tag, name, body, branch, (zip_path, digest_path), nightly_token, args.dry_run)
    prune(args.to, nightly_token, args.keep, args.dry_run)
    print(f'{"would publish" if args.dry_run else "published"} {tag}')
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(description='Publish a nightly of NXAevora in the nightly repository.')
    parser.add_argument('--repo', required=True, help='the repository the build comes from')
    parser.add_argument('--to', help='the nightly repository')
    parser.add_argument('--sha', help='the full sha of the built commit')
    parser.add_argument('--artifacts', help='the folder the run artifact was downloaded to')
    parser.add_argument('--keep', type=int, default=DEFAULT_KEEP, help='how many nightlies stay')
    parser.add_argument('--dry-run', action='store_true', help='print each write instead of making it')
    parser.add_argument('--find-run', action='store_true', help='find the newest successful push run and stop')
    args = parser.parse_args(argv)
    if args.keep < 1:
        parser.error('--keep must be 1 or more')
    try:
        if args.find_run:
            if not args.to:
                parser.error('--to is required to find a run')
            return find_run(args)
        for name in ('to', 'sha', 'artifacts'):
            if not getattr(args, name):
                parser.error(f'--{name} is required to publish')
        return publish(args)
    except RuntimeError as error:
        raise SystemExit(f'error: {error}')


if __name__ == '__main__':
    sys.exit(main())
