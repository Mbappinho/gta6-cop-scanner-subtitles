#include "vicehook_api.h"

#include <cstdint>
#include <vector>

namespace copsub {

namespace {

constexpr uint64_t kHashIsAnyScriptedConversationPlaying = 0x6BB86CE0A5ECA795ULL;

template <typename T>
T resolve_export(HMODULE mod, const char* name) {
    return reinterpret_cast<T>(GetProcAddress(mod, name));
}

bool parse_pattern(std::string_view pat, std::vector<uint8_t>& bytes, std::vector<uint8_t>& mask) {
    bytes.clear();
    mask.clear();

    auto hex_val = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };

    size_t i = 0;
    while (i < pat.size()) {
        while (i < pat.size() && (pat[i] == ' ' || pat[i] == '\t')) ++i;
        if (i >= pat.size()) break;

        if (pat[i] == '?') {
            bytes.push_back(0);
            mask.push_back(0);
            ++i;
            if (i < pat.size() && pat[i] == '?') ++i;
            continue;
        }

        if (i + 1 >= pat.size()) return false;
        const int hi = hex_val(pat[i]);
        const int lo = hex_val(pat[i + 1]);
        if (hi < 0 || lo < 0) return false;
        bytes.push_back(static_cast<uint8_t>((hi << 4) | lo));
        mask.push_back(1);
        i += 2;
    }

    return !bytes.empty();
}

bool find_text_range(uintptr_t game_base, uintptr_t& out_start, size_t& out_size) {
    if (game_base == 0) return false;
    __try {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(game_base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(game_base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

        const auto* sec = IMAGE_FIRST_SECTION(nt);
        for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
            if (memcmp(sec[i].Name, ".text", 5) == 0) {
                out_start = game_base + sec[i].VirtualAddress;
                out_size = sec[i].Misc.VirtualSize;
                return out_size > 0;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return false;
}

bool call_native_bool_noargs(const ViceHookApi& api, uint64_t hash) {
    __try {
        api.nativeInit(hash);
        uint64_t* ret = api.nativeCall();
        if (ret != nullptr) {
            return (*ret & 0xFFFFFFFFULL) != 0;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return false;
}

}  // namespace

bool ViceHookApi::load() {
    module = GetModuleHandleW(L"ViceHook.dll");
    if (!module) return false;

    getGameBase = resolve_export<FnGetGameBase>(module, "getGameBase");
    getGameBuildName = resolve_export<FnGetGameBuildName>(module, "getGameBuildName");
    patternFind = resolve_export<FnPatternFind>(module, "patternFind");
    hudSubtitle = resolve_export<FnHudSubtitle>(module, "hudSubtitle");
    hudSubtitleClear = resolve_export<FnHudSubtitleClear>(module, "hudSubtitleClear");
    hudSubtitleCount = resolve_export<FnHudSubtitleCount>(module, "hudSubtitleCount");
    scriptRegister = resolve_export<FnScriptRegister>(module, "scriptRegister");
    scriptUnregister = resolve_export<FnScriptUnregister>(module, "scriptUnregister");
    scriptWait = resolve_export<FnScriptWait>(module, "scriptWait");
    unloadHandlerRegister = resolve_export<FnUnloadHandlerRegister>(module, "unloadHandlerRegister");
    logLine = resolve_export<FnLogLine>(module, "logLine");
    nativeInit = resolve_export<FnNativeInit>(module, "nativeInit");
    nativePush64 = resolve_export<FnNativePush64>(module, "nativePush64");
    nativeCall = resolve_export<FnNativeCall>(module, "nativeCall");

    return scriptRegister != nullptr && scriptWait != nullptr;
}

bool ViceHookApi::ready_for_subtitles() const {
    return hudSubtitle != nullptr && hudSubtitleClear != nullptr && hudSubtitleCount != nullptr;
}

bool ViceHookApi::is_scripted_conversation_playing() const {
    if (!nativeInit || !nativeCall) return false;
    return call_native_bool_noargs(*this, kHashIsAnyScriptedConversationPlaying);
}

PatternScanResult scan_memory_seh(uintptr_t start,
                                   size_t size,
                                   const uint8_t* bytes,
                                   const uint8_t* mask,
                                   size_t pat_len) noexcept {
    PatternScanResult res{};
    if (pat_len == 0 || pat_len > size) return res;

    const auto* mem = reinterpret_cast<const uint8_t*>(start);
    const size_t limit = size - pat_len;
    const uint8_t first = bytes[0];
    const bool first_wild = (mask[0] == 0);

    __try {
        for (size_t i = 0; i <= limit; ++i) {
            if (!first_wild && mem[i] != first) continue;
            bool ok = true;
            for (size_t j = 1; j < pat_len; ++j) {
                if (mask[j] && mem[i + j] != bytes[j]) {
                    ok = false;
                    break;
                }
            }
            if (ok) {
                if (res.match_count == 0) {
                    res.address = start + i;
                }
                ++res.match_count;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return PatternScanResult{};
    }
    return res;
}

PatternScanResult scan_text_section(uintptr_t game_base, std::string_view pattern) {
    std::vector<uint8_t> bytes;
    std::vector<uint8_t> mask;
    if (!parse_pattern(pattern, bytes, mask)) return PatternScanResult{};

    uintptr_t start = 0;
    size_t size = 0;
    if (!find_text_range(game_base, start, size)) return PatternScanResult{};
    return scan_memory_seh(start, size, bytes.data(), mask.data(), bytes.size());
}

}  // namespace copsub
