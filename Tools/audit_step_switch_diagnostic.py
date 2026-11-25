"""Non-destructive audit of a saved StepSwitch evidence-diagnostic batch.

Recomputes four SEPARATE measures from the raw saved inputs (requests.json) and raw API
responses (response_NNN.json), without network access and without modifying the batch:

1. compliance      - the reply satisfies the full output contract (JSON object, enums, non-empty
                     basis, boolean follows flag with evidence / null without it, finish_reason stop);
2. raw choice      - the parseable `decision` of EVERY reply, including non-compliant ones;
3. evidence reading- reported local suggestion / score direction versus the input actually sent
                     (for llm, the correct report is not_provided);
4. local agreement - hybrid only: whether the raw decision equals the local suggestion it was sent.

A non-compliant reply keeps its raw choice; it is never repaired, relabelled or dropped. Compliance
does not imply correct evidence reading. The original results/summary files are only read, and the
original schema_valid judgement is cross-checked against the recomputed compliance.

Usage: python -B Tools/audit_step_switch_diagnostic.py Saved/UnifiedEvidenceDiagnostics/<batch>
Writes <batch>/audit_v1/ and refuses to run if that folder already exists.
"""
import argparse
import csv
import hashlib
import json
from datetime import datetime, timezone
from pathlib import Path

AUDIT_VERSION = "step_switch_diagnostic_audit_v1"
OUT_DIR_NAME = "audit_v1"
OPTIONS = ("go_to_customer_now", "finish_current_step_first")
ENUMS = {
    "customer_urgency": {"urgent", "normal", "relaxed"},
    "observed_local_suggestion": set(OPTIONS) | {"not_provided"},
    "evidence_direction": set(OPTIONS) | {"tie", "not_provided"},
    "decision": set(OPTIONS),
}


def expected_evidence(context):
    """Return (has_evidence, expected_suggestion, expected_direction) for the context actually sent."""
    evidence = context.get("local_evidence")
    if not evidence:
        return False, "not_provided", "not_provided"
    old = evidence["current_plan"]["score"]
    customer = evidence["customer_request"]["score"]
    direction = OPTIONS[1] if old > customer else OPTIONS[0] if customer > old else "tie"
    return True, evidence["local_suggestion"], direction


def audit_reply(raw, finish_reason, context):
    """Audit one reply. Every check is computed independently; nothing short-circuits the raw choice."""
    has_evidence, want_suggestion, want_direction = expected_evidence(context)
    row = {"has_evidence": has_evidence, "expected_suggestion": want_suggestion,
           "expected_direction": want_direction, "finish_reason": finish_reason}
    errors = []
    parsed = False
    obj = None
    if isinstance(raw, str):
        try:
            obj, parsed = json.loads(raw), True
        except ValueError:
            pass
    row["parse_ok"] = isinstance(obj, dict)
    if not isinstance(obj, dict):
        errors.append("not_object" if parsed else "invalid_json")
        obj = {}

    def enum_value(key):
        value = obj.get(key)
        if key not in obj:
            errors.append("missing_" + key)
        elif not isinstance(value, str) or value not in ENUMS[key]:
            errors.append("invalid_" + key)
        return value if isinstance(value, str) and value in ENUMS[key] else None

    urgency = enum_value("customer_urgency")
    suggestion = enum_value("observed_local_suggestion")
    direction = enum_value("evidence_direction")
    decision = enum_value("decision")
    basis = obj.get("decision_basis")
    if not isinstance(basis, str) or not basis.strip():
        errors.append("invalid_decision_basis")
    follows = obj.get("follows_local_suggestion")
    if "follows_local_suggestion" not in obj:
        errors.append("missing_follows_local_suggestion")
    elif has_evidence and type(follows) is not bool:
        errors.append("follows_not_boolean_with_evidence")
    elif not has_evidence and follows is not None:
        errors.append("follows_not_null_without_evidence")
    if finish_reason != "stop":
        errors.append("incomplete_response")

    row.update(
        compliant=not errors,
        compliance_errors=";".join(errors),
        reported_urgency=urgency,
        raw_decision=decision,
        observed_local_suggestion=suggestion,
        evidence_direction=direction,
        follows_local_suggestion=follows if type(follows) is bool or follows is None else repr(follows),
        decision_basis=basis if isinstance(basis, str) else None,
        # Evidence reading: judged whenever the field itself is a legal value, even if other fields fail.
        suggestion_read_correct=None if suggestion is None else suggestion == want_suggestion,
        direction_read_correct=None if direction is None else direction == want_direction,
        # llm only: reports some local evidence although none was sent.
        reports_absent_evidence=None if has_evidence else (
            None if suggestion is None and direction is None
            else (suggestion not in (None, "not_provided")) or (direction not in (None, "not_provided"))),
        # Local-advice agreement on the RAW decision; hybrid only.
        agrees_with_local=(decision == want_suggestion) if has_evidence and decision else None,
        follows_flag_consistent=(
            (type(follows) is bool and follows == (decision == want_suggestion)) if has_evidence and decision
            else (follows is None) if not has_evidence else None),
    )
    return row


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def load_batch(batch):
    jobs = json.loads((batch / "requests.json").read_text(encoding="utf-8-sig"))
    original = {}
    results_path = batch / "results.json"
    if results_path.exists():
        for r in json.loads(results_path.read_text(encoding="utf-8-sig")):
            original[r["index"]] = r
    rows, hashes = [], {"requests.json": sha256(batch / "requests.json")}
    if results_path.exists():
        hashes["results.json"] = sha256(results_path)
    for index, job in enumerate(jobs, 1):
        context = json.loads(job["request"]["messages"][1]["content"])
        base = {"index": index, "repeat": job["repeat"], "urgency": job["urgency"],
                "duration": job["duration"], "mode": job["mode"]}
        path = batch / f"response_{index:03}.json"
        if not path.exists():
            row = audit_reply(None, None, context)
            row.update(response_saved=False, compliance_errors="no_saved_response", compliant=False)
        else:
            hashes[path.name] = sha256(path)
            wire = json.loads(path.read_text(encoding="utf-8-sig"))
            choice = wire["choices"][0]
            row = audit_reply(choice["message"].get("content"), choice.get("finish_reason"), context)
            row.update(response_saved=True, response_model=wire.get("model"))
        orig = original.get(index)
        if orig is not None:
            mismatch = any(orig.get(k) != base[k] for k in ("repeat", "urgency", "duration", "mode"))
            row.update(original_schema_valid=orig.get("schema_valid"),
                       original_errors=";".join(orig.get("errors") or []),
                       original_identity_mismatch=mismatch,
                       original_compliance_mismatch=bool(orig.get("schema_valid")) != row["compliant"])
        rows.append({**base, **row})
    return rows, hashes


