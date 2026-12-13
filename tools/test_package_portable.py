# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the NXAevora contributors
"""Tests of tools/package_portable.py. Run from the repository root:

    python -m unittest discover -s tools -p "test_*.py"

The tests use literal command output, so they need no MSYS2, ldd or pacman.
"""

import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import package_portable as package  # noqa: E402

COMMIT = "0123456789abcdef0123456789abcdef01234567"
PACKAGE_NAME = "lz4"
PACKAGE_VERSION = "1.10.0"
PACKAGE_URL = "https://github.com/lz4/lz4/releases/download/v1.10.0/lz4-1.10.0.tar.gz"
MSYS2_NAME = "mingw-w64-clang-x86_64-llvm-libs"
MSYS2_VERSION = "23.1.4-1"
DLL = "libLLVM-23.dll"
MEGABYTE = 1024 * 1024

LDD_OUTPUT = (
    "\tntdll.dll => /c/WINDOWS/SYSTEM32/ntdll.dll (0x7ff895c70000)\n"
    "\tlibLLVM-23.dll => /clang64/bin/libLLVM-23.dll (0x7fff74f40000)\n"
    "\tlibc++.dll => /clang64/bin/libc++.dll (0x7fffac360000)\n"
)
LDD_NOT_FOUND = "\tlibmissing.dll => not found\n"
# The seven names of docs/build/engine-build.md:112-114, to check the parser against the hand steps it replaces.
DOCUMENTED_DLLS = (
    "libLLVM-23.dll",
    "libc++.dll",
    "libxml2-16.dll",
    "libzstd.dll",
    "libiconv-2.dll",
    "libffi-8.dll",
    "zlib1.dll",
)
LDD_DOCUMENTED_OUTPUT = "".join(
    "\t" + name + " => /clang64/bin/" + name + " (0x7fff00000000)\n" for name in DOCUMENTED_DLLS
)

OWNER_OUTPUT = "/clang64/bin/libLLVM-23.dll is owned by " + MSYS2_NAME + " " + MSYS2_VERSION + "\n"
QUERY_OUTPUT = MSYS2_NAME + " " + MSYS2_VERSION + "\n"
FILE_LIST_OUTPUT = (
    MSYS2_NAME + " /clang64/bin/libLLVM-23.dll\n"
    + MSYS2_NAME + " /clang64/share/licenses/\n"
    + MSYS2_NAME + " /clang64/share/licenses/llvm-libs/\n"
    + MSYS2_NAME + " /clang64/share/licenses/llvm-libs/LICENSE\n"
)
FILE_LIST_WITHOUT_LICENCE = (
    MSYS2_NAME + " /clang64/bin/libLLVM-23.dll\n"
    + MSYS2_NAME + " /clang64/share/licenses/\n"
)

MANIFEST = (
    "commit|" + COMMIT + "\n"
    + "package|" + PACKAGE_NAME + "|" + PACKAGE_VERSION + "|" + PACKAGE_URL + "\n"
)


class LddParserTest(unittest.TestCase):

    def test_keeps_only_clang64_bin_entries(self):
        self.assertEqual(
            package.parse_ldd(LDD_OUTPUT),
            ["/clang64/bin/libLLVM-23.dll", "/clang64/bin/libc++.dll"],
        )

    def test_not_found_is_an_error(self):
        with self.assertRaises(package.PackagingError) as caught:
            package.parse_ldd(LDD_NOT_FOUND)
        self.assertIn("libmissing.dll", str(caught.exception))

    def test_the_documented_seven_dlls_are_kept(self):
        expected = ["/clang64/bin/" + name for name in DOCUMENTED_DLLS]
        self.assertEqual(package.parse_ldd(LDD_DOCUMENTED_OUTPUT), expected)


class PacmanParserTest(unittest.TestCase):

    def test_owner_is_the_package_name(self):
        self.assertEqual(package.parse_pacman_owner(OWNER_OUTPUT, DLL), MSYS2_NAME)

    def test_owner_line_without_owner_is_an_error(self):
        with self.assertRaises(package.PackagingError) as caught:
            package.parse_pacman_owner("error: no owner\n", DLL)
        self.assertIn(DLL, str(caught.exception))

    def test_query_lists_name_and_version(self):
        self.assertEqual(package.parse_pacman_query(QUERY_OUTPUT), [(MSYS2_NAME, MSYS2_VERSION)])

    def test_file_list_keeps_the_paths(self):
        self.assertEqual(
            package.parse_pacman_files(FILE_LIST_OUTPUT),
            [
                "/clang64/bin/libLLVM-23.dll",
                "/clang64/share/licenses/",
                "/clang64/share/licenses/llvm-libs/",
                "/clang64/share/licenses/llvm-libs/LICENSE",
            ],
        )

    def test_licence_files_are_relative_to_share_licenses(self):
        paths = package.parse_pacman_files(FILE_LIST_OUTPUT)
        self.assertEqual(package.licence_relative_paths(paths, MSYS2_NAME, DLL), ["llvm-libs/LICENSE"])

    def test_package_without_licence_file_is_an_error(self):
        paths = package.parse_pacman_files(FILE_LIST_WITHOUT_LICENCE)
        with self.assertRaises(package.PackagingError) as caught:
            package.licence_relative_paths(paths, MSYS2_NAME, DLL)
        self.assertIn(DLL, str(caught.exception))
        self.assertIn(MSYS2_NAME, str(caught.exception))


