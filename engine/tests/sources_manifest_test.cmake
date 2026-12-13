# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the ScarletNX contributors
#
#   cmake -DSRC=<source dir> -DWORK=<scratch dir> -P tests/sources_manifest_test.cmake
#
# The sources manifest (cmake/sources_manifest.cmake): the URL of the FetchContent details, the URL a package records
# for the top-level scope, the call-site fallback of a cache, a NAME with ${var} parts, an empty URL variable and a
# call that does not match.
foreach(var SRC WORK)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "sources_manifest_test.cmake needs -D${var}=...")
    endif()
endforeach()
set(manifest "${SRC}/cmake/sources_manifest.cmake")
set(fixture "${WORK}/fixture")
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${fixture}/cmake")
file(WRITE "${fixture}/CMakeLists.txt" "# fixture source\n")
file(WRITE "${fixture}/cmake/calls.cmake" [=[
CPMAddPackage(NAME NotoSans${script}Subset VERSION 2.0 URL https://example.com/${script}/font.ttf)
CPMAddPackage(NAME emptyvarpkg VERSION 3.0 URL https://example.com/${missing_var}/file.tar.gz)
CPMAddPackage(NAME otherpkg VERSION 4.0 URL https://example.com/otherpkg-4.0.tar.gz)
]=])

function(fail what)
    message(FATAL_ERROR "sources_manifest: ${what}")
endfunction()

function(expect_line text want what)
    string(FIND "${text}" "${want}" found)
    if(found EQUAL -1)
        fail("${what}: missing '${want}' in:\n${text}")
    endif()
endfunction()

function(manifest_text out package version)
    set(binary "${WORK}/out-${package}")
    file(MAKE_DIRECTORY "${binary}")
    set(PROJECT_SOURCE_DIR "${fixture}")
    set(PROJECT_BINARY_DIR "${binary}")
    set(CPM_PACKAGES "${package}")
    set(CPM_PACKAGE_${package}_VERSION "${version}")
    include("${manifest}")
    file(READ "${binary}/sources-manifest.txt" text)
    set(${out} "${text}" PARENT_SCOPE)
endfunction()

# the URL CPM saved in the FetchContent details
set_property(GLOBAL PROPERTY "_FetchContent_savedpkg_savedDetails" "URL;https://example.com/savedpkg-1.0.tar.gz")
manifest_text(text savedpkg 1.0)
expect_line("${text}" "package|savedpkg|1.0|https://example.com/savedpkg-1.0.tar.gz" "FetchContent URL")

# the URL a package records for the top-level scope, when the cache declared only SOURCE_DIR
set_property(GLOBAL PROPERTY "_FetchContent_glslangpkg_savedDetails" "SOURCE_DIR;/cache/glslangpkg")
set_property(GLOBAL PROPERTY "snx_manifest_url_glslangpkg" "https://example.com/glslangpkg-16.6.0.zip")
manifest_text(text glslangpkg 16.6.0)
expect_line("${text}" "package|glslangpkg|16.6.0|https://example.com/glslangpkg-16.6.0.zip" "recorded URL")

# the call-site fallback of a cache, with a NAME that has ${var} parts
set_property(GLOBAL PROPERTY "_FetchContent_notosansjpsubset_savedDetails" "SOURCE_DIR;/cache/noto-jp")
manifest_text(text NotoSansJPSubset 2.0)
expect_line("${text}" "package|NotoSansJPSubset|2.0|https://example.com/JP/font.ttf" "call-site URL")

# an empty variable in a call-site URL is an error line
set_property(GLOBAL PROPERTY "_FetchContent_emptyvarpkg_savedDetails" "SOURCE_DIR;/cache/empty")
manifest_text(text emptyvarpkg 3.0)
expect_line("${text}" "error|emptyvarpkg|URL variable missing_var is empty" "empty URL variable")

# a call that does not match is an error line
set_property(GLOBAL PROPERTY "_FetchContent_missingpkg_savedDetails" "SOURCE_DIR;/cache/missing")
manifest_text(text missingpkg 4.0)
expect_line("${text}" "error|missingpkg|no source URL" "no matching call")

message(STATUS "sources_manifest: FetchContent URL, recorded URL, call-site fallback, empty variable and no match pass")
