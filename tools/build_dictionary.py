"""Merge translated French shards (Dispatch + VCPD Helicopter) in tools/translations/
into assets/cop-scanner-fr.json and validate 100% coverage against build/i18n/ extracts.
"""

from __future__ import annotations

import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DUMP_PATH = Path(r"C:\Users\kaoth\AppData\Local\VODKA\plugins\speech-scanner-dump.json")
I18N_DIR = ROOT / "build" / "i18n"
TRANS_DIR = ROOT / "tools" / "translations"
OUT_PATH = ROOT / "assets" / "cop-scanner-fr.json"

PLACEHOLDER_RE = re.compile(r"\{([^}]+)\}")


def load_json(path: Path):
    return json.loads(path.read_text(encoding="utf-8"))


def normalize_template_key(s: str) -> str:
    return re.sub(r"\}\{", "} {", s.strip())


def main() -> None:
    vocab_en: dict[str, list[str]] = load_json(I18N_DIR / "vocab_en.json")
    exact_en: list[str] = load_json(I18N_DIR / "exact_en_0.json") + load_json(I18N_DIR / "exact_en_1.json")
    templates_en: list[str] = []
    for i in range(4):
        templates_en.extend(load_json(I18N_DIR / f"templates_en_{i}.json"))

    # Merge Heli EN deltas if present
    heli_vocab_en_path = I18N_DIR / "heli_vocab_en.json"
    if heli_vocab_en_path.exists():
        heli_vocab_en: dict[str, list[str]] = load_json(heli_vocab_en_path)
        for slot, vals in heli_vocab_en.items():
            existing = vocab_en.setdefault(slot, [])
            seen_ci = {x.lower() for x in existing}
            for v in vals:
                if v.lower() not in seen_ci:
                    seen_ci.add(v.lower())
                    existing.append(v)

    heli_exact_en_path = I18N_DIR / "heli_exact_en.json"
    if heli_exact_en_path.exists():
        seen_ex = {s.lower() for s in exact_en}
        for s in load_json(heli_exact_en_path):
            if s.lower() not in seen_ex:
                seen_ex.add(s.lower())
                exact_en.append(s)

    seen_t_en = {normalize_template_key(t).lower() for t in templates_en}
    for i in range(2):
        hp = I18N_DIR / f"heli_templates_en_{i}.json"
        if hp.exists():
            for t in load_json(hp):
                nt = normalize_template_key(t)
                if nt.lower() not in seen_t_en:
                    seen_t_en.add(nt.lower())
                    templates_en.append(nt)

    # Load Dispatch FR shards
    vocab_fr: dict[str, dict[str, str]] = load_json(TRANS_DIR / "vocab_fr.json")
    exact_fr: dict[str, str] = {}
    for i in range(2):
        exact_fr.update(load_json(TRANS_DIR / f"exact_fr_{i}.json"))

    templates_fr_map: dict[str, str] = {}
    for i in range(4):
        for k, v in load_json(TRANS_DIR / f"templates_fr_{i}.json").items():
            # Normalize adjacent placeholders ("}{" -> "} {") to match runtime engine spacing
            norm_k = normalize_template_key(k)
            templates_fr_map[norm_k] = v
            templates_fr_map.setdefault(k, v)

    # Merge Heli FR shards without overwriting Dispatch entries
    heli_vocab_fr_path = TRANS_DIR / "heli_vocab_fr.json"
    if heli_vocab_fr_path.exists():
        heli_vocab_fr: dict[str, dict[str, str]] = load_json(heli_vocab_fr_path)
        for slot, grp in heli_vocab_fr.items():
            dst = vocab_fr.setdefault(slot, {})
            for k, v in grp.items():
                dst.setdefault(k, v)

    heli_exact_fr_path = TRANS_DIR / "heli_exact_fr.json"
    if heli_exact_fr_path.exists():
        for k, v in load_json(heli_exact_fr_path).items():
            exact_fr.setdefault(k, v)

    for i in range(2):
        hp = TRANS_DIR / f"heli_templates_fr_{i}.json"
        if hp.exists():
            for k, v in load_json(hp).items():
                norm_k = normalize_template_key(k)
                templates_fr_map.setdefault(norm_k, v)
                templates_fr_map.setdefault(k, v)

    errors: list[str] = []

    # 1. Validate vocab coverage
    for slot, vals in vocab_en.items():
        if slot not in vocab_fr:
            errors.append(f"Missing vocab slot: {slot!r}")
            continue
        grp = vocab_fr[slot]
        grp_ci = {k.lower(): v for k, v in grp.items()}
        for v in vals:
            fr_val = grp.get(v) if v in grp else grp_ci.get(v.lower())
            if fr_val is None:
                errors.append(f"Missing vocab value: {slot!r}[{v!r}]")
            elif not str(fr_val).strip():
                errors.append(f"Empty vocab value: {slot!r}[{v!r}]")

    # 2. Flatten recursive vocab slots so C++ matcher sees all composite classes directly
    def merge_into(dst_slot: str, src_slots: list[str]) -> None:
        merged = dict(vocab_fr.get(dst_slot, {}))
        for src in src_slots:
            for k, v in vocab_fr.get(src, {}).items():
                merged.setdefault(k, v)
        if merged:
            vocab_fr[dst_slot] = merged

    def build_prefixed(dst_slot: str, src_slot: str, en_prefix: str, fr_prefix: str) -> None:
        out_grp = dict(vocab_fr.get(dst_slot, {}))
        for k, v in vocab_fr.get(src_slot, {}).items():
            out_grp.setdefault(en_prefix + k, fr_prefix + v)
        if out_grp:
            vocab_fr[dst_slot] = out_grp

    merge_into("road vehicle class", ["automobile class", "motorcycle class", "special vehicle"])
    merge_into(
        "a road vehicle class",
        ["a automobile class", "a bicycle class", "a motorcycle class", "a special vehicle"],
    )

    build_prefixed("driving a automobile class", "a automobile class", "driving ", "au volant d'")
    build_prefixed("driving a special vehicle", "a special vehicle", "driving ", "au volant d'")
    build_prefixed("driving a bicycle class", "a bicycle class", "riding ", "sur ")
    build_prefixed("driving a motorcycle class", "a motorcycle class", "riding ", "sur ")
    merge_into(
        "driving a road vehicle class",
        [
            "driving a automobile class",
            "driving a bicycle class",
            "driving a motorcycle class",
            "driving a special vehicle",
        ],
    )

    build_prefixed("in a automobile class", "a automobile class", "in ", "dans ")
    build_prefixed("in a special vehicle", "a special vehicle", "in ", "dans ")
    build_prefixed("in a bicycle class", "a bicycle class", "on ", "sur ")
    build_prefixed("in a motorcycle class", "a motorcycle class", "on ", "sur ")
    merge_into(
        "in a road vehicle class",
        [
            "in a automobile class",
            "in a bicycle class",
            "in a motorcycle class",
            "in a special vehicle",
        ],
    )

    merge_into("unit name", ["air unit name"])

    # 3. Validate exact sentences coverage
    clean_exact: dict[str, str] = {}
    exact_fr_ci = {k.lower(): v for k, v in exact_fr.items()}
    for s in exact_en:
        raw_fr = exact_fr.get(s) if s in exact_fr else exact_fr_ci.get(s.lower())
        if raw_fr is None:
            errors.append(f"Missing exact sentence: {s!r}")
            continue
        fr = str(raw_fr).strip()
        if not fr:
            errors.append(f"Empty exact translation: {s!r}")
            continue
        if any(ord(c) < 0x20 or ord(c) == 0x7F for c in fr):
            errors.append(f"Control character in exact translation: {s!r}")
        clean_exact[s] = fr

    # Preserve extra observed lines present in exact_fr shards
    clean_exact_ci = {k.lower() for k in clean_exact}
    for k, v in exact_fr.items():
        if k.lower() not in clean_exact_ci:
            fr = str(v).strip()
            if fr and not any(ord(c) < 0x20 or ord(c) == 0x7F for c in fr):
                clean_exact[k] = fr
                clean_exact_ci.add(k.lower())

    # 4. Validate templates coverage and placeholder integrity
    templates_fr_ci = {normalize_template_key(k).lower(): v for k, v in templates_fr_map.items()}
    templates_list: list[dict[str, str]] = []
    seen_out_tmpl: set[str] = set()
    for raw_en in sorted(templates_en, key=lambda s: s.lower()):
        en = normalize_template_key(raw_en)
        en_low = en.lower()
        if en_low in seen_out_tmpl:
            continue
        raw_fr = templates_fr_map.get(en)
        if raw_fr is None:
            raw_fr = templates_fr_ci.get(en_low)
        if raw_fr is None:
            errors.append(f"Missing template: {en!r}")
            continue
        fr = normalize_template_key(str(raw_fr))
        if not fr:
            errors.append(f"Empty template translation: {en!r}")
            continue
        if any(ord(c) < 0x20 or ord(c) == 0x7F for c in fr):
            errors.append(f"Control character in template translation: {en!r}")
        en_slots = {p.lower() for p in PLACEHOLDER_RE.findall(en)}
        fr_slots = {p.lower() for p in PLACEHOLDER_RE.findall(fr)}
        unknown = fr_slots - en_slots
        if unknown:
            errors.append(f"Unknown placeholder(s) {sorted(unknown)} in FR for {en!r} -> {fr!r}")
        missing = en_slots - fr_slots
        if missing:
            errors.append(f"Dropped placeholder(s) {sorted(missing)} in FR for {en!r} -> {fr!r}")
        seen_out_tmpl.add(en_low)
        templates_list.append({"en": en, "fr": fr})

    if errors:
        print(f"VALIDATION FAILED ({len(errors)} errors):")
        for e in errors[:40]:
            print("  -", e)
        raise SystemExit(1)

    output = {
        "schema": "cop-scanner-dict.v2",
        "language": "fr",
        "notes": (
            "Full French dictionary for GTA 6 1.0.2.1 Cop Scanner (Dispatch, Commentary & VCPD Helicopter). "
            "Generated by tools/build_dictionary.py from translated shards."
        ),
        "voices": {
            "0x835CDDD7": "dispatch",
            "0x0000E53A": "dispatch",
            "0x0000E537": "dispatch",
            "0x0000E536": "heli",
        },
        "exact": dict(sorted(clean_exact.items())),
        "slots": dict(sorted(vocab_fr.items())),
        "templates": templates_list,
        "phrases": {},
        "sentences": {},
    }

    OUT_PATH.write_text(json.dumps(output, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(f"SUCCESS: wrote {OUT_PATH}")
    print(f"  voices={len(output['voices'])}")
    print(f"  exact={len(output['exact'])}")
    print(f"  templates={len(output['templates'])}")
    print(f"  slot_groups={len(output['slots'])} ({sum(len(g) for g in output['slots'].values())} values)")
    print(f"  size={OUT_PATH.stat().st_size} bytes")


if __name__ == "__main__":
    main()
