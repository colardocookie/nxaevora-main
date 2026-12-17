// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 the NXAevora contributors
// The Debug page of the engine menu (engine_menu_debug.h). The pure table of its
// settings rows and the value text formats are tested without ImGui; the page
// builds its list rows, pane and fold actions from that table and the frame's
// debug stats.

#include "nx/gpu/vk/engine_menu_debug.h"

#include <cstdio>
#include <cstring>

namespace {

const char* const kUnknownValue = "\xE2\x80\x94"; // em dash

const char* const kCardNames[ENGINE_MENU_DEBUG_CARD_COUNT] = {
    "Overlays",
    "Hardware",
    "Frame",
    "Display",
    "Logs and IPC",
    "Textures",
    "Recompiler and memory",
    "Vulkan",
    "NVN diagnostics",
    "Macros",
    "Profilers and captures",
};

// The settings rows of the page in page order. The Overlays keys live in the
// Display section of settings.txt, so the page reads them by key.
const EngineMenuDebugEntry kEntries[] = {
    {"stats", ENGINE_MENU_DEBUG_OVERLAYS, "Performance overlay"},
    {"stats_corner", ENGINE_MENU_DEBUG_OVERLAYS, "Performance overlay corner"},
    {"showcase", ENGINE_MENU_DEBUG_OVERLAYS, "Input display"},
    {"showcase_corner", ENGINE_MENU_DEBUG_OVERLAYS, "Input display corner"},

    {"log", ENGINE_MENU_DEBUG_LOGS, "Log level"},
    {"log_max", ENGINE_MENU_DEBUG_LOGS, "Log size limit"},
    {"auto_stub_ipc", ENGINE_MENU_DEBUG_LOGS, "Answer unknown commands"},

    {"native_astc", ENGINE_MENU_DEBUG_TEXTURES, "Native ASTC"},
    {"native_bc", ENGINE_MENU_DEBUG_TEXTURES, "Native BCn"},
    {"native_etc2", ENGINE_MENU_DEBUG_TEXTURES, "Native ETC2"},

    {"slp_vectorizer", ENGINE_MENU_DEBUG_RECOMPILER, "SLP vectorizer"},
    {"fpsr_flags", ENGINE_MENU_DEBUG_RECOMPILER, "FPSR flags"},
    {"volatile_memory", ENGINE_MENU_DEBUG_RECOMPILER, "Volatile load/stores"},
    {"gdb_jit", ENGINE_MENU_DEBUG_RECOMPILER, "GDB JIT symbols"},
    {"alias_pool", ENGINE_MENU_DEBUG_RECOMPILER, "Alias pool"},

    {"diag", ENGINE_MENU_DEBUG_VULKAN, "Shader captures"},
    {"vk_validation", ENGINE_MENU_DEBUG_VULKAN, "Vulkan validation"},
    {"vk_gpu_profile", ENGINE_MENU_DEBUG_VULKAN, "GPU profile"},
    {"vk_buffer_stats", ENGINE_MENU_DEBUG_VULKAN, "Buffer copy stats"},
    {"vk_record", ENGINE_MENU_DEBUG_VULKAN, "Vulkan recording thread"},
    {"compute", ENGINE_MENU_DEBUG_VULKAN, "Compute dispatches"},
    {"vk_max_allocation_mb", ENGINE_MENU_DEBUG_VULKAN, "Vulkan allocation cap"},
    {"vk_budget_mb", ENGINE_MENU_DEBUG_VULKAN, "Vulkan memory budget"},

    {"nvn_trace", ENGINE_MENU_DEBUG_NVN, "NVN trace"},
    {"nvn_legacy", ENGINE_MENU_DEBUG_NVN, "NVN legacy"},
    {"nvn_drawrec", ENGINE_MENU_DEBUG_NVN, "NVN draw record"},
    {"nvn_measure", ENGINE_MENU_DEBUG_NVN, "NVN measure"},
    {"nvn_native_missing", ENGINE_MENU_DEBUG_NVN, "NVN native missing"},
    {"nvn_selftest", ENGINE_MENU_DEBUG_NVN, "NVN selftest"},
    {"nvn_selftest_mutate", ENGINE_MENU_DEBUG_NVN, "NVN selftest mutation"},
    {"nvn_exectest", ENGINE_MENU_DEBUG_NVN, "NVN exectest"},
    {"shader_corpus", ENGINE_MENU_DEBUG_NVN, "Shader corpus"},
    {"gpu_trace_target", ENGINE_MENU_DEBUG_NVN, "GPU trace target"},

    {"mme_hle", ENGINE_MENU_DEBUG_MACROS, "Native macros"},
    {"mme_jit", ENGINE_MENU_DEBUG_MACROS, "Compiled macros"},
    {"mme_verify", ENGINE_MENU_DEBUG_MACROS, "Verify macros"},

    {"profile", ENGINE_MENU_DEBUG_PROFILERS, "Profiler"},
    {"renderdoc", ENGINE_MENU_DEBUG_PROFILERS, "RenderDoc captures"},
    {"renderdoc_frames", ENGINE_MENU_DEBUG_PROFILERS, "RenderDoc frames"},
    {"tracy_profiler", ENGINE_MENU_DEBUG_PROFILERS, "Tracy profiler", true},
    {"tracy_sampling", ENGINE_MENU_DEBUG_PROFILERS, "Tracy sampling", true},
    {"tracy_port", ENGINE_MENU_DEBUG_PROFILERS, "Tracy port", true},
    {"tracy_capture_tool", ENGINE_MENU_DEBUG_PROFILERS, "Tracy capture tool", true},
    {"tracy_open_trace", ENGINE_MENU_DEBUG_PROFILERS, "Tracy open trace", true},
};

constexpr int kEntryCount = static_cast<int>(sizeof kEntries / sizeof kEntries[0]);

} // namespace

