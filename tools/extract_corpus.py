"""Extract all Dispatch/Commentary exact sentences, templates, and vocab slots
from the local RAM dump (speech-scanner-dump.json) into build/i18n/ shards.
Never commits copyrighted dumps to git.
"""

from __future__ import annotations

import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_DUMP = Path(r"C:\Users\kaoth\AppData\Local\VODKA\plugins\speech-scanner-dump.json")
DEFAULT_LOG = Path(r"C:\Users\kaoth\AppData\Local\VODKA\plugins\cop-scanner-subtitles.log")
OUT_DIR = ROOT / "build" / "i18n"

PROPER_SLOTS = {
    "area",
    "in area",
    "street",
    "street crossing",
    "building name on street",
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


def main() -> None:
    if not DEFAULT_DUMP.exists():
        raise SystemExit(f"Dump not found: {DEFAULT_DUMP}")

    data = json.loads(DEFAULT_DUMP.read_text(encoding="utf-8"))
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

    # Extract live EN lines from log for end-to-end verification
    live_lines: list[str] = []
    if DEFAULT_LOG.exists():
        txt = DEFAULT_LOG.read_text(encoding="utf-8", errors="ignore")
        for m in re.finditer(r'CTX ctx=0x[0-9A-F]+ sound=0x[0-9A-F]+ str="([^"]+)" table_cap=(\d+)', txt):
            line, cap = m.group(1), int(m.group(2))
            if cap == 1024 and line not in live_lines:
                live_lines.append(line)
    (OUT_DIR / "live_dispatch_samples.json").write_text(
        json.dumps(live_lines, ensure_ascii=False, indent=2) + "\n",
        encoding="utf-8",
    )

    print(f"Wrote {len(vocab)} vocab slots ({sum(len(v) for v in vocab.values())} values)")
    print(f"Wrote {len(exact_list)} exact sentences (2 shards: {len(exact_list[:mid_ex])}, {len(exact_list[mid_ex:])})")
    print(f"Wrote {len(tmpl_list)} templates (4 shards of ~{step_t})")
    print(f"Wrote {len(live_lines)} live Dispatch samples")


if __name__ == "__main__":
    main()
