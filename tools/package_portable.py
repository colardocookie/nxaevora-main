# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Build the portable NXAevora set as one zip. Run in an MSYS2 CLANG64 shell from the engine folder:

    python ../tools/package_portable.py --stage build/portable \
        --manifest build/default/sources-manifest.txt --output-dir ..

The stage is the output of ``cmake --install``. The script adds the DLLs the program loads, the MSYS2 licence
texts, and ``SOURCES.md``, checks the result, then writes ``NXAevora-windows-x86_64.zip``. The parsers, the text
and the checks are pure functions with tests; ``main`` runs ldd, pacman and the file copies.
"""

import argparse
import os
import re
import shlex
import shutil
import subprocess
import sys
import zipfile

import check_game_data
from repo_files import (
    EXIT_CLEAN,
    EXIT_ERROR,
    EXIT_VIOLATION,
    CheckError,
    file_name,
    file_suffix,
)

ZIP_NAME = "NXAevora-windows-x86_64.zip"
TOP_FOLDER = "NXAevora"
SOURCES_NAME = "SOURCES.md"
PROGRAM_NAME = "nxaevora-engine.exe"

BIN_DIR = "bin"
SHARE_DIR = "share"
ALLOWED_TOP = frozenset({BIN_DIR, SHARE_DIR})
BINARY_SUFFIXES = frozenset({".exe", ".dll"})
REFUSED_NAMES = frozenset({
    "snx_upscaler_dlss.dll",
    "nvngx_dlss.dll",
    "amd_fidelityfx_loader_vk.dll",
    "amd_fidelityfx_upscaler_vk.dll",
    "libxess.dll",
})
REFUSED_SUFFIXES = frozenset({".log", ".ini", ".hints", ".jitcache"})

CLANG64_PREFIX = "/clang64/"
CLANG64_BIN_PREFIX = "/clang64/bin/"
LICENCES_PREFIX = "/clang64/share/licenses/"
MSYS2_LICENCE_DIR = "share/licenses/msys2"
BUILD_PACKAGES_NAME = "build-packages.txt"
FFMPEG_PATCH = "share/licenses/scarletnx/FFmpeg/ffmpeg-vp9-nvdec.patch"
REPOSITORY_URL = "https://github.com/nxaevora/NXAevora/tree/"
MINGW_PACKAGES_URL = "https://github.com/msys2/MINGW-packages"

MANIFEST_COMMIT = "commit"
MANIFEST_PACKAGE = "package"
MANIFEST_ERROR = "error"
MANIFEST_FIELDS = 4
MANIFEST_ERROR_FIELDS = 3
LDD_NOT_FOUND = "not found"
OWNER_LINE = re.compile(r"\bis owned by (\S+) \S+\s*$")
ZIP_COMPRESSION = zipfile.ZIP_DEFLATED


class PackagingError(Exception):
    """A step of the packaging failed, with the command, path or package that failed."""


def parse_ldd(text):
    """Return the DLL paths below /clang64/bin, and stop on a dependency ldd cannot find."""
    paths = []
    for line in text.splitlines():
        line = line.strip()
        if not line:
            continue
        if LDD_NOT_FOUND in line:
            library = line.split("=>", 1)[0].strip()
            raise PackagingError("ldd: %s is not found" % library)
        fields = line.split("=>", 1)
        if len(fields) != 2:
            continue
        path = fields[1].strip().split(" ", 1)[0]
        if path.startswith(CLANG64_BIN_PREFIX) and path not in paths:
            paths.append(path)
    return paths


def parse_pacman_owner(text, dll):
    """Return the package that owns the DLL, from the output of pacman -Qo."""
    for line in text.splitlines():
        match = OWNER_LINE.search(line)
        if match:
            return match.group(1)
    raise PackagingError("pacman -Qo: no owner for DLL %s" % dll)


def parse_pacman_query(text):
    """Return the (package, version) pairs from the output of pacman -Q."""
    packages = []
    for line in text.splitlines():
        fields = line.split()
        if not fields:
            continue
        if len(fields) != 2:
            raise PackagingError("pacman -Q: unexpected line: " + line)
        packages.append((fields[0], fields[1]))
    return packages


def parse_pacman_files(text):
    """Return the file paths from the output of pacman -Ql."""
    paths = []
    for line in text.splitlines():
        fields = line.split(" ", 1)
        if len(fields) == 2 and fields[1]:
            paths.append(fields[1])
    return paths


def licence_relative_paths(paths, package, dll):
    """Return the licence files of the path list, relative to share/licenses."""
    relatives = []
    for path in paths:
        if path.startswith(LICENCES_PREFIX) and not path.endswith("/"):
            relatives.append(path[len(LICENCES_PREFIX):])
    if not relatives:
        raise PackagingError("no licence file for DLL %s in package %s" % (dll, package))
    return relatives


def parse_manifest(text):
    """Return the commit and the (name, version, url) packages of the manifest that sources_manifest.cmake wrote."""
    commit = ""
    packages = []
    errors = []
    for line in text.splitlines():
        line = line.strip()
        if not line:
            continue
        fields = line.split("|")
        kind = fields[0]
        if kind == MANIFEST_COMMIT:
            if len(fields) != 2 or not fields[1]:
                raise PackagingError("manifest: no commit: " + line)
            commit = fields[1]
        elif kind == MANIFEST_PACKAGE:
            if len(fields) != MANIFEST_FIELDS:
                raise PackagingError("manifest: incomplete package line: " + line)
            name, version, url = fields[1], fields[2], fields[3]
            if not name:
                raise PackagingError("manifest: package line has no name: " + line)
            if not version:
                raise PackagingError("manifest: package %s has no version" % name)
            if not url:
                raise PackagingError("manifest: package %s has no source URL" % name)
            packages.append((name, version, url))
        elif kind == MANIFEST_ERROR:
            if len(fields) != MANIFEST_ERROR_FIELDS:
                raise PackagingError("manifest: incomplete error line: " + line)
            name, reason = fields[1], fields[2]
            errors.append("%s: %s" % (name, reason))
        else:
            raise PackagingError("manifest: unknown line: " + line)
    if errors:
        raise PackagingError("manifest: " + "; ".join(errors))
    if not commit:
        raise PackagingError("manifest: no NXAevora commit")
    packages.sort(key=lambda item: item[0].lower())
    return commit, packages


def build_sources_markdown(commit, packages, msys2_packages):
    """Return the text of SOURCES.md for the commit, the CPM packages and the MSYS2 packages."""
    if not commit:
        raise PackagingError("SOURCES.md: no NXAevora commit")
    for name, version, url in packages:
        if not version:
            raise PackagingError("SOURCES.md: package %s has no version" % name)
        if not url:
            raise PackagingError("SOURCES.md: package %s has no source URL" % name)
    for name, version in msys2_packages:
        if not version:
            raise PackagingError("SOURCES.md: MSYS2 package %s has no version" % name)
    lines = [
        "# Sources",
        "",
        "## NXAevora",
        "",
        REPOSITORY_URL + commit,
        "",
        "## Third-party packages",
        "",
    ]
    for name, version, url in packages:
        lines.append("- %s %s: %s" % (name, version, url))
    lines.extend([
        "",
        "## MSYS2 packages",
        "",
        "The DLLs in bin/ come from these MSYS2 packages (%s):" % MINGW_PACKAGES_URL,
        "",
    ])
    for name, version in msys2_packages:
        lines.append("- %s %s" % (name, version))
    lines.extend([
        "",
        "## FFmpeg patch",
        "",
        FFMPEG_PATCH,
        "",
    ])
    return "\n".join(lines)


def is_allowed_path(relative):
    """A staged file is allowed at the root as SOURCES.md or below bin/ or share/."""
    if relative == SOURCES_NAME:
        return True
    parts = relative.split("/")
    return len(parts) > 1 and parts[0] in ALLOWED_TOP


def size_exempt(relative):
    """A program or DLL in bin/ skips the size rule only."""
    parts = relative.split("/")
    return len(parts) > 1 and parts[0] == BIN_DIR and file_suffix(relative) in BINARY_SUFFIXES


def classify_staged(relative, data, size):
    """Report each violation of one staged file, from its relative path, header bytes and size."""
    reasons = []
    name = file_name(relative)
    if name.lower() in REFUSED_NAMES:
        reasons.append("refused file name " + name)
    suffix = file_suffix(relative)
    if suffix in REFUSED_SUFFIXES:
        reasons.append("refused suffix " + suffix)
    if not is_allowed_path(relative):
        reasons.append("file outside %s/, %s/ and %s" % (BIN_DIR, SHARE_DIR, SOURCES_NAME))
    if size_exempt(relative):
        size = min(size, check_game_data.MAX_FILE_SIZE)
    reasons.extend(check_game_data.classify(relative, data, size))
    return reasons


def run_command(bash_path, command):
    """Run one command in the MSYS2 shell and return its standard output."""
    try:
        result = subprocess.run(
            [bash_path, "-lc", command],
            capture_output=True,
            encoding="utf-8",
            errors="replace",
            check=False,
        )
    except OSError as exc:
        raise PackagingError("%s: %s" % (command, exc)) from exc
    if result.returncode != 0:
        detail = result.stderr.strip() or "exit code %d" % result.returncode
        raise PackagingError("%s: %s" % (command, detail))
    return result.stdout


def read_text(path):
    try:
        with open(path, "r", encoding="utf-8") as handle:
            return handle.read()
    except OSError as exc:
        raise PackagingError("read %s: %s" % (path, exc)) from exc


def write_text(path, text):
    try:
        with open(path, "w", encoding="utf-8", newline="\n") as handle:
            handle.write(text)
    except OSError as exc:
        raise PackagingError("write %s: %s" % (path, exc)) from exc


def msys_root_from_python():
    """The clang64 prefix that holds the running Python, for the /clang64 paths of ldd and pacman."""
    root = os.path.dirname(os.path.dirname(os.path.abspath(sys.executable)))
    if os.path.basename(root).lower() != "clang64":
        raise PackagingError("run with the CLANG64 python, not %s" % sys.executable)
    return root


def bash_path_for(msys_root):
    return os.path.join(os.path.dirname(msys_root), "usr", "bin", "bash.exe")


def native_path(posix_path, msys_root):
    if not posix_path.startswith(CLANG64_PREFIX):
        raise PackagingError("path is outside %s: %s" % (CLANG64_PREFIX, posix_path))
    relative = posix_path[len(CLANG64_PREFIX):].replace("/", os.sep)
    return os.path.join(msys_root, relative)


def copy_program_dlls(stage, msys_root, shell):
    """Copy every /clang64/bin DLL of the program into the stage's bin folder."""
    program = os.path.join(stage, BIN_DIR, PROGRAM_NAME).replace(os.sep, "/")
    dll_paths = parse_ldd(shell("ldd " + shlex.quote(program)))
    bin_dir = os.path.join(stage, BIN_DIR)
    os.makedirs(bin_dir, exist_ok=True)
    for posix_path in dll_paths:
        source = native_path(posix_path, msys_root)
        destination = os.path.join(bin_dir, os.path.basename(posix_path))
        try:
            shutil.copy2(source, destination)
        except OSError as exc:
            raise PackagingError("copy %s: %s" % (source, exc)) from exc
    return dll_paths