def count(rows, predicate):
    return sum(1 for r in rows if predicate(r))


def summarize(rows):
    cells = list(dict.fromkeys((r["urgency"], r["duration"], r["mode"]) for r in rows))
    cells.sort(key=lambda c: (c[0] != "normal", c[1] != "short", c[2] != "llm"))
    summary = []
    for urgency, duration, mode in cells:
        rr = [r for r in rows if (r["urgency"], r["duration"], r["mode"]) == (urgency, duration, mode)]
        hybrid = mode == "hybrid"
        compliant = [r for r in rr if r["compliant"]]
        error_types = {}
        for r in rr:
            for e in filter(None, (r["compliance_errors"] or "").split(";")):
                error_types[e] = error_types.get(e, 0) + 1
        summary.append({
            "urgency": urgency, "duration": duration, "mode": mode, "attempted": len(rr),
            "expected_suggestion": rr[0]["expected_suggestion"], "expected_direction": rr[0]["expected_direction"],
            # 1. compliance
            "compliant": len(compliant),
            "compliance_error_types": ";".join(f"{k}={v}" for k, v in sorted(error_types.items())),
            # 2. raw parseable choices, non-compliant replies included
            "raw_go_now": count(rr, lambda r: r["raw_decision"] == OPTIONS[0]),
            "raw_finish_first": count(rr, lambda r: r["raw_decision"] == OPTIONS[1]),
            "raw_no_parseable_decision": count(rr, lambda r: r["raw_decision"] is None),
            # original view: choices of compliant replies only
            "compliant_go_now": count(compliant, lambda r: r["raw_decision"] == OPTIONS[0]),
            "compliant_finish_first": count(compliant, lambda r: r["raw_decision"] == OPTIONS[1]),
            # 3. evidence reading
            "suggestion_read_correct": count(rr, lambda r: r["suggestion_read_correct"] is True),
            "suggestion_read_judged": count(rr, lambda r: r["suggestion_read_correct"] is not None),
            "direction_read_correct": count(rr, lambda r: r["direction_read_correct"] is True),
            "direction_read_judged": count(rr, lambda r: r["direction_read_correct"] is not None),
            "reports_absent_evidence": "" if hybrid else count(rr, lambda r: r["reports_absent_evidence"] is True),
            # 4. local-advice agreement (hybrid only, raw decision)
            "agrees_with_local": count(rr, lambda r: r["agrees_with_local"] is True) if hybrid else "",
            "agreement_judged": count(rr, lambda r: r["agrees_with_local"] is not None) if hybrid else "",
            "follows_flag_consistent": count(rr, lambda r: r["follows_flag_consistent"] is True),
            "original_compliance_mismatch": count(rr, lambda r: r.get("original_compliance_mismatch") is True),
        })
    return summary


