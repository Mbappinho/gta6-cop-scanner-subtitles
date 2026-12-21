# Cop Scanner French Subtitles — Milestone 1 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan step-by-step.

**Goal:** Build, unit-test, and install the standalone C++20 VISE plugin (`cop-scanner-subtitles.asi`) that hooks GTA 6 `1.0.2.1`'s `audScannerSentence` pipeline, logs live scanner hashes, and displays translated French subtitles in the bottom subtitle bar without overwriting official mission subtitles.

**Architecture:** Four pure Win32-independent C++20 core modules (`text_sanitizer`, `config`, `dictionary`, `subtitle_controller`) tested via `build\test_core.exe`, wired into a runtime layer (`vicehook_api`, `scanner_hooks` with vendored MinHook + SEH memory guards, and `dllmain`).

**Tech Stack:** C++20, MSVC 2022 (`14.44`, `/MT`), Windows SDK `10.0.26100.0`, MinHook x64, VISE `0.9.0` (`ViceHook.dll`).

**Spec:** `docs/superpowers/specs/2026-12-21-cop-scanner-subtitles-design.md`

## Global Constraints
- Target build: GTA 6 `1.0.2.1` on VODKA + VISE `0.9.0` (`C:\Users\kaoth\AppData\Local\VODKA`).
- Static CRT (`/MT`) — no external VC++ runtime or `ViceHook.lib` import dependencies.
- `ViceHook::hookInstall` / `hookRemove` are stubs; use vendored MinHook directly.
- Never overwrite official mission/cutscene subtitles (`AUDIO::_IS_ANY_SCRIPTED_CONVERSATION_PLAYING` `0x6BB86CE0A5ECA795` + `hudSubtitleCount`).
- Never pass invalid control bytes or > 511 bytes to `hudSubtitle`.
- Zero heap allocations or file I/O inside MinHook detour callbacks.
- No raw hex hashes shown on HUD when `debug_show_unmapped = false`.

## Review Focus
1. French UTF-8 accents (`é à ç œ ê î û`) preserved and truncation at 510 bytes never splits a multi-byte UTF-8 sequence.
2. Control bytes (`\n`, `\r`, `\t`, `0x01`, `0x7F`, C1 `0xC2 0x80..0x9F`) stripped so `ViceHook::hudSubtitle` never rejects our strings.
3. Official mission dialogue / active external subtitle prevents overwriting and defers cleanly until cleared or TTL expires.
4. `CancelAllReports` clears our own subtitle handle and never touches handle `0`.
5. Malformed or missing INI / JSON files fall back safely without throwing/crashing, and unmapped hashes return `std::nullopt`.

## Tasks
- [x] **Step 1:** Initialize Git repo, `.gitignore`, spec, plan, and `README.md`.
- [x] **Step 2:** Vendor MinHook (only `LICENSE.txt`, `include/MinHook.h`, and required `src/` files) into `third_party/minhook/`.
- [x] **Step 3:** Implement and unit-test `text_sanitizer`, `config`, `dictionary`, and `subtitle_controller` (TDD).
- [x] **Step 4:** Implement `vicehook_api`, `scanner_hooks`, `dllmain`, and default `assets/` files (`cop-scanner-subtitles.ini`, `cop-scanner-fr.json`).
- [x] **Step 5:** Create `build.ps1`, build + run tests, verify `dumpbin /DEPENDENTS`, install into `C:\Users\kaoth\AppData\Local\VODKA\plugins\`, and commit.