def package_of_dll(dll, shell):
    try:
        output = shell("LC_ALL=C pacman -Qo " + shlex.quote(dll))
    except PackagingError as exc:
        raise PackagingError("no package owns DLL %s: %s" % (dll, exc)) from exc
    return parse_pacman_owner(output, dll)


def unique_packages(dll_paths, shell):
    packages = []
    first_dll = {}
    for dll in dll_paths:
        package = package_of_dll(dll, shell)
        if package not in first_dll:
            first_dll[package] = dll
            packages.append(package)
    packages.sort()
    return packages, first_dll


def pacman_versions(packages, shell):
    if not packages:
        return []
    command = "LC_ALL=C pacman -Q " + " ".join(shlex.quote(name) for name in packages)
    version_by_name = dict(parse_pacman_query(shell(command)))
    versions = []
    for name in packages:
        if name not in version_by_name:
            raise PackagingError("pacman -Q: no version for package %s" % name)
        versions.append((name, version_by_name[name]))
    return versions


def copy_msys2_licences(stage, packages, first_dll, msys_root, shell):
    """Copy each package's share/licenses tree and write build-packages.txt."""
    msys2_packages = pacman_versions(packages, shell)
    os.makedirs(os.path.join(stage, MSYS2_LICENCE_DIR), exist_ok=True)
    for package, _ in msys2_packages:
        files = parse_pacman_files(shell("LC_ALL=C pacman -Ql " + shlex.quote(package)))
        relatives = licence_relative_paths(files, package, first_dll[package])
        destination_root = os.path.join(stage, MSYS2_LICENCE_DIR, package)
        for relative in relatives:
            source = os.path.join(msys_root, "share", "licenses", relative.replace("/", os.sep))
            destination = os.path.join(destination_root, relative.replace("/", os.sep))
            os.makedirs(os.path.dirname(destination), exist_ok=True)
            try:
                shutil.copy2(source, destination)
            except OSError as exc:
                raise PackagingError("copy %s for package %s: %s" % (source, package, exc)) from exc
    write_text(
        os.path.join(stage, MSYS2_LICENCE_DIR, BUILD_PACKAGES_NAME),
        "".join("%s %s\n" % (name, version) for name, version in msys2_packages),
    )
    return msys2_packages


