#!/usr/bin/env python3
"""Scores Step 13 key/time signature recognition and musical context against
tests/data/step13/signature_reference.json.

Usage:
  tools/evaluate_signatures.py --cli build/default/tools/navasync-cli --out DIR
  tools/evaluate_signatures.py --out DIR --no-run        # score existing output
  options: --reference FILE, --json FILE (write the metrics)

Matching (defined before any number was computed):
* A graphical key signature is a recognised occurrence with at least one
  member or cancellation natural. Implicit zero keys (no glyph) are not
  detections, and an inherited key is never a detection.
* Every reference occurrence in this dataset stands at a staff start. A
  recognised occurrence is "at the start" when its left edge is at most
  15 interlines right of the staff's left end. Per staff, the first
  recognised start occurrence matches the reference one (TP); every other
  recognised occurrence is a false positive (FP); an unmatched reference
  occurrence is a false negative (FN).
* Classification: key = same number of fifths; time = same numerator,
  denominator and display type (numeric/common/cut). Unknown readings are
  detected but misclassified. Ambiguous matches are counted separately.
* Context: every measure context of the page's musical_context.json is
  compared with the page's reference key (fifths) and meter. Inherited
  values count like any other value.
* A page whose staff count differs from the reference is scored with all
  reference occurrences missed, all recognised ones false, and no context.
"""

import argparse
import json
import os
import subprocess
import sys
from collections import Counter

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
START_INTERLINES = 15.0


