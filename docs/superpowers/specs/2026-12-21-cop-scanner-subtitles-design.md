# GTA 6 Cop Scanner Subtitles (FR) — Design Spec

**Date:** 2026-12-21
**Status:** Approved by user
**Target:** GTA 6 build `1.0.2.1` on VODKA + VISE `0.9.0` (Windows x64)

## Intent & Why

In *Grand Theft Auto VI*, an in-story police scanner app (*Cop Scanner*) is installed on the protagonist's phone after the mission *Unwanted Attention*. The game provides no native subtitles for police scanner chatter, leaving non-English-speaking players without real-time tactical information (crime reports, suspect vehicle descriptions, locations, directions, helicopter/unit updates).

This project builds a standalone, lightweight, offline French subtitle mod dedicated exclusively to the *Cop Scanner*, rendered natively in the game's bottom subtitle bar.

## Goals, Non-Goals & Anti-Goals

### Goals
- Standalone VISE plugin package dropped into `VODKA\plugins\`: `cop-scanner-subtitles.asi`, `cop-scanner-subtitles.ini`, and `cop-scanner-fr.json`.
- Native bottom subtitle bar rendering via VISE's `ViceHook.dll` exports (`hudSubtitle`, `hudSubtitleClear`, `hudSubtitleCount`).
- Zero latency, zero FPS impact, 100% offline execution.
- External, human-editable UTF-8 JSON dictionary (`cop-scanner-fr.json`) supporting voice-role mapping, full sentence overrides, and fragment assembly.
- Configurable speaker prefixes (`[Dispatch]`, `[Police]`, `[Hélico]`, `[Radio Police]`).
- Diagnostic logging mode (`debug_log = true`) to capture unmapped phrase hashes during live gameplay.

### Non-Goals
- No custom radio / Self Radio features.
- No subtitles for music stations, podcasts, or random pedestrian banter.
- No custom DirectX / ImGui overlay.
- No redistribution of copyrighted Rockstar audio assets or extracted dumps.

### Anti-Goals
- Never overwrite or block official mission/cutscene subtitles.
- Never display raw hex hashes on screen in normal play (`debug_show_unmapped = false` by default).
- Never crash the game or allocate/log heavily on audio threads.

## Approaches Considered

1. **Approach 1 (Selected): Memory hook on `audScannerSentence` + pre-built FR JSON dictionary from `audio.rpf`**
   - Exact word-for-word match to what officers say, 0 ms latency, 100% offline, covers C++-triggered dispatch/heli/officer chatter.
   - Trade-off: requires an initial spike and Milestone 1 live hash capture before Milestone 2 bulk extraction/translation.
2. **Approach 2 (Rejected): High-level `AUDIO::_QUEUE_LAW_REPORT_*` native hooks with synthetic templates**
   - Misses C++-driven police AI chatter (pursuits, helicopter spotting/losing suspect, vehicle/clothing changes) and diverges from actual audio.
3. **Approach 3 (Rejected): Live loopback audio capture + real-time Whisper transcription**
   - Cannot isolate police radio from sirens/explosions/music, introduces 2–4 s lag, adds heavy GPU/CPU load, and degrades poorly under radio static.

## Architecture (Approved Choices)

- **Language & Toolchain:** C++20 compiled statically (`/MT`) with MSVC 2022 (`14.44`) + Windows SDK `10.0.26100.0`.
- **Hooking Library:** Vendored **MinHook** (x64). VISE 0.9.0's `ViceHook.dll` exports `hookInstall` / `hookRemove` as no-op stubs (`xor eax, eax; ret`), so detours must use MinHook directly.
- **Verified Game Targets (`game_scarlett_master.exe` `1.0.2.1`, ImageBase `0x140000000`):**
  - `ResolvePhrase` (`rva 0x366900`): captures `voice_id`, `phrase_node + 0x18`, `phrase_node + 0x4C`, `*(phrase_node + 0x50) + 0x00` (context hash), and `+ 0x14` (category).
  - `StartPlayback` (`rva 0x364940`): captures transition to playing state (`5`, with fallback `4`) and slot index at `sentence + 0x5C`.
  - `CancelAllReports` (`rva 0x23FC580`): cancels pending and active scanner subtitle handle safely.
- **Official Subtitle Priority:**
  - Checks `ANIMSCENE::_IS_CUTSCENE_PLAYING` (`0x5729033625EDA6F2`) and `hudSubtitleCount()` (replaced `AUDIO::_IS_ANY_SCRIPTED_CONVERSATION_PLAYING`, which triggered open-world false positives on ambient unsubtitled conversations).
  - If official dialogue or an external subtitle is active, the scanner subtitle is deferred (2.5 s TTL) rather than overwriting it; if a scripted conversation starts while our subtitle is showing, our handle is cleared immediately.
- **UTF-8 Safety:**
  - `ViceHook::hudSubtitle` rejects lengths `== 0` or `> 511`, bytes `< 0x20`, `0x7F`, and C1 controls (`0xC2 0x80..0x9F`). All text passes through `sanitize_subtitle_utf8` (max 510 bytes, UTF-8 codepoint-boundary truncation).

## Two-Milestone Delivery

1. **Milestone 1:** Standalone C++20 `.asi` plugin, unit tests, MinHook detours on `audScannerSentence`, native `hudSubtitle` controller, INI/JSON loaders, live diagnostic logging, installed into `VODKA\plugins\`. Verified in-game by capturing live Cop Scanner hashes.
2. **Milestone 2:** Offline Python pipeline inspecting `C:\DL\GTA6.v1.0.2.1\audio.rpf`, extracting `SpeechScanner` banks, transcribing EN lines, translating naturally to FR with grammatical fragment assembly in `cop-scanner-fr.json`, and full in-game validation.