def check_stage(stage):
    """Return the (relative path, reasons) of each staged file that fails a check."""
    violations = []
    for root, dirs, files in os.walk(stage):
        dirs.sort()
        for name in sorted(files):
            path = os.path.join(root, name)
            relative = os.path.relpath(path, stage).replace(os.sep, "/")
            size, data = check_game_data.read_file(path)
            reasons = classify_staged(relative, data, size)
            if reasons:
                violations.append((relative, reasons))
    return violations


def make_zip(stage, zip_path):
    with zipfile.ZipFile(zip_path, "w", ZIP_COMPRESSION) as archive:
        for root, dirs, files in os.walk(stage):
            dirs.sort()
            for name in sorted(files):
                path = os.path.join(root, name)
                relative = os.path.relpath(path, stage).replace(os.sep, "/")
                archive.write(path, TOP_FOLDER + "/" + relative)


def run(options):
    stage = os.path.abspath(options.stage)
    output_dir = os.path.abspath(options.output_dir)
    manifest_path = os.path.abspath(options.manifest)
    msys_root = msys_root_from_python()
    bash_path = bash_path_for(msys_root)

    def shell(command):
        return run_command(bash_path, command)

    commit, packages = parse_manifest(read_text(manifest_path))
    os.makedirs(output_dir, exist_ok=True)
    dll_paths = copy_program_dlls(stage, msys_root, shell)
    package_names, first_dll = unique_packages(dll_paths, shell)
    msys2_packages = copy_msys2_licences(stage, package_names, first_dll, msys_root, shell)

    sources = build_sources_markdown(commit, packages, msys2_packages)
    write_text(os.path.join(output_dir, SOURCES_NAME), sources)
    write_text(os.path.join(stage, SOURCES_NAME), sources)

    violations = check_stage(stage)
    if violations:
        for relative, reasons in violations:
            print("%s: %s" % (relative, "; ".join(reasons)))
        return EXIT_VIOLATION

    make_zip(stage, os.path.join(output_dir, ZIP_NAME))
    return EXIT_CLEAN


def main(argv=None):
    parser = argparse.ArgumentParser(description="Build and check the portable NXAevora set.")
    parser.add_argument("--stage", required=True, help="the folder cmake --install wrote")
    parser.add_argument("--manifest", required=True, help="the sources-manifest.txt of the configure")
    parser.add_argument("--output-dir", required=True, help="where the zip and SOURCES.md go")
    options = parser.parse_args(argv)
    try:
        return run(options)
    except (PackagingError, CheckError) as exc:
        print("error: %s" % exc, file=sys.stderr)
        return EXIT_ERROR


if __name__ == "__main__":
    sys.exit(main())
