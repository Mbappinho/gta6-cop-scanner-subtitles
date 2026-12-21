"""Extract all Dispatch/Commentary and VCPD Helicopter exact sentences, templates,
and vocab slots from the local RAM dumps into build/i18n/ shards.
Never commits copyrighted dumps to git.
"""

from __future__ import annotations

import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
INPUT_DIR = ROOT / "tools" / "input"
VODKA_PLUGINS = Path(r"C:\Users\kaoth\AppData\Local\VODKA\plugins")


def resolve_input_file(name: str) -> Path:
    local = INPUT_DIR / name
    if local.exists():
        return local
    return VODKA_PLUGINS / name


DEFAULT_DUMP = resolve_input_file("speech-scanner-dump.json")
DEFAULT_HELI_DUMP = resolve_input_file("speech-scanner-dump-heli.json")
DEFAULT_LOG = VODKA_PLUGINS / "cop-scanner-subtitles.log"
OUT_DIR = ROOT / "build" / "i18n"

PROPER_SLOTS = {
    "area",
    "in area",
    "street",
    "street crossing",
    "building name on street",
    "specific building",
    "specific building - enterable only",
    "specific building with address - enterable only",
    "compound location",
    "banks",
    "bridge",
    "coast guard building",
    "gas stations",
    "metro station",
    "military base",
    "gang",
    "police unit name",
    "automobile model",
    "a automobile model",
    "automobile manufacturer",
    "motorcycle manufacturer",
}

RECURSIVE_SLOTS = {
    "road vehicle class",
    "a road vehicle class",
    "driving a automobile class",
    "driving a bicycle class",
    "driving a motorcycle class",
    "driving a road vehicle class",
    "driving a special vehicle",
    "in a automobile class",
    "in a bicycle class",
    "in a motorcycle class",
    "in a road vehicle class",
    "in a special vehicle",
    "at location",
    "near location",
    "in location",
    "unit name",
}


def resolve_variant(tokens: list[str], slots_map: dict[str, str], entries_map: dict[str, str]) -> tuple[str, bool]:
    parts: list[str] = []
    has_slot = False
    for tok in tokens:
        if not tok:
            continue
        if tok.startswith("@0x"):
            h = tok[1:]
            nm = slots_map.get(h) or entries_map.get(h) or h
            if parts and parts[-1].endswith("}"):
                parts.append(" ")
            parts.append("{" + nm + "}")
            has_slot = True
        else:
            parts.append(tok)
    text = "".join(parts)
    # Collapse accidental double spaces outside punctuation
    text = re.sub(r"[ \t]{2,}", " ", text).strip()
    return text, has_slot


def is_sentence_entry(name: str) -> bool:
    return ":" in name or name == "suspect vehicle found abandoned"


def extract_from_dump(dump_path: Path) -> tuple[set[str], set[str], dict[str, list[str]]]:
    data = json.loads(dump_path.read_text(encoding="utf-8"))
    slots_map = {s["key_hash"]: s["name"] for s in data.get("slots_meta", [])}
    entries = data["entries"]
    entries_map = {e["key_hash"]: e["name"] for e in entries}

    exact_set: set[str] = set()
    tmpl_set: set[str] = set()
    vocab: dict[str, list[str]] = {}

    for e in entries:
        nm = e["name"]
        if is_sentence_entry(nm):
            for v in e["variants"]:
                s, has_slot = resolve_variant(v, slots_map, entries_map)
                if not s:
                    continue
                if has_slot:
                    tmpl_set.add(s)
                else:
                    exact_set.add(s)
        else:
            if nm in PROPER_SLOTS or nm in RECURSIVE_SLOTS:
                continue
            vals: list[str] = []
            seen: set[str] = set()
            for v in e["variants"]:
                s, has_slot = resolve_variant(v, slots_map, entries_map)
                if not s or has_slot:
                    continue
                low = s.lower()
                if low not in seen:
                    seen.add(low)
                    vals.append(s)
            if vals:
                vocab[nm] = vals

    return exact_set, tmpl_set, vocab