def load(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def staff_no(staff_id):
    return int(staff_id.split("_")[-1])


def page_dir(out, score, page):
    return os.path.join(out, score, f"page-{page:03d}")


def staff_starts(pdir):
    geo = load(os.path.join(pdir, "staff_geometry.json"))["staff_detection"]
    return {s["index"] + 1: (s["bounds"]["x"], s["geometry"]["interline"]) for s in geo["staves"]}, geo["staff_count"]


def ratio(a, b):
    return None if b == 0 else a / b


def prf(tp, fp, fn):
    p, r = ratio(tp, tp + fp), ratio(tp, tp + fn)
    f1 = None if p is None or r is None or p + r == 0 else 2 * p * r / (p + r)
    return p, r, f1


def score_page(pdir, ref, totals, rows, label):
    starts, count = staff_starts(pdir)
    rec = os.path.join(pdir, "recognition")
    keys = load(os.path.join(rec, "recognized_key_signatures.json"))["signatures"]
    times = load(os.path.join(rec, "recognized_time_signatures.json"))["signatures"]
    graphical_keys = [k for k in keys if k["members"] or k["cancelled"]]
    exp_keys = {s: ref["key"]["all"] for s in range(1, ref["staves"] + 1) if ref["key"]["all"] != 0}
    exp_times = {t["staff"]: t["value"] for t in ref["time"]}

    if count != ref["staves"]:
        totals["key"]["fn"] += len(exp_keys)
        totals["key"]["fp"] += len(graphical_keys)
        totals["time"]["fn"] += len(exp_times)
        totals["time"]["fp"] += len(times)
        totals["pages_staff_mismatch"] += 1
        rows.append(f"{label}: staff detection found {count} staves, reference {ref['staves']}: not matched")
        return

    def match(kind, recognised, expected, value_of, x_of):
        t = totals[kind]
        used = set()
        for occ in sorted(recognised, key=x_of):
            s = staff_no(occ["staff_id"])
            left, d = starts.get(s, (0, 1))
            at_start = x_of(occ) - left <= START_INTERLINES * d
            if at_start and s in expected and s not in used:
                used.add(s)
                t["tp"] += 1
                if value_of(occ) == expected[s]:
                    t["correct"] += 1
                else:
                    t["wrong"].append(f"{label} staff {s}: expected {expected[s]}, got {value_of(occ)} ({occ['status']})")
                if occ["status"] == "ambiguous":
                    t["ambiguous"] += 1
            else:
                t["fp"] += 1
                t["false"].append(f"{label} staff {s} x {x_of(occ):.0f}: {value_of(occ)} ({occ['status']}, {occ['role']})")
        for s in expected:
            if s not in used:
                t["fn"] += 1
                t["missed"].append(f"{label} staff {s}: {expected[s]}")

    match("key", graphical_keys, exp_keys, lambda k: k["fifths"], lambda k: k["x_left"])
    match("time", times,
          {s: list(v) for s, v in exp_times.items()},
          lambda t: [t["time_signature"]["numerator"], t["time_signature"]["denominator"],
                     t["time_signature"]["display_type"]],
          lambda t: t["x"])

    ctx = load(os.path.join(rec, "musical_context.json"))["contexts"]
    meter = ref["meter"]["all"]
    c = totals["context"]
    for item in ctx:
        c["n"] += 1
        k = item.get("key_signature") or {}
        if k.get("fifths") == ref["key"]["all"]:
            c["key"] += 1
        ts = item.get("time_signature") or {}
        if [ts.get("numerator"), ts.get("denominator")] == meter[:2]:
            c["time"] += 1
        c["status"][item.get("context_status")] += 1


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--reference", default=os.path.join(ROOT, "tests/data/step13/signature_reference.json"))
    ap.add_argument("--cli", default=os.path.join(ROOT, "build/default/tools/navasync-cli"))
    ap.add_argument("--out", required=True)
    ap.add_argument("--no-run", action="store_true")
    ap.add_argument("--json")
    a = ap.parse_args()

    ref = load(a.reference)
    totals = {k: {"tp": 0, "fp": 0, "fn": 0, "correct": 0, "ambiguous": 0, "wrong": [], "false": [], "missed": []}
              for k in ("key", "time")}
    totals["context"] = {"n": 0, "key": 0, "time": 0, "status": Counter()}
    totals["pages_staff_mismatch"] = 0
    rows, pages, excluded, staves = [], 0, [], 0
    for sc in ref["scores"]:
        out = os.path.join(a.out, sc["id"])
        if not a.no_run:
            subprocess.run([a.cli, os.path.join(ROOT, sc["input"]), "--output", out, "--log-level", "error"],
                           check=True, stdout=subprocess.DEVNULL)
        for pg in sc["pages"]:
            label = f"{sc['id']} p{pg['page']}"
            if "excluded" in pg:
                excluded.append(f"{label}: {pg['excluded']}")
                continue
            pages += 1
            staves += pg["staves"]
            score_page(page_dir(a.out, sc["id"], pg["page"]), pg, totals, rows, label)

    result = {"scores": len(ref["scores"]), "pages": pages, "staves": staves, "excluded": excluded}
    print(f"Dataset: {len(ref['scores'])} inputs, {pages} scored pages, {staves} staves; excluded: {len(excluded)}")
    for e in excluded:
        print("  excluded", e)
    for r in rows:
        print(" ", r)
    for kind in ("key", "time"):
        t = totals[kind]
        p, r, f1 = prf(t["tp"], t["fp"], t["fn"])
        acc = ratio(t["correct"], t["tp"])
        fmt = lambda v: "n/a" if v is None else f"{v:.3f}"
        print(f"{kind}: expected {t['tp'] + t['fn']}, TP {t['tp']}, FP {t['fp']}, FN {t['fn']}, ambiguous {t['ambiguous']}; "
              f"precision {fmt(p)} recall {fmt(r)} F1 {fmt(f1)}; classification {t['correct']}/{t['tp']} ({fmt(acc)})")
        for title, items in (("wrong", t["wrong"]), ("false", t["false"]), ("missed", t["missed"])):
            for i in items:
                print(f"    {title}: {i}")
        result[kind] = {k: v for k, v in t.items()} | {"expected": t["tp"] + t["fn"], "precision": p, "recall": r,
                                                         "f1": f1, "classification_accuracy": acc}
    c = totals["context"]
    print(f"context: {c['n']} measure contexts; key correct {c['key']} ({ratio(c['key'], c['n']) or 0:.3f}), "
          f"meter correct {c['time']} ({ratio(c['time'], c['n']) or 0:.3f}); status {dict(c['status'])}")
    result["context"] = {"contexts": c["n"], "key_correct": c["key"], "meter_correct": c["time"],
                         "key_accuracy": ratio(c["key"], c["n"]), "meter_accuracy": ratio(c["time"], c["n"]),
                         "status": dict(c["status"])}
    result["pages_staff_mismatch"] = totals["pages_staff_mismatch"]
    if a.json:
        with open(a.json, "w", encoding="utf-8") as f:
            json.dump(result, f, indent=2)
    return 0


if __name__ == "__main__":
    sys.exit(main())