const EngineMenuDebugEntry* EngineMenuDebugEntries(int* count) {
    if (count != nullptr) *count = kEntryCount;
    return kEntries;
}

const EngineMenuDebugEntry* EngineMenuDebugEntryOfKey(const char* key) {
    if (key == nullptr) return nullptr;
    for (int i = 0; i < kEntryCount; ++i)
        if (strcmp(kEntries[i].key, key) == 0) return &kEntries[i];
    return nullptr;
}

const EngineMenuDebugEntry* EngineMenuDebugCardEntries(int card, int* count) {
    if (count != nullptr) *count = 0;
    if (card < 0 || card >= ENGINE_MENU_DEBUG_CARD_COUNT) return nullptr;
    int first = -1;
    for (int i = 0; i < kEntryCount; ++i) {
        if (kEntries[i].card != card) continue;
        if (first < 0) first = i;
        if (count != nullptr) *count += 1;
    }
    return first < 0 ? nullptr : &kEntries[first];
}

const char* EngineMenuDebugCardName(int card) {
    if (card < 0 || card >= ENGINE_MENU_DEBUG_CARD_COUNT) return "";
    return kCardNames[card];
}

void EngineMenuDebugFrameValue(float fps, char* out, size_t size) {
    if (out == nullptr || size == 0) return;
    if (fps < 0.0f)
        std::snprintf(out, size, "%s", kUnknownValue);
    else
        std::snprintf(out, size, "%.1f FPS", static_cast<double>(fps));
}

void EngineMenuDebugHardwareValue(int gpu_load, char* out, size_t size) {
    if (out == nullptr || size == 0) return;
    if (gpu_load < 0)
        std::snprintf(out, size, "GPU %s", kUnknownValue);
    else
        std::snprintf(out, size, "GPU %d%%", gpu_load);
}

void EngineMenuDebugSizeValue(int w, int h, char* out, size_t size) {
    if (out == nullptr || size == 0) return;
    if (w < 1 || h < 1)
        std::snprintf(out, size, "%s", kUnknownValue);
    else
        std::snprintf(out, size, "%d x %d", w, h);
}

#ifndef ENGINE_MENU_PURE_TEST

#include "nx/gpu/vk/aa_label.h"
#include "nx/gpu/vk/debug_overlays.h"
#include "nx/gpu/vk/debug_stats.h"
#include "nx/gpu/vk/engine_menu_game.h"
#include "nx/gpu/vk/md3/md3_theme.h"
// log.h holds C functions and has no extern "C" guard: a C++ unit needs the block.
extern "C" {
#include "nx/runtime/platform/log.h"
}

