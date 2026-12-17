// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The About page of the engine menu (engine_menu_about.h). The clipboard text, the log folder's URI and the
// third-party notices' table have no ImGui, so the pure test links this file with ENGINE_MENU_PURE_TEST. The page is a
// list of rows with a supporting pane: its rows, pane and actions follow the Game page.

#include "nx/gpu/vk/engine_menu_about.h"

#include <cstdio>
#include <cstring>

namespace {

const char* const kUnknown = "Unknown";

// The third-party notices, made from docs/CREDITS.md at the worktree and engine/docs/CREDITS.md: the component's name
// and its license only.
struct Notice {
    const char* name;
    const char* license;
};

constexpr Notice kNotices[] = {
    {"ScarletNX", "GPL-3.0-or-later"},
    {"Dear ImGui", "MIT"},
    {"Roboto", "SIL OFL 1.1"},
    {"Noto Sans JP", "SIL OFL 1.1"},
    {"SMAA", "MIT"},
    {"Ryujinx", "MIT"},
    {"FidelityFX SDK API headers", "MIT"},
    {"XeSS SDK headers", "MIT"},
    {"XeGTAO", "MIT"},
    {"material-color-utilities", "Apache 2.0"},
    {"Material Symbols", "Apache 2.0"},
    {"FFmpeg", "LGPL-2.1-or-later"},
    {"libvpx's VP9 test vectors", "BSD-3-Clause"},
    {"cJSON", "MIT"},
    {"OpenSSL", "Apache 2.0"},
    {"yuzu's controller button glyphs", "GPL-2.0-or-later"},
    {"LZ4", "BSD-2-Clause"},
    {"xxHash 0.8.3", "BSD-2-Clause"},
    {"Vulkan-Headers", "Apache 2.0"},
    {"volk / Vulkan Memory Allocator", "MIT"},
    {"SDL3", "zlib"},
    {"The AppImage's runtime and launcher", "MIT"},
    {"Tracy", "BSD-3-Clause"},
    {"ENet / zstd", "MIT / BSD-3-Clause"},
    {"miniz 3.1.2", "MIT"},
    {"lunasvg / plutovg", "MIT / MIT"},
};

constexpr int kNoticeCount = static_cast<int>(sizeof kNotices / sizeof kNotices[0]);

const char* TextOrUnknown(const char* text) { return text != nullptr && text[0] != '\0' ? text : kUnknown; }

// 1 for the bytes that a file URI keeps as they are, as fatal_log_url does (fatal_screen.c).
int UriBytePlain(unsigned char c, int drive, size_t index) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return 1;
    if (std::strchr("-._~/", c) != nullptr) return 1;
    return drive && index == 1 && c == ':';
}

} // namespace

size_t EngineMenuAboutBuildInfo(const char* build, const char* title, const char* version, const char* title_id,
                                char* out, size_t size) {
    int written;
    if (out == nullptr || size == 0) return 0;
    out[0] = '\0';
    written = std::snprintf(out, size, "%s\nTitle: %s\nVersion: %s\nTitle ID: %s", TextOrUnknown(build),
                            TextOrUnknown(title), TextOrUnknown(version), TextOrUnknown(title_id));
    if (written < 0) {
        out[0] = '\0';
        return 0;
    }
    return static_cast<size_t>(written) < size ? static_cast<size_t>(written) : size - 1;
}

