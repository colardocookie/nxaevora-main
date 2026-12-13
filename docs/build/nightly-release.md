<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Nightly builds: how they are made and kept working

A nightly build is the portable Windows zip of NXAevora Engine, made from a commit of `main` that passed the build and the tests. The zip is published each day as a release of the public repository `nxaevora/NXAevora-Nightly`. This page tells how the two workflows make the zip and the release, and what a maintainer does to keep them working. The player's view is in [nightly-builds.md](../usage/nightly-builds.md).

The work runs in two steps. The first step is the CI job of `ci.yml`, which makes the zip and keeps it as a workflow artifact. The second step is `publish.yml`, which runs once a day and publishes the newest zip that passed the first step.

## The CI job

The job `Windows build and test` in [ci.yml](../../.github/workflows/ci.yml) builds the engine and runs its tests, as [engine-build.md](engine-build.md) describes. Its name is the check that `main` requires, so keep the name the same. After the tests, the job makes the portable set in three steps.

1. `cmake --install build/default --prefix build/portable` copies the program and the files of the install into a stage folder.
2. `tools/package_portable.py` adds the DLLs that the program loads, the MSYS2 licence texts and `SOURCES.md`. It checks the result and writes `NXAevora-windows-x86_64.zip`. The zip has one top folder, `NXAevora`.
3. The job uploads the zip and `SOURCES.md` as the artifact `nxaevora-windows-x86_64`. GitHub keeps the artifact for 7 days.

The script finds each DLL with `ldd`. It finds the MSYS2 package that owns the DLL with `pacman`, and it copies the licence texts of that package. The package versions and the source URLs come from `build/default/sources-manifest.txt`. That file is written by `engine/cmake/sources_manifest.cmake` during the configure. If a CPM package has no version or no source URL, the manifest holds an error line, and the packaging stops. Check the manifest after you add a package.

The check of the staged files refuses these items. It refuses the DLSS, FSR and XeSS library names, the files with the suffixes `.log`, `.ini`, `.hints` and `.jitcache`, and any file outside `bin/`, `share/` and `SOURCES.md`. It also refuses the game data and the key material that `tools/check_game_data.py` looks for. The zip must not hold any of them.

The upload step runs on every CI run, pull requests included. Only a push run on `main` can become a nightly build.

## The publish workflow

[publish.yml](../../.github/workflows/publish.yml) runs at 18:00 UTC each day. It also runs when you start it by hand. Only one run publishes at a time, and a run that waits is not cancelled. The workflow has three steps.

1. `tools/publish_nightly.py --find-run` finds the newest successful push run of `ci.yml` on `main`. If there is no such run, or if the commit of that run already has a published nightly build, the step stops and nothing is published.
2. The workflow downloads the artifact of that run.
3. `tools/publish_nightly.py` publishes the release in `nxaevora/NXAevora-Nightly`.

The release has the tag `nightly-<date>-<sha7>`, where the date is the committer date of the commit in UTC, and `<sha7>` is the first seven characters of the commit. Its name is `Nightly <date> (<sha7>)`. The script publishes the release in three steps. It first creates a draft release, then it uploads the zip and a `.sha256` file, and then it publishes the draft as the latest release. After that, it deletes every nightly build past the newest 10. Drafts are not counted.

The notes of the release hold these parts. The first part is a `Source:` line that links to the commit. Next comes the list of commits since the previous nightly build, with a limit of 50 commits and a compare link for the rest. Then comes `SOURCES.md`. The last part is a fixed text that says the build is not signed, that nobody has played the game with it, that it holds no game files, keys or game code, and that the licence is GPL-3.0-or-later.

## The token

The publish workflow uses two tokens. `GH_TOKEN` is the token of the workflow itself. It reads the main repository, for the runs, the commits and the artifact. `NIGHTLY_TOKEN` is the secret that reads and writes the nightly repository. It is a fine-grained personal access token with Contents read and write permission on `nxaevora/NXAevora-Nightly` only. Give it no other repository and no other permission.

The token expires. Renew it before it expires, and store the new token as the secret `NIGHTLY_TOKEN` in the Actions secrets of the main repository. Once the token has expired, the publish run fails at its first call to the nightly repository.

## Scheduled runs

GitHub turns off a scheduled workflow after 60 days with no activity in the repository. While the workflow is off, the daily run does not start. Enable the workflow again in the Actions tab of the main repository. Then start a run by hand, so that the nightly build catches up.

## When a run fails

A run fails when a call to GitHub fails, when the artifact has expired, or when the zip or `SOURCES.md` is missing from the artifact.

A failed run can leave a draft release in the nightly repository. The next run deletes that draft only when it publishes the same commit, because it looks for a draft with the same tag. A draft of another commit stays in the repository until you delete it by hand.

No new nightly build appears when no commit gets a green run on `main`. An artifact lasts 7 days. If a commit has no nightly build and its artifact expires before a run publishes it, the download fails, and that commit gets no nightly build.

## Run it by hand

Open the Actions tab of the main repository, choose the workflow `Publish nightly`, and choose `Run workflow`. The run publishes the newest successful push run of `ci.yml` on `main`. It does not publish a commit that you choose.

To test the script without a write, run it on your computer with `--dry-run`. The script then prints each write instead of making it. The command needs the `gh` command, the two tokens in the environment as `GH_TOKEN` and `NIGHTLY_TOKEN`, and a folder that holds the zip and `SOURCES.md` of the commit.

```sh
python tools/publish_nightly.py --repo nxaevora/NXAevora --to nxaevora/NXAevora-Nightly \
  --sha <full commit sha> --artifacts <folder> --dry-run
```

## Tests

The tests of the two scripts are `tools/test_package_portable.py` and `tools/test_publish_nightly.py`. The workflow `repo-checks.yml` runs them with the other tests of the `tools` folder. The tests of `test_publish_nightly.py` use a fake `gh` command, so they need no network.