namespace {

// The sizes and texts of the Debug page's rows, pane facts and graph.
constexpr int kValueTextMax = 32;
constexpr int kDisplayTextMax = 96;
constexpr int kMissingRowLogMax = 1;
constexpr int kFrameFactCount = 6;
constexpr int kHardwareFactCount = 10;
constexpr int kDisplayFactCount = 6;
constexpr float kMiBPerGiB = 1024.0f;

constexpr const char* kLiveGroup = "Live values";
constexpr const char* kDeveloperGroup = "Developer";
constexpr const char* kDeveloperKey = "debug-developer";
constexpr const char* kDeveloperLabel = "Developer settings";
constexpr const char* kDeveloperHelp =
    "Recompiler and memory, Vulkan, NVN diagnostics, macros, and profilers. These can slow or stop the game.";
constexpr const char* kFrameKey = "debug-frame";
constexpr const char* kFrameLabel = "Frame";
constexpr const char* kHardwareKey = "debug-hardware";
constexpr const char* kHardwareLabel = "Hardware";
constexpr const char* kDisplayKey = "debug-display";
constexpr const char* kDisplayLabel = "Display";

DebugStats g_stats{};
float g_frame_target_ms = 0.0f;
bool g_developer_open = false;
char g_frame_value[kValueTextMax];
char g_hardware_value[kValueTextMax];
char g_display_value[kValueTextMax];
char g_frame_texts[kFrameFactCount][kValueTextMax];
char g_hardware_texts[kHardwareFactCount][kValueTextMax];
char g_display_texts[kDisplayFactCount][kDisplayTextMax];
menu::MenuPaneFact g_frame_facts[kFrameFactCount];
menu::MenuPaneFact g_hardware_facts[kHardwareFactCount];
menu::MenuPaneFact g_display_facts[kDisplayFactCount];

void MissingRow(const char* key) {
    LOG_LIMIT(kMissingRowLogMax, "engine menu: the Debug page has no row for %s\n", key);
}

bool ReadDebugRow(const EngineMenuDebugEntry& entry, ImguiSettingRow* row) {
    if (!imgui_settings_row_key(entry.key, row)) {
        if (!entry.build_optional) MissingRow(entry.key);
        return false;
    }
    row->name = entry.label;
    return true;
}

void AddCardRows(int card, const char* group) {
    int count = 0;
    const EngineMenuDebugEntry* entries = EngineMenuDebugCardEntries(card, &count);
    if (entries == nullptr) return;
    bool first = true;
    for (int i = 0; i < count; ++i) {
        ImguiSettingRow row{};
        if (!ReadDebugRow(entries[i], &row)) continue;
        EngineMenuAddSettingRow(row, first ? group : nullptr);
        first = false;
    }
}

void DashedTenths(char* out, size_t size, float value, const char* unit) {
    if (value < 0.0f) {
        std::snprintf(out, size, "%s", kUnknownValue);
        return;
    }
    if (unit != nullptr && unit[0] != '\0')
        std::snprintf(out, size, "%.1f %s", static_cast<double>(value), unit);
    else
        std::snprintf(out, size, "%.1f", static_cast<double>(value));
}

void FormattedGbPair(char* out, size_t size, int used_mb, int total_mb) {
    if (used_mb < 0 || total_mb < 0) {
        std::snprintf(out, size, "%s", kUnknownValue);
        return;
    }
    std::snprintf(out, size, "%.1f / %.1f GB", static_cast<double>(used_mb) / kMiBPerGiB,
                  static_cast<double>(total_mb) / kMiBPerGiB);
}

void FormattedGb(char* out, size_t size, int megabytes) {
    if (megabytes < 0)
        std::snprintf(out, size, "%s", kUnknownValue);
    else
        std::snprintf(out, size, "%.1f GB", static_cast<double>(megabytes) / kMiBPerGiB);
}

void FillFrameFacts(void) {
    static const char* const names[kFrameFactCount] = {
        "Last frame", "Longest frame", "CPU frame prep", "CPU busy", "Pipeline waits", "Texture uploads",
    };
    const float tenths[5] = {g_stats.frame_last_ms, g_stats.frame_max_ms, g_stats.prep_ms, g_stats.cpu_ms,
                             g_stats.pipeline_wait_ms};
    for (int i = 0; i < 5; ++i)
        DashedTenths(g_frame_texts[i], sizeof g_frame_texts[i], tenths[i], "ms");
    if (g_stats.texture_uploads < 0.0f)
        std::snprintf(g_frame_texts[5], sizeof g_frame_texts[5], "%s", kUnknownValue);
    else
        std::snprintf(g_frame_texts[5], sizeof g_frame_texts[5], "%d",
                      static_cast<int>(g_stats.texture_uploads + 0.5f));
    for (int i = 0; i < kFrameFactCount; ++i) {
        g_frame_facts[i].name = names[i];
        g_frame_facts[i].value = g_frame_texts[i];
    }
}

void FillHardwareFacts(void) {
    static const char* const names[kHardwareFactCount] = {
        "GPU load",       "GPU temperature",     "GPU power",   "Video memory", "Video memory clock",
        "Processor load", "Processor temperature", "Processor power", "Memory", "Game memory",
    };
    debug_overlay::DashedInt(g_hardware_texts[0], sizeof g_hardware_texts[0], g_stats.gpu_load, "%d %%");
    debug_overlay::DashedInt(g_hardware_texts[1], sizeof g_hardware_texts[1], g_stats.gpu_temp, "%d \xC2\xB0" "C");
    debug_overlay::DashedInt(g_hardware_texts[2], sizeof g_hardware_texts[2], g_stats.gpu_power, "%d W");
    FormattedGbPair(g_hardware_texts[3], sizeof g_hardware_texts[3], g_stats.vram_used_mb, g_stats.vram_total_mb);
    debug_overlay::DashedInt(g_hardware_texts[4], sizeof g_hardware_texts[4], g_stats.vram_clock_mhz, "%d MHz");
    debug_overlay::DashedInt(g_hardware_texts[5], sizeof g_hardware_texts[5], g_stats.cpu_load, "%d %%");
    debug_overlay::DashedInt(g_hardware_texts[6], sizeof g_hardware_texts[6], g_stats.cpu_temp, "%d \xC2\xB0" "C");
    debug_overlay::DashedInt(g_hardware_texts[7], sizeof g_hardware_texts[7], g_stats.cpu_power, "%d W");
    FormattedGbPair(g_hardware_texts[8], sizeof g_hardware_texts[8], g_stats.ram_used_mb, g_stats.ram_total_mb);
    FormattedGb(g_hardware_texts[9], sizeof g_hardware_texts[9], g_stats.game_ram_mb);
    for (int i = 0; i < kHardwareFactCount; ++i) {
        g_hardware_facts[i].name = names[i];
        g_hardware_facts[i].value = g_hardware_texts[i];
    }
}

void FillDisplayFacts(const ImguiFrame& frame) {
    static const char* const names[kDisplayFactCount] = {
        "Window", "Game resolution", "Scaling", "Anti-aliasing", "Frame limit", "V-sync",
    };
    EngineMenuDebugSizeValue(frame.window_w, frame.window_h, g_display_texts[0], sizeof g_display_texts[0]);
    EngineMenuDebugSizeValue(frame.game_w, frame.game_h, g_display_texts[1], sizeof g_display_texts[1]);
    std::snprintf(g_display_texts[2], sizeof g_display_texts[2], "%s",
                  frame.scaling_filter == 1 ? "Bicubic" : "Bilinear");
    const char* anti_aliasing = aa_label(frame.anti_aliasing, frame.aa_frame, frame.aa_reason);
    std::snprintf(g_display_texts[3], sizeof g_display_texts[3], "%s",
                  anti_aliasing != nullptr ? anti_aliasing : kUnknownValue);
    std::snprintf(g_display_texts[4], sizeof g_display_texts[4], "%s",
                  frame.fps_limit != nullptr ? frame.fps_limit : kUnknownValue);
    const char* vsync = frame.vsync == 2 ? "On (Mailbox)" : frame.vsync ? "On (FIFO)" : "Off";
    std::snprintf(g_display_texts[5], sizeof g_display_texts[5], "%s", vsync);
    for (int i = 0; i < kDisplayFactCount; ++i) {
        g_display_facts[i].name = names[i];
        g_display_facts[i].value = g_display_texts[i];
    }
}

void AddLiveRows(const ImguiFrame* frame) {
    EngineMenuDebugFrameValue(g_stats.fps, g_frame_value, sizeof g_frame_value);
    EngineMenuDebugHardwareValue(g_stats.gpu_load, g_hardware_value, sizeof g_hardware_value);
    {
        menu::MenuRow row{};
        row.key = kFrameKey;
        row.label = kFrameLabel;
        row.kind = menu::MenuRowKind::kValue;
        row.value = g_frame_value;
        row.group = kLiveGroup;
        EngineMenuAddRow(row, menu::MenuControl{});
    }
    {
        menu::MenuRow row{};
        row.key = kHardwareKey;
        row.label = kHardwareLabel;
        row.kind = menu::MenuRowKind::kValue;
        row.value = g_hardware_value;
        EngineMenuAddRow(row, menu::MenuControl{});
    }
    if (frame == nullptr) return;
    EngineMenuDebugSizeValue(frame->window_w, frame->window_h, g_display_value, sizeof g_display_value);
    menu::MenuRow row{};
    row.key = kDisplayKey;
    row.label = kDisplayLabel;
    row.kind = menu::MenuRowKind::kValue;
    row.value = g_display_value;
    EngineMenuAddRow(row, menu::MenuControl{});
}

void AddDeveloperRows(void) {
    menu::MenuRow row{};
    row.key = kDeveloperKey;
    row.label = kDeveloperLabel;
    row.kind = menu::MenuRowKind::kAction;
    row.group = kDeveloperGroup;
    row.icon = g_developer_open ? md3::icon::kExpandLess : md3::icon::kExpandMore;
    EngineMenuAddRow(row, menu::MenuControl{});
    if (!g_developer_open) return;
    for (int card = ENGINE_MENU_DEBUG_RECOMPILER; card <= ENGINE_MENU_DEBUG_PROFILERS; ++card)
        AddCardRows(card, EngineMenuDebugCardName(card));
}

} // namespace