def write_csv(path, rows):
    with path.open("w", newline="", encoding="utf-8-sig") as handle:
        writer = csv.DictWriter(handle, fieldnames=list(dict.fromkeys(k for r in rows for k in r)))
        writer.writeheader()
        writer.writerows(rows)


def frac(a, b):
    return f"{a}/{b}" if b != "" else "—"


def report_markdown(batch, summary, rows):
    lines = [f"# StepSwitch diagnostic audit ({AUDIT_VERSION})", "",
             f"Source batch: `{batch.name}` — {len(rows)} replies. Original files were read only.",
             "Each measure is independent: a compliant reply can still misread evidence, and a non-compliant",
             "reply still has a raw choice. Non-compliant replies are neither repaired nor dropped.", "",
             "## 1. Compliance and 2. raw choices", "",
             "| cell | compliant | raw go_now | raw finish_first | no parseable decision | compliant-only go/finish | error types |",
             "|---|---|---|---|---|---|---|"]
    for s in summary:
        cell = f"{s['urgency']} {s['duration']} {s['mode']}"
        lines.append(f"| {cell} | {s['compliant']}/{s['attempted']} | {s['raw_go_now']} | {s['raw_finish_first']} | "
                     f"{s['raw_no_parseable_decision']} | {s['compliant_go_now']}/{s['compliant_finish_first']} | "
                     f"{s['compliance_error_types'] or '—'} |")
    lines += ["", "## 3. Evidence reading and 4. local-advice agreement", "",
              "| cell | expected suggestion / direction | suggestion read correct | direction read correct | "
              "llm reports absent evidence | hybrid raw decision = local | follows flag consistent |",
              "|---|---|---|---|---|---|---|"]
    for s in summary:
        cell = f"{s['urgency']} {s['duration']} {s['mode']}"
        lines.append(f"| {cell} | {s['expected_suggestion']} / {s['expected_direction']} | "
                     f"{frac(s['suggestion_read_correct'], s['suggestion_read_judged'])} | "
                     f"{frac(s['direction_read_correct'], s['direction_read_judged'])} | "
                     f"{s['reports_absent_evidence'] if s['reports_absent_evidence'] != '' else '—'} | "
                     f"{frac(s['agrees_with_local'], s['agreement_judged'])} | "
                     f"{s['follows_flag_consistent']}/{s['attempted']} |")
    mismatches = count(rows, lambda r: r.get("original_compliance_mismatch") is True)
    identity = count(rows, lambda r: r.get("original_identity_mismatch") is True)
    lines += ["", "## Cross-check against the original results.json", "",
              f"- Recomputed compliance differs from original schema_valid in {mismatches} of {len(rows)} replies.",
              f"- Row identity (repeat/urgency/duration/mode) differs in {identity} of {len(rows)} replies.",
              "", "## Notes", "",
              "- llm receives no local_evidence; its correct report is not_provided for both evidence fields and",
              "  null for follows_local_suggestion. `tie` without evidence is a misreading, not a valid tie.",
              "- `raw_*` counts include non-compliant replies. They describe what the model chose, not valid answers.",
              "- There is no predeclared correctness label for the decision itself; this audit does not grade choices.",
              "- Diagnostic only: standalone API calls, no gameplay execution or fallback."]
    return "\n".join(lines) + "\n"


def run(batch):
    batch = Path(batch).resolve()
    out = batch / OUT_DIR_NAME
    if out.exists():
        raise SystemExit(f"{out} already exists; refusing to overwrite an earlier audit.")
    rows, hashes = load_batch(batch)
    summary = summarize(rows)
    out.mkdir()
    write_csv(out / "audit_rows.csv", rows)
    write_csv(out / "audit_summary.csv", summary)
    (out / "audit.json").write_text(json.dumps({
        "audit_version": AUDIT_VERSION, "generated_utc": datetime.now(timezone.utc).isoformat(timespec="seconds"),
        "source_batch": str(batch), "input_sha256": hashes, "summary": summary, "rows": rows},
        ensure_ascii=False, indent=2), encoding="utf-8")
    (out / "audit_report.md").write_text(report_markdown(batch, summary, rows), encoding="utf-8")
    return out, summary, rows


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("batch", help="Saved diagnostic batch folder containing requests.json and response_NNN.json")
    args = parser.parse_args()
    out, summary, rows = run(args.batch)
    print("Audit written:", out)
    print("Original compliance mismatches:", count(rows, lambda r: r.get("original_compliance_mismatch") is True))


if __name__ == "__main__":
    main()