def main() -> None:
    if not DEFAULT_DUMP.exists():
        raise SystemExit(f"Dump not found: {DEFAULT_DUMP}")

    exact_set, tmpl_set, vocab = extract_from_dump(DEFAULT_DUMP)
    exact_list = sorted(exact_set)
    tmpl_list = sorted(tmpl_set)

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    (OUT_DIR / "vocab_en.json").write_text(
        json.dumps(dict(sorted(vocab.items())), ensure_ascii=False, indent=2) + "\n",
        encoding="utf-8",
    )

    # Split exact into 2 shards
    mid_ex = (len(exact_list) + 1) // 2
    for i, chunk in enumerate([exact_list[:mid_ex], exact_list[mid_ex:]]):
        (OUT_DIR / f"exact_en_{i}.json").write_text(
            json.dumps(chunk, ensure_ascii=False, indent=2) + "\n",
            encoding="utf-8",
        )

    # Split templates into 4 shards
    step_t = (len(tmpl_list) + 3) // 4
    for i in range(4):
        chunk = tmpl_list[i * step_t : (i + 1) * step_t]
        (OUT_DIR / f"templates_en_{i}.json").write_text(
            json.dumps(chunk, ensure_ascii=False, indent=2) + "\n",
            encoding="utf-8",
        )

    print(f"Dispatch: {len(vocab)} vocab slots ({sum(len(v) for v in vocab.values())} values)")
    print(f"Dispatch: {len(exact_list)} exact sentences (2 shards: {len(exact_list[:mid_ex])}, {len(exact_list[mid_ex:])})")
    print(f"Dispatch: {len(tmpl_list)} templates (4 shards of ~{step_t})")

    # Extract Heli-only deltas deduplicated against Dispatch
    if DEFAULT_HELI_DUMP.exists():
        h_exact, h_tmpl, h_vocab = extract_from_dump(DEFAULT_HELI_DUMP)

        exact_ci = {s.lower() for s in exact_set}
        tmpl_ci = {s.lower() for s in tmpl_set}

        heli_exact_delta = sorted(s for s in h_exact if s.lower() not in exact_ci)
        heli_tmpl_delta = sorted(s for s in h_tmpl if s.lower() not in tmpl_ci)

        heli_vocab_delta: dict[str, list[str]] = {}
        for slot, vals in sorted(h_vocab.items()):
            existing_ci = {v.lower() for v in vocab.get(slot, [])}
            new_vals = [v for v in vals if v.lower() not in existing_ci]
            if new_vals:
                heli_vocab_delta[slot] = new_vals

        (OUT_DIR / "heli_vocab_en.json").write_text(
            json.dumps(heli_vocab_delta, ensure_ascii=False, indent=2) + "\n",
            encoding="utf-8",
        )
        (OUT_DIR / "heli_exact_en.json").write_text(
            json.dumps(heli_exact_delta, ensure_ascii=False, indent=2) + "\n",
            encoding="utf-8",
        )
        mid_ht = (len(heli_tmpl_delta) + 1) // 2
        for i, chunk in enumerate([heli_tmpl_delta[:mid_ht], heli_tmpl_delta[mid_ht:]]):
            (OUT_DIR / f"heli_templates_en_{i}.json").write_text(
                json.dumps(chunk, ensure_ascii=False, indent=2) + "\n",
                encoding="utf-8",
            )

        print(
            f"Heli total: {len(h_vocab)} vocab slots, {len(h_exact)} exact, {len(h_tmpl)} templates"
        )
        print(
            f"Heli delta: {len(heli_vocab_delta)} vocab slots ({sum(len(v) for v in heli_vocab_delta.values())} values), "
            f"{len(heli_exact_delta)} exact, {len(heli_tmpl_delta)} templates "
            f"(2 shards: {len(heli_tmpl_delta[:mid_ht])}, {len(heli_tmpl_delta[mid_ht:])})"
        )
    else:
        print(f"WARN: Heli dump not found at {DEFAULT_HELI_DUMP}")

    # Extract live EN lines from log for end-to-end verification (Dispatch + Heli)
    live_dispatch: list[str] = []
    live_all: list[str] = []
    if DEFAULT_LOG.exists():
        txt = DEFAULT_LOG.read_text(encoding="utf-8", errors="ignore")
        for m in re.finditer(r'CTX ctx=0x[0-9A-F]+ sound=0x[0-9A-F]+ str="([^"]+)" table_cap=(\d+)', txt):
            line, cap = m.group(1), int(m.group(2))
            if line not in live_all:
                live_all.append(line)
            if cap == 1024 and line not in live_dispatch:
                live_dispatch.append(line)
    (OUT_DIR / "live_dispatch_samples.json").write_text(
        json.dumps(live_dispatch, ensure_ascii=False, indent=2) + "\n",
        encoding="utf-8",
    )
    (OUT_DIR / "live_samples.json").write_text(
        json.dumps(live_all, ensure_ascii=False, indent=2) + "\n",
        encoding="utf-8",
    )
    print(f"Wrote {len(live_dispatch)} live Dispatch samples, {len(live_all)} total live samples")


if __name__ == "__main__":
    main()
