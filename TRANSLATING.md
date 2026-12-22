# Translating GTA 6 Cop Scanner Subtitles

Thank you for helping bring **Cop Scanner Subtitles** to more languages!  
You do **not** need to compile C++, reverse-engineer the game, or extract any RAM dumps. All translations live in a single standalone UTF-8 JSON file.

---

## How dictionaries work (`cop-scanner-dict.v2`)

Each language ships two files:

- `assets/cop-scanner-<code>.json` — the translation dictionary
- `assets/<code>/cop-scanner-subtitles.ini` — the default config pointing to it

A dictionary contains 5 main sections:

| Section | Purpose |
|---------|---------|
| `voices` | Maps voice hashes to roles (`dispatch`, `heli`). Copy as-is from the skeleton. |
| `location_rules` | Defines your language's prepositions for dynamic locations (`in`, `in_county`, `on`, `on_the`, `on_the_plural`, `at`, `at_the`, `near`, `downtown`, `connector_on`, `connector_and`). |
| `slots` | Reusable vocabulary groups (crimes, colors, vehicle classes, weapons, directions, pronouns, etc.). |
| `exact` | Fixed standalone radio lines (`"Officer down, repeat, officer down."`). |
| `templates` | Dynamic patterns with `{placeholder}` slots (`{"en": "Suspect on foot, headed {direction}.", "fr": "..."}`). |

> **Note:** Inside `templates`, the translated value field is named `"fr"` for backward compatibility with schema `cop-scanner-dict.v2`. Put your language's translation inside that `"fr"` field.

---

## Step 1 — Bootstrap your language skeleton

From the repo root (requires Python 3.10+):

```bash
python tools/init_language.py --lang es
```

Replace `es` with your ISO / BCP-47 language code (for example `de`, `it`, `pt-br`, `pl`, `ru`, `ja`, `zh-cn`).

This creates:
- `assets/cop-scanner-es.json` (all canonical English keys with empty `""` targets)
- `assets/es/cop-scanner-subtitles.ini` (ready-to-use config — don't forget to translate `prefix_heli` and `prefix_default`!)

---

## Step 2 — Translate carefully

Follow these rules so the C++ matcher and GTA 6 subtitle bar stay bug-free:

1. **Keep every `{placeholder}` name verbatim.**
   - Do **not** translate or alter placeholder names (`{area}`, `{direction}`, `{a weapon class}`, etc.).
   - Every placeholder present in `"en"` must appear in your translated string.
   - Adjacent placeholders (`}{`) are allowed in target translations (useful for CJK languages without spaces). Only `"en"` patterns require a space separator.
2. **No ASCII control characters** (`\n`, `\r`, `\t`, or characters `< 0x20` / `0x7F`). Keep every entry on a single line.
3. **Always save as UTF-8** (without mangling accents, Cyrillic, CJK, etc.).
4. **Keep radio codes & proper nouns verbatim** — e.g. `10-4`, `10-80`, `SWAT`, `VCIA`, `Bayside`, `Vice-Dale County`, `7-2-4`.
5. **Keep subtitles concise** — natural police radio phrasing reads much better in the bottom bar than literal word-for-word translation.
6. **Fill out `location_rules`** so dynamic locations sound natural in your language:
   ```json
   "location_rules": {
     "in": "en ",
     "in_county": "en el ",
     "on": "en ",
     "on_the": "en ",
     "on_the_plural": "en las ",
     "at": "en ",
     "at_the": "en ",
     "near": "cerca de ",
     "downtown": "en el centro",
     "connector_on": " en ",
     "connector_and": " y "
   }
   ```
   *(French contractions like `à le -> au` and `de le -> du` only run when `language` is `fr` / `fr-*` / `fr_*`, so other languages are never altered.)*

---

## Step 3 — Validate your dictionary

Check progress while translating:

```bash
python tools/validate_dictionary.py assets/cop-scanner-es.json --allow-partial
```

Before opening a Pull Request, run strict validation (must exit with `[PASS]` and 100.0% coverage):

```bash
python tools/validate_dictionary.py assets/cop-scanner-es.json
```

The validator checks:
- Valid UTF-8 JSON and schema `cop-scanner-dict.v2`
- Valid `language`, `voices`, and `location_rules` keys
- 100% coverage of `exact`, `templates`, and `slots`
- Zero empty strings or ASCII control characters
- Exact `{placeholder}` parity on every template

---

## Step 4 — Test live in GTA 6 (VODKA)

1. Copy `assets/cop-scanner-es.json` into `%LOCALAPPDATA%\VODKA\plugins\`.
2. Edit `%LOCALAPPDATA%\VODKA\plugins\cop-scanner-subtitles.ini`:
   ```ini
   dictionary_file = cop-scanner-es.json
   prefix_heli = [Heli]
   prefix_default = [Radio Policía]
   debug_log = true
   ```
3. Launch GTA 6, trigger Dispatch & Helicopter radio calls via the **Cop Scanner** app, and verify:
   - Accents and special characters display cleanly in the bottom subtitle bar.
   - *(Non-Latin scripts such as CJK or Cyrillic: make sure GTA 6's game language is set accordingly so the matching font library is loaded — otherwise the default EFIGS font displays `□□□`.)*
   - Dynamic places, vehicles, and directions sound natural.
   - No `[UNMAPPED]` lines appear in `%LOCALAPPDATA%\VODKA\plugins\cop-scanner-subtitles.log`.
4. Set `debug_log = false` when done (and leave `debug_log = false` in `assets/es/cop-scanner-subtitles.ini`).

---

## Step 5 — Submit a Pull Request

1. Fork this repository on GitHub.
2. Create a branch named `i18n/<code>` (e.g. `i18n/es`).
3. Add only these changes:
   - `assets/cop-scanner-<code>.json`
   - `assets/<code>/cop-scanner-subtitles.ini`
   - Add a row for your language in the **Community Translations** table in [README.md](README.md) and [README.fr.md](README.fr.md).
4. Make sure you do **not** commit any `*.log`, `build/`, `dist/`, or `speech-scanner-dump*.json` files.
5. Open a Pull Request and paste the output of `python tools/validate_dictionary.py assets/cop-scanner-<code>.json` in the PR description!

### PR Checklist
- [ ] Created with `python tools/init_language.py --lang <code>`
- [ ] `python tools/validate_dictionary.py assets/cop-scanner-<code>.json` prints `[PASS]` at **100.0%**
- [ ] Tested in-game on GTA 6 (`1.0.2.1` / VODKA + VISE `0.9.0`)
- [ ] `debug_log = false` in `assets/<code>/cop-scanner-subtitles.ini`
- [ ] Updated language tables in `README.md` and `README.fr.md`
- [ ] No logs, builds, or copyrighted game dumps committed