class Msys2LicenceTest(unittest.TestCase):

    def test_empty_package_list_writes_the_build_packages_file(self):
        with tempfile.TemporaryDirectory() as stage:
            def shell(command):
                raise AssertionError("unexpected command: " + command)
            self.assertEqual(package.copy_msys2_licences(stage, [], {}, "C:/msys64", shell), [])
            path = os.path.join(stage, package.MSYS2_LICENCE_DIR, package.BUILD_PACKAGES_NAME)
            self.assertEqual(package.read_text(path), "")


class ManifestTest(unittest.TestCase):

    def test_reads_commit_and_packages(self):
        commit, packages = package.parse_manifest(MANIFEST)
        self.assertEqual(commit, COMMIT)
        self.assertEqual(packages, [(PACKAGE_NAME, PACKAGE_VERSION, PACKAGE_URL)])

    def test_package_without_version_is_an_error(self):
        text = "commit|" + COMMIT + "\npackage|" + PACKAGE_NAME + "||" + PACKAGE_URL + "\n"
        with self.assertRaises(package.PackagingError) as caught:
            package.parse_manifest(text)
        self.assertIn(PACKAGE_NAME, str(caught.exception))

    def test_package_without_url_is_an_error(self):
        text = "commit|" + COMMIT + "\npackage|" + PACKAGE_NAME + "|" + PACKAGE_VERSION + "|\n"
        with self.assertRaises(package.PackagingError) as caught:
            package.parse_manifest(text)
        self.assertIn(PACKAGE_NAME, str(caught.exception))

    def test_error_lines_give_one_error_with_each_package_name(self):
        text = (
            "commit|" + COMMIT + "\n"
            + "error|" + PACKAGE_NAME + "|no source URL\n"
            + "error|glslang-tools|no version\n"
        )
        with self.assertRaises(package.PackagingError) as caught:
            package.parse_manifest(text)
        message = str(caught.exception)
        self.assertIn(PACKAGE_NAME, message)
        self.assertIn("glslang-tools", message)
        self.assertIn("no source URL", message)
        self.assertIn("no version", message)


class SourcesMarkdownTest(unittest.TestCase):

    def test_text_has_the_commit_packages_licences_and_patch(self):
        text = package.build_sources_markdown(
            COMMIT,
            [(PACKAGE_NAME, PACKAGE_VERSION, PACKAGE_URL)],
            [(MSYS2_NAME, MSYS2_VERSION)],
        )
        self.assertIn("https://github.com/nxaevora/NXAevora/tree/" + COMMIT, text)
        self.assertIn(PACKAGE_NAME + " " + PACKAGE_VERSION + ": " + PACKAGE_URL, text)
        self.assertIn(MSYS2_NAME + " " + MSYS2_VERSION, text)
        self.assertIn("https://github.com/msys2/MINGW-packages", text)
        self.assertIn("share/licenses/scarletnx/FFmpeg/ffmpeg-vp9-nvdec.patch", text)

    def test_package_without_version_is_an_error(self):
        with self.assertRaises(package.PackagingError) as caught:
            package.build_sources_markdown(COMMIT, [(PACKAGE_NAME, "", PACKAGE_URL)], [])
        self.assertIn(PACKAGE_NAME, str(caught.exception))

    def test_package_without_url_is_an_error(self):
        with self.assertRaises(package.PackagingError) as caught:
            package.build_sources_markdown(COMMIT, [(PACKAGE_NAME, PACKAGE_VERSION, "")], [])
        self.assertIn(PACKAGE_NAME, str(caught.exception))


class StagedCheckTest(unittest.TestCase):

    REFUSED_NAMES = (
        "snx_upscaler_dlss.dll",
        "nvngx_dlss.dll",
        "amd_fidelityfx_loader_vk.dll",
        "amd_fidelityfx_upscaler_vk.dll",
        "libxess.dll",
    )
    REFUSED_SUFFIXES = (".log", ".ini", ".hints", ".jitcache")
    BIG_FILE_SIZE = 6 * MEGABYTE
    HEADER = b"MZ"

    def test_each_refused_name_anywhere_fails(self):
        for name in self.REFUSED_NAMES:
            with self.subTest(name=name):
                self.assertNotEqual(package.classify_staged("bin/" + name, b"", 0), [])
                self.assertNotEqual(package.classify_staged("share/" + name, b"", 0), [])

    def test_file_outside_bin_share_and_sources_fails(self):
        self.assertNotEqual(package.classify_staged("other/x.txt", b"", 0), [])

    def test_sources_md_at_the_root_passes(self):
        self.assertEqual(package.classify_staged("SOURCES.md", b"# Sources\n", 10), [])

    def test_each_refused_suffix_fails(self):
        for suffix in self.REFUSED_SUFFIXES:
            with self.subTest(suffix=suffix):
                self.assertNotEqual(package.classify_staged("share/x" + suffix, b"", 0), [])

    def test_big_dll_and_exe_in_bin_pass_the_size_rule(self):
        self.assertEqual(package.classify_staged("bin/big.dll", self.HEADER, self.BIG_FILE_SIZE), [])
        self.assertEqual(package.classify_staged("bin/big.exe", self.HEADER, self.BIG_FILE_SIZE), [])

    def test_big_data_file_in_bin_fails_the_size_rule(self):
        self.assertNotEqual(package.classify_staged("bin/big.dat", self.HEADER, self.BIG_FILE_SIZE), [])

    def test_key_line_in_a_bin_file_still_fails(self):
        data = b"header_key = " + b"0" * 32
        self.assertNotEqual(package.classify_staged("bin/keys.dll", data, len(data)), [])

    def test_game_magic_in_a_bin_file_still_fails(self):
        data = b"PFS0" + b"\0" * 0x100
        self.assertNotEqual(package.classify_staged("bin/data.dll", data, self.BIG_FILE_SIZE), [])


if __name__ == "__main__":
    unittest.main()