int EngineMenuAboutLogFolderUri(const char* log_path, char* out, size_t size) {
    static const char hex[] = "0123456789ABCDEF";
    const char* prefix;
    size_t n, i, cut;
    int drive, unc;
    if (out == nullptr || size == 0) return 0;
    out[0] = '\0';
    if (log_path == nullptr || log_path[0] == '\0') return 0;
    drive = ((log_path[0] >= 'A' && log_path[0] <= 'Z') || (log_path[0] >= 'a' && log_path[0] <= 'z')) &&
            log_path[1] == ':' && (log_path[2] == '/' || log_path[2] == '\\');
    unc = log_path[0] == '\\' && log_path[1] == '\\';
    if (!drive && !unc && log_path[0] != '/') return 0;
    cut = 0;
    for (i = 0; log_path[i] != '\0'; ++i)
        if (log_path[i] == '/' || log_path[i] == '\\') cut = i + 1;
    if (cut == 0) return 0;
    prefix = drive ? "file:///" : unc ? "file:" : "file://";
    n = std::strlen(prefix);
    if (n >= size) return 0;
    std::memcpy(out, prefix, n);
    for (i = 0; i < cut; ++i) {
        unsigned char c = static_cast<unsigned char>(log_path[i]);
        int plain;
        if ((drive || unc) && c == '\\') c = '/';
        plain = UriBytePlain(c, drive, i);
        if (size - n <= (plain ? 1u : 3u)) {
            out[0] = '\0';
            return 0;
        }
        if (plain) {
            out[n++] = static_cast<char>(c);
        } else {
            out[n++] = '%';
            out[n++] = hex[c >> 4];
            out[n++] = hex[c & 15];
        }
    }
    out[n] = '\0';
    return 1;
}

int EngineMenuAboutNoticeCount(void) { return kNoticeCount; }

int EngineMenuAboutNotice(int row, const char** name, const char** license) {
    if (row < 0 || row >= kNoticeCount) return 0;
    if (name != nullptr) *name = kNotices[row].name;
    if (license != nullptr) *license = kNotices[row].license;
    return 1;
}

#ifndef ENGINE_MENU_PURE_TEST

#include "common/utilities/common.h"
#include "imgui.h"
#include "nx/gpu/vk/engine_menu_game.h"
#include "nx/gpu/vk/md3/md3_widgets.h"
// build_info.h, log.h and overlay.h hold C functions and have no extern "C" guard: a C++ unit needs the block.
extern "C" {
#include "common/utilities/build_info.h"
#include "nx/runtime/platform/log.h"
#include "nx/runtime/platform/overlay.h"
}

