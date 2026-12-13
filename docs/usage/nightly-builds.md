<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright 2026 the NXAevora contributors -->

# Nightly builds

A nightly build is a copy of NXAevora Engine for Windows x64. One is made each day that the `main` branch has a new commit that passed the build and the tests. The builds are published as releases of the public repository [NXAevora-Nightly](https://github.com/nxaevora/NXAevora-Nightly). With a nightly build, you do not build the engine yourself. This guide tells you where to download it, what the download holds and how to check it.

The nightly build has no launcher yet. You still recompile your own copy of the game with the engine command line. The commands are in the [command line reference](../dev/engine/cli.md).

## Download the build

1. Open the [releases of NXAevora-Nightly](https://github.com/nxaevora/NXAevora-Nightly/releases).
2. Open the newest release. Its name gives the date and the short commit, for example `Nightly 2026-12-14 (abc1234)`. The newest release is marked as the latest one.
3. Download `NXAevora-windows-x86_64.zip` and `NXAevora-windows-x86_64.zip.sha256`.

The repository keeps the ten newest nightly builds. An older release is deleted.

## What the zip holds

The zip has one folder, `NXAevora`. The folder holds these parts.

- `bin`: the engine program, `nxaevora-engine.exe`, and the libraries that it needs. These libraries come from MSYS2.
- `share/licenses`: the licence texts of those libraries and of the other third-party parts of the engine.
- `SOURCES.md`: the version and the source of each third-party part, and the MSYS2 packages that give the libraries.

The zip does not hold any game files or keys. It does not hold the DLSS, FSR or XeSS libraries either. The guides for [DLSS](dlss.md) and [FSR and XeSS](fsr-and-xess.md) tell you how to add them.

## Before you use a nightly build

A nightly build passed the build and the test suite of the main repository. Nobody has played the game with it. It can have bugs that a stable release does not have.

The program is not signed. Windows SmartScreen can show a warning when you start it.

## Check the download

The `.sha256` file holds the SHA-256 checksum of the zip. In PowerShell, go to the folder that holds the two files and run this command.

```powershell
Get-FileHash .\NXAevora-windows-x86_64.zip -Algorithm SHA256
```

The hash that the command prints must be the same as the first word of the `.sha256` file. The letter case can differ, because the command prints capital letters and the file holds small ones. Do not use a zip whose hash differs from the file.

## Licence and source

NXAevora is free software under the GNU General Public License, version 3 or later (GPL-3.0-or-later). The [licence text](../../LICENSE) is in the main repository.

Each release names the commit of the main repository that the build came from. The notes of the release hold a line that starts with `Source:` and links to that commit. `SOURCES.md` in the zip lists the source of each third-party part.

## Report a problem

Report a problem in the [issues of the main repository](https://github.com/nxaevora/NXAevora/issues). Name the nightly build that you used, with its date or its short commit.
