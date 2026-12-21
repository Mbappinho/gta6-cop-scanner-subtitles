#pragma once

#include <Windows.h>

#include <cstdint>
#include <string_view>

namespace copsub {

struct ViceHookApi {
    using ScriptFn = void (*)();
    using UnloadFn = void (*)();

    using FnGetGameBase = uint64_t (*)();
    using FnGetGameBuildName = int (*)(char* buf, int buf_size);
    using FnPatternFind = uint64_t (*)(const char* pattern, int32_t* out_count);
    using FnHudSubtitle = uint32_t (*)(const char* text, int32_t duration_ms);
    using FnHudSubtitleClear = int (*)(uint32_t handle);
    using FnHudSubtitleCount = int (*)();
    using FnScriptRegister = void (*)(HMODULE module, ScriptFn fn);
    using FnScriptUnregister = void (*)(HMODULE module);
    using FnScriptWait = void (*)(uint32_t ms);
    using FnUnloadHandlerRegister = void (*)(HMODULE module, UnloadFn fn);
    using FnLogLine = void (*)(const char* msg);
    using FnNativeInit = void (*)(uint64_t hash);
    using FnNativePush64 = void (*)(uint64_t val);
    using FnNativeCall = uint64_t* (*)();

    HMODULE module = nullptr;
    FnGetGameBase getGameBase = nullptr;
    FnGetGameBuildName getGameBuildName = nullptr;
    FnPatternFind patternFind = nullptr;
    FnHudSubtitle hudSubtitle = nullptr;
    FnHudSubtitleClear hudSubtitleClear = nullptr;
    FnHudSubtitleCount hudSubtitleCount = nullptr;
    FnScriptRegister scriptRegister = nullptr;
    FnScriptUnregister scriptUnregister = nullptr;
    FnScriptWait scriptWait = nullptr;
    FnUnloadHandlerRegister unloadHandlerRegister = nullptr;
    FnLogLine logLine = nullptr;
    FnNativeInit nativeInit = nullptr;
    FnNativePush64 nativePush64 = nullptr;
    FnNativeCall nativeCall = nullptr;

    bool load();
    bool ready_for_subtitles() const;
    bool is_scripted_conversation_playing() const;
};

struct PatternScanResult {
    uintptr_t address = 0;
    int match_count = 0;
};

// Scans the executable's .text section (via PE headers) for an IDA-style byte pattern
// such as "41 57 ?? 56". Returns first match address and total match count.
PatternScanResult scan_text_section(uintptr_t game_base, std::string_view pattern);

}  // namespace copsub
