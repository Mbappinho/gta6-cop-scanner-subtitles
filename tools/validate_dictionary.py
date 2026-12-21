"""Validate a Cop Scanner v2 dictionary JSON for pull requests.

Checks UTF-8 JSON validity, schema, language, voices, location_rules keys,
100% coverage against canonical EN keys (assets/cop-scanner-fr.json),
non-empty targets, absence of ASCII control characters, and {placeholder} parity.

Usage:
  python tools/validate_dictionary.py assets/cop-scanner-es.json
  python tools/validate_dictionary.py assets/cop-scanner-es.json --allow-partial
  python tools/validate_dictionary.py assets/cop-scanner-en.json
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CANONICAL_PATH = ROOT / "assets" / "cop-scanner-fr.json"

HEX_RE = re.compile(r"^0x[0-9A-Fa-f]{1,8}$")
PLACEHOLDER_RE = re.compile(r"\{([^}]+)\}")
ALLOWED_ROLES = {"dispatch", "officer", "police", "unit", "heli", "helico", "air", "default"}
ALLOWED_LOC_RULES = {
    "in",
    "in_county",
    "on",
    "on_the",
    "on_the_plural",
    "at",
    "at_the",
    "near",
    "downtown",
    "connector_on",
    "connector_and",
}


def has_ctrl(s: str) -> bool:
    return any(ord(c) < 0x20 or ord(c) == 0x7F for c in s)


def validate(dict_path: Path, allow_partial: bool) -> int:
    try:
        data = json.loads(dict_path.read_text(encoding="utf-8"))
    except Exception as exc:
        print(f"[FAIL] Could not parse UTF-8 JSON {dict_path}: {exc}")
        return 1

    if not isinstance(data, dict):
        print("[FAIL] Root JSON value must be an object.")
        return 1

    errors: list[str] = []

    if data.get("schema") != "cop-scanner-dict.v2":
        errors.append(f"schema must be 'cop-scanner-dict.v2' (got {data.get('schema')!r})")

    lang = data.get("language")
    if not isinstance(lang, str) or not lang.strip():
        errors.append("'language' must be a non-empty string (e.g. 'en', 'fr', 'es')")

    passthrough = data.get("passthrough", False)
    if not isinstance(passthrough, bool):
        errors.append("'passthrough' must be a boolean if present")

    voices = data.get("voices", {})
    if not isinstance(voices, dict) or not voices:
        errors.append("'voices' must be a non-empty object mapping hex hash -> role")
    else:
        for k, v in voices.items():
            if not isinstance(k, str) or not HEX_RE.match(k):
                errors.append(f"Invalid voice hash key: {k!r}")
            if not isinstance(v, str) or v.lower() not in ALLOWED_ROLES:
                errors.append(f"Invalid voice role for {k}: {v!r}")

    loc_rules = data.get("location_rules")
    if loc_rules is not None:
        if not isinstance(loc_rules, dict):
            errors.append("'location_rules' must be an object")
        else:
            for k, v in loc_rules.items():
                if k not in ALLOWED_LOC_RULES:
                    errors.append(f"Unknown location_rules key: {k!r}")
                if not isinstance(v, str):
                    errors.append(f"location_rules[{k!r}] must be a string")
                elif has_ctrl(v):
                    errors.append(f"Control character in location_rules[{k!r}]")

    if passthrough:
        exact = data.get("exact", {})
        if not isinstance(exact, dict):
            errors.append("'exact' must be an object")
        else:
            for k, v in exact.items():
                if not isinstance(v, str) or not v.strip():
                    errors.append(f"Empty override in exact[{k!r}]")
                elif has_ctrl(v):
                    errors.append(f"Control character in exact[{k!r}]")
        if errors:
            print(f"[FAIL] {dict_path} ({len(errors)} error(s)):")
            for e in errors[:30]:
                print("  -", e)
            return 1
        print(f"[PASS] {dict_path} (lang={lang}, passthrough=true, voices={len(voices)}, overrides={len(exact)})")
        return 0

    canonical = json.loads(CANONICAL_PATH.read_text(encoding="utf-8"))

    # 1. Exact sentences
    exact = data.get("exact", {})
    exact_done = 0
    exact_total = len(canonical["exact"])
    if not isinstance(exact, dict):
        errors.append("'exact' must be an object")
    else:
        exact_ci = {k.lower(): (k, v) for k, v in exact.items()}
        for en_k in canonical["exact"]:
            entry = exact.get(en_k) if en_k in exact else (exact_ci[en_k.lower()][1] if en_k.lower() in exact_ci else None)
            if not isinstance(entry, str) or not entry.strip():
                if not allow_partial:
                    errors.append(f"Missing/empty exact translation: {en_k!r}")
                continue
            if has_ctrl(entry):
                errors.append(f"Control character in exact[{en_k!r}]")
            exact_done += 1

    # 2. Slots
    slots = data.get("slots", {})
    slots_done = 0
    slots_total = sum(len(g) for g in canonical["slots"].values())
    if not isinstance(slots, dict):
        errors.append("'slots' must be an object")
    else:
        for slot_name, canon_grp in canonical["slots"].items():
            grp = slots.get(slot_name)
            if not isinstance(grp, dict):
                if not allow_partial:
                    errors.append(f"Missing slot group: {slot_name!r}")
                continue
            grp_ci = {k.lower(): v for k, v in grp.items()}
            for val_k in canon_grp:
                fr_v = grp.get(val_k) if val_k in grp else grp_ci.get(val_k.lower())
                if not isinstance(fr_v, str) or not fr_v.strip():
                    if not allow_partial:
                        errors.append(f"Missing/empty slot value: {slot_name!r}[{val_k!r}]")
                    continue
                if has_ctrl(fr_v):
                    errors.append(f"Control character in slots[{slot_name!r}][{val_k!r}]")
                slots_done += 1

    # 3. Templates
    templates = data.get("templates", [])
    tmpl_done = 0
    tmpl_total = len(canonical["templates"])
    if not isinstance(templates, list):
        errors.append("'templates' must be an array")
    else:
        t_map: dict[str, str] = {}
        for idx, item in enumerate(templates):
            if not isinstance(item, dict) or not isinstance(item.get("en"), str) or not isinstance(item.get("fr"), str):
                errors.append(f"Invalid template object at index {idx}")
                continue
            en_norm = re.sub(r"\}\{", "} {", item["en"].strip())
            fr_val = item["fr"]
            t_map[en_norm.lower()] = fr_val
            if fr_val.strip():
                if has_ctrl(fr_val):
                    errors.append(f"Control character in template {en_norm!r}")
                if "}{" in fr_val:
                    errors.append(f"Adjacent '}}{{' placeholders in template {en_norm!r} -> {fr_val!r}")
                en_slots = {p.lower() for p in PLACEHOLDER_RE.findall(en_norm)}
                fr_slots = {p.lower() for p in PLACEHOLDER_RE.findall(fr_val)}
                if en_slots != fr_slots:
                    missing = sorted(en_slots - fr_slots)
                    extra = sorted(fr_slots - en_slots)
                    errors.append(
                        f"Placeholder mismatch for {en_norm!r}: missing={missing} unknown={extra}"
                    )

        for ct in canonical["templates"]:
            en_norm = re.sub(r"\}\{", "} {", ct["en"].strip()).lower()
            val = t_map.get(en_norm)
            if not isinstance(val, str) or not val.strip():
                if not allow_partial:
                    errors.append(f"Missing/empty template: {ct['en']!r}")
                continue
            tmpl_done += 1

    total_done = exact_done + slots_done + tmpl_done
    total_all = exact_total + slots_total + tmpl_total
    pct = (100.0 * total_done / total_all) if total_all else 100.0

    print(
        f"Coverage for {dict_path} (lang={lang}): {pct:.1f}% "
        f"[exact {exact_done}/{exact_total}, templates {tmpl_done}/{tmpl_total}, slots {slots_done}/{slots_total}]"
    )

    if errors:
        print(f"[FAIL] {len(errors)} validation error(s):")
        for e in errors[:30]:
            print("  -", e)
        if len(errors) > 30:
            print(f"  ... and {len(errors) - 30} more")
        return 1

    print("[PASS] Dictionary is valid.")
    return 0


def main() -> None:
    parser = argparse.ArgumentParser(description="Validate a Cop Scanner v2 dictionary JSON.")
    parser.add_argument("dict_path", help="Path to cop-scanner-<lang>.json")
    parser.add_argument("--allow-partial", action="store_true", help="Allow missing/empty entries while translating")
    args = parser.parse_args()
    sys.exit(validate(Path(args.dict_path), args.allow_partial))


if __name__ == "__main__":
    main()
