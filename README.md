<div align="center">

# GTA 6 — Cop Scanner Subtitles

**Real-time subtitles for the in-game police radio app (*Cop Scanner*) inside GTA 6's native bottom subtitle bar.**

🇬🇧 **English** | [🇫🇷 Français](README.fr.md) | [🌍 Translate to your language](TRANSLATING.md)

[![Release](https://img.shields.io/github/v/release/Mbappinho/gta6-cop-scanner-subtitles?style=flat-square)](https://github.com/Mbappinho/gta6-cop-scanner-subtitles/releases/latest)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg?style=flat-square)](LICENSE)
[![Platform](https://img.shields.io/badge/GTA%206-1.0.2.1%20%7C%20VODKA%20%2B%20VISE%200.9.0-orange.svg?style=flat-square)](https://github.com/Mbappinho/gta6-cop-scanner-subtitles/releases/latest)

</div>

---

## Why this mod exists

After the *Unwanted Attention* story mission, GTA 6 unlocks the **Cop Scanner** phone app — a live police radio broadcasting dispatch calls, suspect descriptions, vehicle sightings, and helicopter pursuits. However, the base game does **not** display subtitles for those transmissions.

**Cop Scanner Subtitles** reads the game's live expanded transcripts directly from RAM (no OCR, no Whisper/STT, no external overlay) and displays them cleanly in the **native bottom subtitle bar** — available in **English**, **French**, and **Simplified Chinese** (community), with simple JSON tooling to add any other language.

## Features

- **Native bottom subtitle bar** — renders via `ViceHook.dll` (`hudSubtitle`), seamlessly matching the game's look and feel.
- **100% offline & zero audio latency** — hooks GTA 6's `SpeechScanner` engine directly in RAM (no speech-to-text, no internet, no background processes).
- **Audio-synced timing** — respects RAGE's per-phrase `delay_ms` pre-delay (`audSoundInitParams + 0xF8`) so subtitles appear right when the voice starts speaking.
- **Audibility filter (no phantom subtitles)** — hooks `UpdateScannerEmitter` to monitor `ScannerFE` (player radio) vs `ScannerPos` (distant NPC cruiser radios) so you never see subtitles for distant police chatter you cannot hear.
- **Mission dialogue always wins** — yields during cutscenes (`ANIMSCENE::_IS_CUTSCENE_PLAYING`) and whenever another HUD subtitle is active (`hudSubtitleCount()`), avoiding false positives from ambient open-world conversations.
- **Minimal footprint** — single standalone C++20 `.asi` plugin (static CRT `/MT`) depending **only on `KERNEL32.dll`**.
- **Community translation ready** — external UTF-8 JSON dictionaries (`cop-scanner-dict.v2`) with custom preposition rules (`location_rules`) and CLI bootstrap/validation scripts.

---

## Editions & Downloads

Pick the edition matching your language from the **[Releases page](https://github.com/Mbappinho/gta6-cop-scanner-subtitles/releases/latest)**:

| Edition | Download Archive | Dictionary | Coverage |
|---------|-----------------|------------|----------|
| 🇬🇧 **English (`EN`)** | `cop-scanner-subtitles-v1.0.1-EN.zip` | `cop-scanner-en.json` (`passthrough: true`) | 100% — displays the game's live RAM transcripts verbatim |
| 🇫🇷 **French (`FR`)** | `cop-scanner-subtitles-v1.0.1-FR.zip` | `cop-scanner-fr.json` | 100% — Dispatch, Commentary & VCPD Helicopter (`695` exact, `1,742` templates, `91` slot groups / `1,580` values) |
| 🇨🇳 **Chinese (Simplified, `ZH-CN`)** | `cop-scanner-subtitles-v1.0.1-ZH-CN.zip` | `cop-scanner-zh-cn.json` | 100% — Community translation by [@MsorryTang](https://github.com/MsorryTang) (`695` exact, `1,742` templates, `91` slot groups / `1,580` values; requires Chinese game font/language) |

> **All editions share the exact same `.asi` binary** — only the config (`cop-scanner-subtitles.ini`) and JSON dictionary differ.

---

## Requirements

- **GTA 6 (`1.0.2.1`)**
- **VODKA + VISE `0.9.0`**

---

## Installation

1. Download `cop-scanner-subtitles-v1.0.1-EN.zip`, `-FR.zip`, or `-ZH-CN.zip` from **[Releases](https://github.com/Mbappinho/gta6-cop-scanner-subtitles/releases/latest)**.
2. Extract these **3 files** into your VODKA plugins folder (usually `%LOCALAPPDATA%\VODKA\plugins\`):
   - `cop-scanner-subtitles.asi`
   - `cop-scanner-en.json` *(or `cop-scanner-fr.json` / `cop-scanner-zh-cn.json`)*
   - `cop-scanner-subtitles.ini`
3. Launch GTA 6 and open the **Cop Scanner** app on your phone.

To uninstall, simply delete those 3 files from `VODKA\plugins\`.

---

## Configuration (`cop-scanner-subtitles.ini`)

| Key | Default (`EN` / `FR`) | Description |
|-----|-----------------------|-------------|
| `enabled` | `true` | Enable or disable the plugin |
| `show_speaker_prefix` | `true` | Prepend a speaker tag before each subtitle |
| `prefix_dispatch` | `[Dispatch]` | Prefix for Dispatch Central voices |
| `prefix_officer` | `[Police]` | Prefix for ground officer voices |
| `prefix_heli` | `[Heli]` / `[Hélico]` | Prefix for VCPD Helicopter voices |
| `prefix_default` | `[Police Radio]` / `[Radio Police]` | Fallback prefix for unclassified voices |
| `dictionary_file` | `cop-scanner-en.json` / `cop-scanner-fr.json` | Dictionary filename or absolute path |
| `min_duration_ms` | `2500` | Minimum subtitle display duration (ms) |
| `max_duration_ms` | `9000` | Maximum subtitle display duration (ms) |
| `ms_per_char` | `65` (`130` for `zh-cn`) | Extra duration added per UTF-8 codepoint (ms) |
| `only_when_audible` | `true` | Only display subtitles when the player radio channel (`ScannerFE`) is active |
| `include_nearby_npc_radio` | `false` | Also display spatialized nearby NPC / cruiser radios (`ScannerPos`) |
| `debug_log` | `false` | Write captured events and diagnostics to `cop-scanner-subtitles.log` |
| `debug_show_unmapped` | `false` | Show untranslated raw strings in-game (diagnostics only) |

---

## Community Translations

Want to play in **Spanish, German, Portuguese, Italian, Polish, Russian, Japanese**, or any other language?
You do **not** need to reverse-engineer the game or dump anything — read **[TRANSLATING.md](TRANSLATING.md)** for the complete step-by-step Pull Request guide!

| Language | Code | Status | Dictionary |
|----------|------|--------|------------|
| English | `en` | ✅ Official (passthrough) | `assets/cop-scanner-en.json` |
| French | `fr` | ✅ Official (100%) | `assets/cop-scanner-fr.json` |
| Chinese (Simplified) | `zh-cn` | ✅ Community (100%) | `assets/cop-scanner-zh-cn.json` |
| *Your language?* | `xx` | 🤝 PR welcome! | See [TRANSLATING.md](TRANSLATING.md) |

> **Note for non-Latin / CJK scripts (e.g. `zh-cn`):** GTA 6 must run in a matching game language so the CJK font pack is loaded. With the default EFIGS font library (`gfxfontlib_efigs.gfx`), CJK characters render as squares (`□□□`).

---

## Building from Source

### Prerequisites
- Windows 10/11
- **MSVC 2022 Build Tools** (x64) + Windows SDK 10
- **Python 3.10+** (optional, for translator tools and dictionary regeneration)

### Commands

```powershell
# Run unit tests (15/15) and build build\cop-scanner-subtitles.asi
.\build.ps1

# Build, test, and install a specific edition into VODKA\plugins\
.\build.ps1 -Install -Lang en
.\build.ps1 -Install -Lang fr
.\build.ps1 -Install -Lang zh-cn

# Also overwrite an existing cop-scanner-subtitles.ini
.\build.ps1 -Install -Lang fr -ForceConfig

# Build and generate release zips (EN, FR, ZH-CN) in dist\
.\build.ps1 -Package
```

### Architecture Overview

The plugin installs **6 verified x64 MinHook detours** on `game_scarlett_master.exe` (`1.0.2.1`), using signature scanning (each pattern uniquely matches `n=1` across `.text`):

| Hook | RVA (`1.0.2.1`) | Purpose |
|------|----------------|---------|
| `ResolvePhrase` | `0x366900` | Captures phrase context hash, category, and pre-delay fallback |
| `StartPlayback` | `0x364940` | Triggers strictly on `prev_state != 5 -> new_state == 5`; reads `bus_mode` (`+0xB4`) & `channel` (`+0xC0`) |
| `CancelAllReports` | `0x23FC580` | Cancels active, deferred, and scheduled subtitles |
| `ResolveSpeechContext` | `0x2438570` | Reads exact expanded English text + 64-bit `sound_hash` from RAM |
| `AppendResolvedPhrase` | `0x1A205C0` | Captures voice role (`Dispatch_Central` / `Dispatch_Heli`) and audio `delay_ms` |
| `UpdateScannerEmitter` | `0xB99F80` | Tracks live `ScannerFE` / `ScannerPos` handle activity for audibility filtering |

No copyrighted Rockstar game files, audio assets, or RAM dumps are included in this repository.

---

## License

Released under the [MIT License](LICENSE). Vendored [MinHook](third_party/minhook/LICENSE.txt) remains under the BSD 2-Clause License.
