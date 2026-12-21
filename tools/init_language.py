"""Bootstrap a new community translation skeleton without needing a RAM dump.

Reads canonical English keys from assets/cop-scanner-fr.json and creates:
  - assets/cop-scanner-<lang>.json (with empty "" targets ready to translate)
  - assets/<lang>/cop-scanner-subtitles.ini (ready-to-use config)

Usage:
  python tools/init_language.py --lang es
  python tools/init_language.py --lang pt-br --force
"""

from __future__ import annotations

import argparse
import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CANONICAL_PATH = ROOT / "assets" / "cop-scanner-fr.json"

LANG_RE = re.compile(r"^[a-z]{2,3}(?:[-_][a-z]{2,4})?$")

STARTER_LOCATION_RULES = {
    "in": "in ",
    "in_county": "in ",
    "on": "on ",
    "on_the": "on the ",
    "on_the_plural": "on the ",
    "at": "at ",
    "at_the": "at the ",
    "near": "near ",
    "downtown": "Downtown",
    "connector_on": " on ",
    "connector_and": " and ",
}


def main() -> None:
    parser = argparse.ArgumentParser(description="Create a translation skeleton for a new language.")
    parser.add_argument("--lang", required=True, help="BCP-47 / ISO language code (e.g. es, de, pt-br, it)")
    parser.add_argument("--force", action="store_true", help="Overwrite existing output files")
    args = parser.parse_args()

    lang = args.lang.strip().lower()
    if not LANG_RE.match(lang):
        raise SystemExit(f"Invalid language code: {lang!r} (expected e.g. es, de, it, pt-br)")
    if lang in ("en", "fr"):
        raise SystemExit(f"Language {lang!r} already ships officially in this repository.")

    if not CANONICAL_PATH.exists():
        raise SystemExit(f"Canonical dictionary not found: {CANONICAL_PATH}")

    canonical = json.loads(CANONICAL_PATH.read_text(encoding="utf-8"))

    dict_out = ROOT / "assets" / f"cop-scanner-{lang}.json"
    ini_dir = ROOT / "assets" / lang
    ini_out = ini_dir / "cop-scanner-subtitles.ini"

    if not args.force:
        for p in (dict_out, ini_out):
            if p.exists():
                raise SystemExit(f"File already exists: {p} (use --force to overwrite)")

    skeleton = {
        "schema": "cop-scanner-dict.v2",
        "language": lang,
        "notes": (
            f"Community translation ({lang}) for GTA 6 1.0.2.1 Cop Scanner. "
            "Translate all values while keeping every {placeholder} name verbatim. "
            "Note: the template target key is named 'fr' for schema compatibility."
        ),
        "voices": canonical["voices"],
        "location_rules": STARTER_LOCATION_RULES,
        "exact": {k: "" for k in canonical["exact"].keys()},
        "slots": {
            slot: {k: "" for k in grp.keys()}
            for slot, grp in canonical["slots"].items()
        },
        "templates": [{"en": t["en"], "fr": ""} for t in canonical["templates"]],
        "phrases": {},
        "sentences": {},
    }

    dict_out.write_text(json.dumps(skeleton, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

    ini_dir.mkdir(parents=True, exist_ok=True)
    ini_content = f"""; GTA 6 Cop Scanner Subtitles ({lang.upper()} Edition)
[general]
enabled = true

; Show a subtle speaker prefix before each line (translate these labels!)
show_speaker_prefix = true
prefix_dispatch = [Dispatch]
prefix_officer = [Police]
prefix_heli = [Heli]
prefix_default = [Police Radio]

; JSON UTF-8 dictionary filename or absolute path
dictionary_file = cop-scanner-{lang}.json

; Subtitle display duration (ms)
min_duration_ms = 2500
max_duration_ms = 9000
ms_per_char = 65

; Only show subtitles when the player's police radio audio channel is actually active
only_when_audible = true
; Also show nearby spatialized NPC / police cruiser radios
include_nearby_npc_radio = false

; Diagnostics: write captured events to cop-scanner-subtitles.log
debug_log = false
; Keep false during normal gameplay so raw hashes are never displayed
debug_show_unmapped = false
"""
    ini_out.write_text(ini_content, encoding="utf-8")

    n_exact = len(skeleton["exact"])
    n_tmpl = len(skeleton["templates"])
    n_slot_vals = sum(len(g) for g in skeleton["slots"].values())
    print(f"Created skeleton for '{lang}':")
    print(f"  - {dict_out} ({n_exact} exact, {n_tmpl} templates, {len(skeleton['slots'])} slot groups / {n_slot_vals} values)")
    print(f"  - {ini_out}")
    print(f"Next: translate values, then run: python tools/validate_dictionary.py {dict_out.relative_to(ROOT)}")


if __name__ == "__main__":
    main()
