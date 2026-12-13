# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Tests of tools/publish_nightly.py against a fake gh (a small GitHub kept in a JSON file): the tag and the name from
a sha and a date, the sha256 line, the notes of a first nightly and of a later one, the cap of the commit list,
SOURCES.md, the fixed sentences, a tag that is already there, an empty token, an empty nightly repository, the
pruning of the older nightlies and a dry run that writes nothing. Offline."""

import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import publish_nightly as nightly  # noqa: E402

TOOL = Path(__file__).resolve().parent / 'publish_nightly.py'
REPO = 'nxaevora/NXAevora'
TO = 'nxaevora/NXAevora-Nightly'
SHA = 'abcdef1234567890abcdef1234567890abcdef12'
DATE = '2026-12-13'
TAG = 'nightly-2026-12-13-abcdef1'
PREVIOUS = '0123456789abcdef0123456789abcdef01234567'
ZIP = 'NXAevora-windows-x86_64.zip'
SOURCES = 'SOURCES.md'
ZIP_BYTES = b'nightly zip\n'
ZIP_SHA256 = '6b72a4614372e89ce2d08916f480a855a9b43d2aff84065ad8e9ca16fbeb1a15'
SOURCES_TEXT = 'Commit: https://github.com/nxaevora/NXAevora/commit/abcdef1\n\nThird-party sources: none.\n'
USAGE = 'https://github.com/nxaevora/NXAevora/tree/main/docs/usage'
LICENSE = 'https://github.com/nxaevora/NXAevora/blob/main/LICENSE'

FAKE_GH = r'''#!/usr/bin/env python3
import json
import os
import re
import sys

with open(os.environ['FAKE_GH_STATE'], encoding='utf-8') as handle:
    state = json.load(handle)
args = sys.argv[1:]
TOKEN = os.environ.get('GH_TOKEN')
REPO_NAME = os.environ.get('FAKE_GH_REPO', 'nxaevora/NXAevora')
TO_NAME = os.environ.get('FAKE_GH_TO', 'nxaevora/NXAevora-Nightly')
TOKENS = {
    REPO_NAME: os.environ.get('FAKE_GH_REPO_TOKEN', 'repo-token'),
    TO_NAME: os.environ.get('FAKE_GH_NIGHTLY_TOKEN', 'nightly-token'),
}
with open(os.environ['FAKE_GH_LOG'], 'a', encoding='utf-8') as log:
    log.write(json.dumps({'args': args, 'token': os.environ.get('GH_TOKEN')}) + '\n')


def save():
    with open(os.environ['FAKE_GH_STATE'], 'w', encoding='utf-8') as handle:
        json.dump(state, handle)


def out(value):
    print(json.dumps(value))


def stop(text):
    sys.stderr.write(text + '\n')
    sys.exit(1)


def guard(name):
    want = TOKENS.get(name)
    if want is not None and TOKEN != want:
        stop('%s needs token %s, got %s' % (name, want, TOKEN))


def stored(name):
    return state['repos'].get(name, {})


if args[:2] == ['release', 'upload']:
    end = args.index('--repo')
    repo, tag = args[end + 1], args[2]
    guard(repo)
    if state.get('fail_upload'):
        stop('gh: upload failed (HTTP 500)')
    release = next((r for r in state['releases'].get(repo, []) if r['tag_name'] == tag), None) or stop('release not found')
    for path in args[3:end]:
        name = os.path.basename(path)
        release['assets'] = [a for a in release['assets'] if a['name'] != name]
        state['next'] += 1
        with open(path, 'rb') as handle:
            data = handle.read()
        release['assets'].append({'id': state['next'], 'name': name, 'size': len(data)})
    save()
    sys.exit(0)

assert args[0] == 'api', args
method = args[args.index('-X') + 1] if '-X' in args else 'GET'
target = [a for a in args[1:] if not a.startswith('-') and a not in ('GET', 'POST', 'PATCH', 'PUT', 'DELETE')][0]
route, _, query = target.partition('?')
query = dict(part.split('=', 1) for part in query.split('&') if part)
parts = route.split('/')
if len(parts) >= 3 and parts[0] == 'repos':
    guard('/'.join(parts[1:3]))
for index, arg in enumerate(args):
    if arg in ('-f', '--raw-field') and index + 1 < len(args):
        key, _, value = args[index + 1].partition('=')
        query[key] = value
data = json.load(sys.stdin) if '--input' in args else None
page, per = int(query.get('page', 1)), int(query.get('per_page', 30))


def listing(items):
    out(items[(page - 1) * per:page * per])


commit = re.fullmatch(r'repos/([^/]+/[^/]+)/commits/([0-9a-f]+)', route)
commits = re.fullmatch(r'repos/([^/]+/[^/]+)/commits', route)
compare = re.fullmatch(r'repos/([^/]+/[^/]+)/compare/([0-9a-f]+)\.\.\.([0-9a-f]+)', route)
release = re.fullmatch(r'repos/([^/]+/[^/]+)/releases/(\d+)', route)
releases = re.fullmatch(r'repos/([^/]+/[^/]+)/releases', route)
tag = re.fullmatch(r'repos/([^/]+/[^/]+)/git/refs/tags/(.+)', route)
runs = re.fullmatch(r'repos/([^/]+/[^/]+)/actions/workflows/ci\.yml/runs', route)
repo = re.fullmatch(r'repos/([^/]+/[^/]+)', route)
if commit and method == 'GET':
    out({'sha': commit.group(2), 'commit': {'committer': {'date': stored(commit.group(1)).get('date')},
                                            'message': 'a commit'}})
elif compare and method == 'GET':
    out({'commits': stored(compare.group(1)).get('compare', [])})
elif releases and method == 'GET':
    listing(sorted(state['releases'].get(releases.group(1), []), key=lambda r: r['published_at'], reverse=True))
elif releases and method == 'POST':
    state['next'] += 1
    state['clock'] = state.get('clock', 0) + 1
    made = dict(data, id=state['next'], assets=[],
                published_at='2026-12-13T00:00:%02dZ' % state['clock'],
                html_url='https://github.com/%s/releases/tag/%s' % (releases.group(1), data['tag_name']))
    state['releases'].setdefault(releases.group(1), []).append(made)
    save()
    out(made)
elif release and method == 'PATCH':
    items = state['releases'].get(release.group(1), [])
    updated = next((r for r in items if r['id'] == int(release.group(2))), None) or stop('release not found')
    updated.update(data)
    save()
    out(updated)
elif release and method == 'DELETE':
    items = state['releases'].get(release.group(1), [])
    state['releases'][release.group(1)] = [r for r in items if r['id'] != int(release.group(2))]
    save()
elif tag and method == 'DELETE':
    tags = state.setdefault('tags', {}).setdefault(tag.group(1), {})
    if tag.group(2) not in tags:
        stop('gh: Reference does not exist (HTTP 422)')
    del tags[tag.group(2)]
    save()
elif runs and method == 'GET':
    out({'workflow_runs': stored(runs.group(1)).get('runs', [])})
elif commits and method == 'GET':
    listing(stored(commits.group(1)).get('commits', []))
elif repo and method == 'GET':
    out({'default_branch': stored(repo.group(1)).get('default_branch', 'main')})
else:
    stop('unhandled: %s' % route)
'''


class TagTests(unittest.TestCase):
    def test_tag_and_name(self):
        self.assertEqual(nightly.nightly_tag(SHA, DATE), TAG)
        self.assertEqual(nightly.nightly_name(SHA, DATE), 'Nightly 2026-12-13 (abcdef1)')

    def test_sha256_line(self):
        self.assertEqual(
            nightly.sha256_line(ZIP, ZIP_BYTES),
            f'{ZIP_SHA256}  {ZIP}',
        )


class NotesTests(unittest.TestCase):
    def test_first_nightly(self):
        text = nightly.release_notes(REPO, SHA, '', [], SOURCES_TEXT)
        self.assertIn(f'Source: https://github.com/{REPO}/commit/{SHA}', text)
        self.assertNotIn('/compare/', text)
        self.assertIn(SOURCES_TEXT.strip(), text)
        for part in ('not signed', 'ctest', 'no game files', 'DLSS', 'GPL-3.0-or-later', USAGE, LICENSE):
            self.assertIn(part, text)

    def test_the_changes_since_the_previous_nightly(self):
        commits = [
            {'sha': 'a' * 40, 'subject': 'the newest change'},
            {'sha': 'b' * 40, 'subject': 'an older change'},
        ]
        text = nightly.release_notes(REPO, SHA, PREVIOUS, commits, SOURCES_TEXT)
        self.assertIn('- aaaaaaa the newest change', text)
        self.assertIn('- bbbbbbb an older change', text)
        self.assertNotIn(' more:', text)

    def test_more_than_the_cap(self):
        commits = [{'sha': f'{number:040x}', 'subject': f'change {number}'} for number in range(51)]
        text = nightly.release_notes(REPO, SHA, PREVIOUS, commits, SOURCES_TEXT)
        self.assertEqual(text.count('\n- '), 51)
        self.assertIn(f'- and 1 more: https://github.com/{REPO}/compare/{PREVIOUS}...{SHA}', text)


class PreviousTests(unittest.TestCase):
    def test_the_full_sha_from_the_newest_source_line(self):
        releases = [
            {'tag_name': 'nightly-2026-12-01-1111111', 'published_at': '2026-12-01T00:00:00Z',
             'body': f'Source: https://github.com/{REPO}/commit/{"a" * 40}'},
            {'tag_name': 'nightly-2026-12-02-2222222', 'published_at': '2026-12-02T00:00:00Z',
             'body': f'Source: https://github.com/{REPO}/commit/{"b" * 40}'},
        ]
        self.assertEqual(nightly.previous_sha(releases, TAG), 'b' * 40)


class FakeGitHub(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary.name)
        self.bin = self.root / 'bin'
        self.bin.mkdir()
        script = self.bin / 'fake_gh.py'
        script.write_text(FAKE_GH, encoding='utf-8')
        if os.name == 'nt':
            (self.bin / 'gh.cmd').write_text(f'@"{sys.executable}" "{script}" %*\r\n', encoding='utf-8')
        else:
            launcher = self.bin / 'gh'
            launcher.write_text(FAKE_GH, encoding='utf-8')
            launcher.chmod(0o755)
        self.state_file = self.root / 'state.json'
        self.log_file = self.root / 'gh.log'
        self.artifacts = self.root / 'artifacts'
        self.artifacts.mkdir()
        (self.artifacts / ZIP).write_bytes(ZIP_BYTES)
        (self.artifacts / SOURCES).write_text(SOURCES_TEXT, encoding='utf-8')

    def tearDown(self):
        self.temporary.cleanup()

    def state(self, **changes):
        state = {
            'next': 1000,
            'clock': 0,
            'releases': {REPO: [], TO: []},
            'tags': {REPO: {}, TO: {}},
            'repos': {
                REPO: {'date': '2026-12-13T08:30:00Z', 'compare': []},
                TO: {'default_branch': 'main', 'commits': [{'sha': 'deadbeef'}]},
            },
        }
        state.update(changes)
        self.state_file.write_text(json.dumps(state), encoding='utf-8')

    def run_tool(self, *extra, env_extra=None):
        env = dict(
            os.environ,
            PATH=f'{self.bin}{os.pathsep}{os.environ["PATH"]}',
            FAKE_GH_STATE=str(self.state_file),
            FAKE_GH_LOG=str(self.log_file),
            FAKE_GH_REPO=REPO,
            FAKE_GH_TO=TO,
            FAKE_GH_REPO_TOKEN='repo-token',
            FAKE_GH_NIGHTLY_TOKEN='nightly-token',
            GH_TOKEN='repo-token',
            NIGHTLY_TOKEN='nightly-token',
        )
        env.update(env_extra or {})
        return subprocess.run(
            [
                sys.executable,
                str(TOOL),
                '--repo',
                REPO,
                '--to',
                TO,
                '--sha',
                SHA,
                '--artifacts',
                str(self.artifacts),
                *extra,
            ],
            capture_output=True,
            text=True,
            env=env,
            check=False,
        )

    def calls(self):
        if not self.log_file.exists():
            return []
        return [json.loads(line) for line in self.log_file.read_text(encoding='utf-8').splitlines()]

    def writes(self):
        writes = []
        for call in self.calls():
            args = call['args']
            method = args[args.index('-X') + 1] if '-X' in args else ''
            if method in ('POST', 'PATCH', 'PUT', 'DELETE') or args[0] == 'release':
                writes.append(call)
        return writes

    def releases(self):
        return json.loads(self.state_file.read_text(encoding='utf-8'))['releases'][TO]


class PublishTests(FakeGitHub):
    def test_publishes_a_release(self):
        self.state()
        done = self.run_tool('--keep', '10')
        self.assertEqual(done.returncode, 0, done.stderr)
        made = next(release for release in self.releases() if release['tag_name'] == TAG)
        self.assertEqual(made['name'], 'Nightly 2026-12-13 (abcdef1)')
        self.assertEqual(made['target_commitish'], 'main')
        self.assertFalse(made['prerelease'])
        self.assertEqual(made['make_latest'], 'true')
        self.assertIn(f'Source: https://github.com/{REPO}/commit/{SHA}', made['body'])
        self.assertIn(SOURCES_TEXT.strip(), made['body'])
        self.assertEqual(sorted(asset['name'] for asset in made['assets']), [ZIP, f'{ZIP}.sha256'])

    def test_existing_tag_publishes_nothing(self):
        self.state(
            releases={REPO: [], TO: [{'id': 1, 'tag_name': TAG, 'body': '', 'published_at': '2026-12-13T09:00:00Z',
                                      'assets': []}]},
            tags={REPO: {}, TO: {TAG: 'x'}},
        )
        done = self.run_tool()
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertIn(TAG, done.stdout)
        self.assertEqual(self.writes(), [])

    def test_empty_nightly_token_stops(self):
        self.state()
        done = self.run_tool(env_extra={'NIGHTLY_TOKEN': ''})
        self.assertNotEqual(done.returncode, 0)
        self.assertIn('NIGHTLY_TOKEN', done.stderr)
        self.assertEqual(self.calls(), [])

    def test_the_nightly_repository_needs_the_nightly_token(self):
        self.state()
        done = self.run_tool(env_extra={'NIGHTLY_TOKEN': 'repo-token'})
        self.assertNotEqual(done.returncode, 0)
        self.assertIn('nightly-token', done.stderr)
        self.assertEqual(self.releases(), [])

    def test_upload_failure_leaves_no_published_release(self):
        self.state(fail_upload=True)
        done = self.run_tool()
        self.assertNotEqual(done.returncode, 0)
        self.assertEqual([release for release in self.releases() if not release.get('draft')], [])

    def test_a_draft_of_a_failed_run_is_published_by_the_next_run(self):
        draft = {'id': 5, 'tag_name': TAG, 'draft': True, 'body': '',
                 'published_at': '2026-12-13T09:00:00Z', 'assets': []}
        self.state(
            releases={REPO: [], TO: [draft]},
            tags={REPO: {}, TO: {TAG: 'x'}},
        )
        done = self.run_tool()
        self.assertEqual(done.returncode, 0, done.stderr)
        made = [release for release in self.releases() if release['tag_name'] == TAG]
        self.assertEqual(len(made), 1)
        self.assertFalse(made[0]['draft'])
        self.assertEqual(sorted(asset['name'] for asset in made[0]['assets']), [ZIP, f'{ZIP}.sha256'])

    def test_keep_below_one_stops(self):
        self.state()
        done = self.run_tool('--keep', '0')
        self.assertNotEqual(done.returncode, 0)
        self.assertIn('--keep', done.stderr)
        self.assertEqual(self.writes(), [])

    def test_empty_nightly_repository_stops(self):
        self.state(
            repos={
                REPO: {'date': '2026-12-13T08:30:00Z', 'compare': []},
                TO: {'default_branch': 'main', 'commits': []},
            }
        )
        done = self.run_tool()
        self.assertNotEqual(done.returncode, 0)
        self.assertIn('no commit', done.stderr)
        self.assertEqual([call for call in self.writes() if 'POST' in call['args']], [])

    def test_pruning_keeps_the_newest_and_no_other_release(self):
        older = [
            ('nightly-2026-12-01-1111111', '2026-12-01T00:00:00Z'),
            ('nightly-2026-12-05-2222222', '2026-12-05T00:00:00Z'),
            ('nightly-2026-12-10-3333333', '2026-12-10T00:00:00Z'),
        ]
        releases = [
            {'id': index + 1, 'tag_name': tag,
             'body': f'Source: https://github.com/{REPO}/commit/{PREVIOUS}',
             'published_at': when, 'assets': []}
            for index, (tag, when) in enumerate(older)
        ]
        releases.append({'id': 90, 'tag_name': 'v1.0.0', 'body': 'a version',
                         'published_at': '2026-11-01T00:00:00Z', 'assets': []})
        self.state(
            releases={REPO: [], TO: releases},
            tags={REPO: {}, TO: {release['tag_name']: 'x' for release in releases}},
        )
        done = self.run_tool('--keep', '2')
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(
            {release['tag_name'] for release in self.releases()},
            {TAG, 'nightly-2026-12-10-3333333', 'v1.0.0'},
        )
        deleted = [
            call['args'][-1]
            for call in self.writes()
            if 'DELETE' in call['args'] and '/releases/' in call['args'][-1]
        ]
        self.assertEqual(
            sorted(deleted),
            [f'repos/{TO}/releases/1', f'repos/{TO}/releases/2'],
        )

    def test_prune_does_not_count_a_draft(self):
        older = [
            ('nightly-2026-12-01-1111111', '2026-12-01T00:00:00Z'),
            ('nightly-2026-12-02-2222222', '2026-12-02T00:00:00Z'),
            ('nightly-2026-12-03-3333333', '2026-12-03T00:00:00Z'),
            ('nightly-2026-12-04-4444444', '2026-12-04T00:00:00Z'),
        ]
        releases = [
            {'id': index + 1, 'tag_name': tag,
             'body': f'Source: https://github.com/{REPO}/commit/{PREVIOUS}',
             'published_at': when, 'assets': []}
            for index, (tag, when) in enumerate(older)
        ]
        draft = {'id': 99, 'tag_name': 'nightly-2026-12-06-6666666', 'draft': True, 'body': '',
                 'published_at': '2026-12-06T00:00:00Z', 'assets': []}
        releases.append(draft)
        self.state(
            releases={REPO: [], TO: releases},
            tags={REPO: {}, TO: {release['tag_name']: 'x' for release in releases}},
        )
        done = self.run_tool('--keep', '2')
        self.assertEqual(done.returncode, 0, done.stderr)
        remaining = self.releases()
        published = [release for release in remaining
                     if release['tag_name'].startswith(nightly.TAG_PREFIX) and not release.get('draft')]
        self.assertEqual(len(published), 2)
        self.assertIn(draft['tag_name'], {release['tag_name'] for release in remaining})
        deleted = [
            call['args'][-1]
            for call in self.writes()
            if 'DELETE' in call['args'] and '/releases/' in call['args'][-1]
        ]
        self.assertNotIn(f'repos/{TO}/releases/{draft["id"]}', deleted)

    def test_dry_run_writes_nothing(self):
        self.state()
        done = self.run_tool('--dry-run')
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(self.writes(), [])
        self.assertIn('would', done.stdout)

    def test_dry_run_writes_no_file(self):
        self.state()
        before = sorted(path.name for path in self.artifacts.iterdir())
        done = self.run_tool('--dry-run')
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertFalse((self.artifacts / f'{ZIP}.sha256').exists())
        self.assertEqual(sorted(path.name for path in self.artifacts.iterdir()), before)

    def test_find_run_writes_the_newest_successful_push_run(self):
        self.state(
            repos={
                REPO: {'date': '2026-12-13T08:30:00Z', 'compare': [],
                       'runs': [{'id': 77, 'head_sha': SHA}, {'id': 66, 'head_sha': 'b' * 40}]},
                TO: {'default_branch': 'main', 'commits': [{'sha': 'deadbeef'}]},
            }
        )
        output = self.root / 'output'
        output.write_text('', encoding='utf-8')
        done = self.run_tool('--find-run', env_extra={'GITHUB_OUTPUT': str(output)})
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(output.read_text(encoding='utf-8').splitlines(), ['run=77', f'sha={SHA}'])
        self.assertEqual(self.writes(), [])
        call = next(call for call in self.calls() if any('actions/workflows/ci.yml/runs' in arg for arg in call['args']))
        self.assertEqual(call['token'], 'repo-token')
        for part in ('event=push', 'branch=main', 'status=success'):
            self.assertIn(part, call['args'])

    def test_find_run_without_a_nightly_token_stops(self):
        self.state()
        done = self.run_tool('--find-run', env_extra={'NIGHTLY_TOKEN': ''})
        self.assertNotEqual(done.returncode, 0)
        self.assertIn('NIGHTLY_TOKEN', done.stderr)
        self.assertEqual(self.calls(), [])

    def test_find_run_ignores_a_draft(self):
        self.state(
            releases={REPO: [], TO: [{'id': 5, 'tag_name': TAG, 'draft': True, 'body': '',
                                      'published_at': '2026-12-13T09:00:00Z', 'assets': []}]},
            repos={
                REPO: {'date': '2026-12-13T08:30:00Z', 'compare': [], 'runs': [{'id': 77, 'head_sha': SHA}]},
                TO: {'default_branch': 'main', 'commits': [{'sha': 'deadbeef'}]},
            },
        )
        output = self.root / 'output'
        output.write_text('', encoding='utf-8')
        done = self.run_tool('--find-run', env_extra={'GITHUB_OUTPUT': str(output)})
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(output.read_text(encoding='utf-8').splitlines(), ['run=77', f'sha={SHA}'])

    def test_find_run_without_a_run_exits_zero(self):
        self.state()
        output = self.root / 'output'
        output.write_text('', encoding='utf-8')
        done = self.run_tool('--find-run', env_extra={'GITHUB_OUTPUT': str(output)})
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(output.read_text(encoding='utf-8'), '')
        self.assertEqual(len(done.stdout.strip().splitlines()), 1)

    def test_find_run_with_a_published_nightly_writes_nothing(self):
        self.state(
            releases={REPO: [], TO: [{'id': 1, 'tag_name': TAG, 'body': '',
                                      'published_at': '2026-12-13T09:00:00Z', 'assets': []}]},
            repos={
                REPO: {'date': '2026-12-13T08:30:00Z', 'compare': [], 'runs': [{'id': 77, 'head_sha': SHA}]},
                TO: {'default_branch': 'main', 'commits': [{'sha': 'deadbeef'}]},
            },
        )
        output = self.root / 'output'
        output.write_text('', encoding='utf-8')
        done = self.run_tool('--find-run', env_extra={'GITHUB_OUTPUT': str(output)})
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(output.read_text(encoding='utf-8'), '')
        self.assertEqual(len(done.stdout.strip().splitlines()), 1)
        self.assertEqual(self.writes(), [])


if __name__ == '__main__':
    unittest.main()