void EngineMenuDebugReset(void) { g_developer_open = false; }

void EngineMenuDebugBuildRows(const ImguiFrame* frame) {
    debug_stats_get(&g_stats);
    g_frame_target_ms = debug_overlay::FrameTargetMs(frame != nullptr ? frame->fps_limit : nullptr);
    FillFrameFacts();
    FillHardwareFacts();
    if (frame != nullptr) FillDisplayFacts(*frame);
    AddLiveRows(frame);
    AddCardRows(ENGINE_MENU_DEBUG_OVERLAYS, EngineMenuDebugCardName(ENGINE_MENU_DEBUG_OVERLAYS));
    AddCardRows(ENGINE_MENU_DEBUG_LOGS, EngineMenuDebugCardName(ENGINE_MENU_DEBUG_LOGS));
    AddCardRows(ENGINE_MENU_DEBUG_TEXTURES, EngineMenuDebugCardName(ENGINE_MENU_DEBUG_TEXTURES));
    AddDeveloperRows();
}

void EngineMenuDebugRunAction(const menu::MenuRow& row, menu::MenuAction action) {
    if (row.key == nullptr || action != menu::MenuAction::kRun) return;
    if (std::strcmp(row.key, kDeveloperKey) == 0) g_developer_open = !g_developer_open;
}

void EngineMenuDebugPane(const menu::MenuRow& row, menu::MenuPaneContent& content) {
    if (row.setting != nullptr) return;
    content.note = nullptr;
    if (row.key == nullptr) return;
    if (std::strcmp(row.key, kFrameKey) == 0) {
        content.frame_ms = g_stats.frame_ms;
        content.frame_count = g_stats.frame_count;
        content.frame_target_ms = g_frame_target_ms;
        content.facts = g_frame_facts;
        content.fact_count = kFrameFactCount;
    } else if (std::strcmp(row.key, kHardwareKey) == 0) {
        content.facts = g_hardware_facts;
        content.fact_count = kHardwareFactCount;
    } else if (std::strcmp(row.key, kDisplayKey) == 0) {
        content.facts = g_display_facts;
        content.fact_count = kDisplayFactCount;
    } else if (std::strcmp(row.key, kDeveloperKey) == 0) {
        content.help = kDeveloperHelp;
    }
}

#endif // ENGINE_MENU_PURE_TEST