namespace {

constexpr int kBuildPartMax = 96;
constexpr int kVersionMax = 64;
constexpr int kCopyMax = 1024;
// 16 hex digits and the 0 after them.
constexpr int kTitleIdMax = 17;
constexpr int kNoticeKeyMax = 24;
constexpr int kNoticeMax = 64;
constexpr size_t kLogPathMax = 1400;
constexpr size_t kLogUriMax = 3608;

constexpr const char* kEngineGroup = "NXAevora Engine";
constexpr const char* kBuildKey = "about-build";
constexpr const char* kBuildLabel = "Build";
constexpr const char* kGameKey = "about-game";
constexpr const char* kGameLabel = "Game";
constexpr const char* kLicenseKey = "about-license";
constexpr const char* kLicenseLabel = "License";
constexpr const char* kLicenseValue = "GPL-3.0-or-later";
constexpr const char* kLicenseText =
    "GPL-3.0-or-later. Unofficial project, not affiliated with the makers of the game. You need your own copy of the "
    "game.";
constexpr const char* kNoticesKey = "about-notices";
constexpr const char* kNoticesTitle = "Third-party notices";
constexpr const char* kNoticesHelp = "The libraries and fonts that the engine uses, with their licenses.";
constexpr const char* kToolsGroup = "Tools";
constexpr const char* kCopyKey = "about-copy-build-info";
constexpr const char* kCopyLabel = "Copy build info";
constexpr const char* kCopyHelp = "Copies the build and the game version, for a bug report.";
constexpr const char* kOpenLogKey = "about-open-log-folder";
constexpr const char* kOpenLogLabel = "Open log folder";
constexpr const char* kOpenLogHelp = "Opens the folder of the program's log file.";

// The notices' fold is closed at the start, and after the engine menu's context is made again.
bool g_notices_open;
char g_branch_commit[kBuildPartMax];
char g_compiler[kBuildPartMax];
char g_os_arch[kBuildPartMax];
char g_game_version[kVersionMax];
char g_log_uri[kLogUriMax];
char g_notice_keys[kNoticeMax][kNoticeKeyMax];
menu::MenuPaneFact g_build_facts[3];

void CopyTrimmed(const char* begin, const char* end, char* out, size_t size) {
    size_t len;
    if (out == nullptr || size == 0) return;
    while (begin < end && (*begin == ' ' || *begin == '\t')) ++begin;
    while (end > begin && (end[-1] == ' ' || end[-1] == '\t')) --end;
    len = static_cast<size_t>(end - begin);
    if (len >= size) len = size - 1;
    if (len != 0) std::memcpy(out, begin, len);
    out[len] = '\0';
}

// The build line "<program> <branch> <commit> (<compiler>, <OS> <arch>)": the last two words before the parenthesis,
// the compiler, and the OS with the architecture. A missing part is "".
void SplitBuildLine(const char* line, char* branch_commit, size_t branch_size, char* compiler, size_t compiler_size,
                    char* os_arch, size_t os_size) {
    const char* open;
    const char* close;
    const char* end;
    const char* comma;
    if (branch_commit != nullptr && branch_size != 0) branch_commit[0] = '\0';
    if (compiler != nullptr && compiler_size != 0) compiler[0] = '\0';
    if (os_arch != nullptr && os_size != 0) os_arch[0] = '\0';
    if (line == nullptr) return;
    open = std::strchr(line, '(');
    if (open == nullptr) {
        CopyTrimmed(line, line + std::strlen(line), branch_commit, branch_size);
        return;
    }
    end = open;
    while (end > line && end[-1] == ' ') --end;
    {
        const char* commit_start = end;
        const char* branch_start;
        while (commit_start > line && commit_start[-1] != ' ') --commit_start;
        branch_start = commit_start;
        while (branch_start > line && branch_start[-1] == ' ') --branch_start;
        while (branch_start > line && branch_start[-1] != ' ') --branch_start;
        CopyTrimmed(branch_start, end, branch_commit, branch_size);
    }
    close = std::strchr(open, ')');
    if (close == nullptr) close = line + std::strlen(line);
    comma = std::strstr(open + 1, ", ");
    if (comma != nullptr && comma < close) {
        CopyTrimmed(open + 1, comma, compiler, compiler_size);
        CopyTrimmed(comma + 2, close, os_arch, os_size);
    } else {
        CopyTrimmed(open + 1, close, compiler, compiler_size);
    }
}

void CopyTitleId(unsigned long long id, char* out, size_t size) {
    if (id != 0)
        EngineMenuGameTitleId(id, out, size);
    else
        std::snprintf(out, size, "%s", kUnknown);
}

void CopyBuildInfo() {
    EngineMenuGameCard game{};
    char title_id[kTitleIdMax];
    char text[kCopyMax];
    EngineMenuGameCardLoad(&game);
    CopyTitleId(game.title_id, title_id, sizeof title_id);
    EngineMenuAboutBuildInfo(snx_build_info(), game.title, game.version, title_id, text, sizeof text);
    overlay_about_request(OVERLAY_ABOUT_COPY, text);
}

void OpenLogFolder(const char* uri) {
    if (uri == nullptr || uri[0] == '\0') return;
    overlay_about_request(OVERLAY_ABOUT_OPEN, uri);
}

} // namespace

void EngineMenuAboutReset(void) { g_notices_open = false; }

void EngineMenuAboutBuildRows(void) {
    SplitBuildLine(snx_build_info(), g_branch_commit, sizeof g_branch_commit, g_compiler, sizeof g_compiler,
                   g_os_arch, sizeof g_os_arch);
    g_build_facts[0].name = "Branch and commit";
    g_build_facts[0].value = TextOrUnknown(g_branch_commit);
    g_build_facts[1].name = "Compiler";
    g_build_facts[1].value = TextOrUnknown(g_compiler);
    g_build_facts[2].name = "System";
    g_build_facts[2].value = TextOrUnknown(g_os_arch);

    EngineMenuGameCard game{};
    EngineMenuGameCardLoad(&game);
    std::snprintf(g_game_version, sizeof g_game_version, "%s", TextOrUnknown(game.version));

    {
        menu::MenuRow row{};
        row.key = kBuildKey;
        row.label = kBuildLabel;
        row.kind = menu::MenuRowKind::kValue;
        row.value = TextOrUnknown(g_branch_commit);
        row.group = kEngineGroup;
        EngineMenuAddRow(row, menu::MenuControl{});
    }
    {
        menu::MenuRow row{};
        row.key = kGameKey;
        row.label = kGameLabel;
        row.kind = menu::MenuRowKind::kValue;
        row.value = g_game_version;
        EngineMenuAddRow(row, menu::MenuControl{});
    }
    {
        menu::MenuRow row{};
        row.key = kLicenseKey;
        row.label = kLicenseLabel;
        row.kind = menu::MenuRowKind::kValue;
        row.value = kLicenseValue;
        EngineMenuAddRow(row, menu::MenuControl{});
    }
    {
        menu::MenuRow row{};
        row.key = kNoticesKey;
        row.label = kNoticesTitle;
        row.kind = menu::MenuRowKind::kAction;
        row.icon = g_notices_open ? md3::icon::kExpandLess : md3::icon::kExpandMore;
        EngineMenuAddRow(row, menu::MenuControl{});
    }
    if (g_notices_open) {
        int count = EngineMenuAboutNoticeCount();
        if (count > kNoticeMax) count = kNoticeMax;
        for (int i = 0; i < count; ++i) {
            const char* name = nullptr;
            const char* license = nullptr;
            if (!EngineMenuAboutNotice(i, &name, &license)) continue;
            std::snprintf(g_notice_keys[i], sizeof g_notice_keys[i], "about-notice-%d", i);
            menu::MenuRow row{};
            row.key = g_notice_keys[i];
            row.label = name;
            row.kind = menu::MenuRowKind::kValue;
            row.value = license;
            EngineMenuAddRow(row, menu::MenuControl{});
        }
    }
    {
        menu::MenuRow row{};
        row.key = kCopyKey;
        row.label = kCopyLabel;
        row.kind = menu::MenuRowKind::kAction;
        row.icon = md3::icon::kContentCopy;
        row.group = kToolsGroup;
        EngineMenuAddRow(row, menu::MenuControl{});
    }
    {
        char path[kLogPathMax];
        char uri[kLogUriMax] = {};
        const bool log_ready = imgui_about_log_path(path, sizeof path) != 0 &&
                               EngineMenuAboutLogFolderUri(path, uri, sizeof uri) != 0;
        std::snprintf(g_log_uri, sizeof g_log_uri, "%s", log_ready ? uri : "");
        menu::MenuRow row{};
        row.key = kOpenLogKey;
        row.label = kOpenLogLabel;
        row.kind = menu::MenuRowKind::kAction;
        row.icon = md3::icon::kFolderOpen;
        row.enabled = log_ready;
        EngineMenuAddRow(row, menu::MenuControl{});
    }
}

void EngineMenuAboutRunAction(const menu::MenuRow& row, menu::MenuAction action) {
    if (row.key == nullptr || action != menu::MenuAction::kRun) return;
    if (std::strcmp(row.key, kNoticesKey) == 0) {
        g_notices_open = !g_notices_open;
    } else if (std::strcmp(row.key, kCopyKey) == 0) {
        CopyBuildInfo();
    } else if (std::strcmp(row.key, kOpenLogKey) == 0) {
        OpenLogFolder(g_log_uri);
    }
}

void EngineMenuAboutPane(const menu::MenuRow& row, menu::MenuPaneContent& content) {
    content.note = nullptr;
    if (row.key == nullptr) return;
    if (std::strcmp(row.key, kBuildKey) == 0) {
        content.title = SNX_PROGRAM_NAME;
        const unsigned long long texture = imgui_about_logo_texture();
        if (texture != 0) content.logo = ImTextureRef(static_cast<ImTextureID>(texture));
        content.facts = g_build_facts;
        content.fact_count = 3;
    } else if (std::strcmp(row.key, kGameKey) == 0) {
        int count = 0;
        content.facts = EngineMenuGameDetailsFacts(&count);
        content.fact_count = count;
    } else if (std::strcmp(row.key, kLicenseKey) == 0) {
        content.help = kLicenseText;
    } else if (std::strcmp(row.key, kNoticesKey) == 0) {
        content.help = kNoticesHelp;
    } else if (std::strcmp(row.key, kCopyKey) == 0) {
        content.help = kCopyHelp;
    } else if (std::strcmp(row.key, kOpenLogKey) == 0) {
        content.help = kOpenLogHelp;
    }
}

#endif // ENGINE_MENU_PURE_TEST
