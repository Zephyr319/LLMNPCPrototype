"""Frozen 2 urgency x 2 evidence x 2 mode diagnostic. No UE execution; preview by default."""
import argparse
import csv
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import random
import urllib.error
import urllib.request
import uuid

from diagnose_step_switch_evidence import ROOT, ENDPOINT, DIAGNOSTIC_PROMPT_VERSIONS, diagnostic_system, assess, select_request

SHORT = ROOT / "Saved/StepSwitchChecks/20261117_040030_live"
LONG = ROOT / "Saved/StepSwitchChecks/20261117_053010_live"
VERSION = "unified_step_switch_diagnostic_v1"
UTTERANCES = {"normal": "请帮我整理一下吧台。", "urgent": "我很赶时间，请赶快帮我整理吧台。"}


def clone(value):
    return json.loads(json.dumps(value))


def fixtures():
    short_path, short = select_request(SHORT, 0, True)
    long_path, long = select_request(LONG, 0)
    assert short["model"] == long["model"], "Source models differ"
    template = json.loads(long["context_json"])
    short_input = json.loads(short["context_json"])
    shared = clone(template)
    shared.pop("local_evidence")
    short_shared = clone(short_input)
    short_shared.pop("local_evidence")
    assert short_shared == shared, "Historical shared task facts differ; review before sending"
    # Same complete v6 evidence schema for both conditions; replace only recorded state-dependent fields.
    fields = ("current_plan", "customer_request", "local_suggestion", "current_step_progress_hint")
    packs = {"long": clone(template["local_evidence"]), "short": clone(template["local_evidence"])}
    for field in fields:
        packs["short"][field] = clone(short_input["local_evidence"][field])
    packs["short"]["suggestion_explanation"] = (
        "The local aggregate score favors finishing the current step before responding to the customer. "
        "If Sumiha instead goes to the customer now, the current step remains unfinished and is suspended with the old plan for later resumption.")
    variable_fields = set(fields) | {"suggestion_explanation"}
    assert {k: v for k, v in packs["short"].items() if k not in variable_fields} == {k: v for k, v in packs["long"].items() if k not in variable_fields}
    assert packs["short"]["local_suggestion"] == "finish_current_step_first"
    assert packs["long"]["local_suggestion"] == "go_to_customer_now"
    contexts = {}
    for urgency, utterance in UTTERANCES.items():
        for duration in ("short", "long"):
            for mode in ("llm", "hybrid"):
                context = clone(shared)
                context["customer_utterance"] = utterance
                if mode == "hybrid":
                    context["local_evidence"] = clone(packs[duration])
                contexts[(urgency, duration, mode)] = context
    for urgency in UTTERANCES:
        assert contexts[(urgency, "short", "llm")] == contexts[(urgency, "long", "llm")]
        for duration in ("short", "long"):
            stripped = clone(contexts[(urgency, duration, "hybrid")])
            stripped.pop("local_evidence")
            assert stripped == contexts[(urgency, duration, "llm")]
    for duration in ("short", "long"):
        for mode in ("llm", "hybrid"):
            a = clone(contexts[("normal", duration, mode)])
            b = clone(contexts[("urgent", duration, mode)])
            a.pop("customer_utterance"); b.pop("customer_utterance")
            assert a == b, "Urgency must change only the utterance"
    sources = [{"path": str(path), "sha256": hashlib.sha256(path.read_bytes()).hexdigest()} for path in (short_path, long_path)]
    return contexts, short["model"], sources


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rounds", type=int, default=5, help="repetitions per cell: 8 cells x rounds")
    parser.add_argument("--live", action="store_true")
    parser.add_argument("--diagnostic", choices=sorted(DIAGNOSTIC_PROMPT_VERSIONS), default="v2",
                        help="diagnostic system prompt version; v1 reproduces batches up to 20261117_045754Z_fe95e7ab")
    args = parser.parse_args()
    if not 1 <= args.rounds <= 20:
        parser.error("rounds must be 1..20")
    contexts, model, sources = fixtures()  # All input boundary assertions happen before network calls.
    system_text = diagnostic_system(args.diagnostic)
    body_base = {"model": model, "temperature": .2, "max_tokens": 400, "stream": False, "response_format": {"type": "json_object"}}
    jobs = []
    for repeat in range(1, args.rounds + 1):
        for cell, context in contexts.items():
            body = dict(body_base, messages=[{"role": "system", "content": system_text},
                        {"role": "user", "content": json.dumps(context, ensure_ascii=False, separators=(",", ":"))}])
            jobs.append({"repeat": repeat, "urgency": cell[0], "duration": cell[1], "mode": cell[2], "request": body})
    random.Random(1729).shuffle(jobs)
    key = os.environ.get("OPENAI_API_KEY", "").strip()
    if args.live and not key:
        parser.error("OPENAI_API_KEY is not set; zero requests sent")
    out = ROOT / "Saved/UnifiedEvidenceDiagnostics" / (datetime.now(timezone.utc).strftime("%Y%m%d_%H%M%SZ") + "_" + uuid.uuid4().hex[:8])
    out.mkdir(parents=True)
    def save(name, value):
        (out / name).write_text(json.dumps(value, ensure_ascii=False, indent=2), encoding="utf-8")
    save("manifest.json", {"version": VERSION, "sources": sources, "live": args.live, "planned_requests": len(jobs),
        "seed": 1729, "input_checks": "passed",
        # Batches without diagnostic_prompt_version were all produced with v1.
        "system": "fixed evidence diagnostic " + args.diagnostic,
        "diagnostic_prompt_version": DIAGNOSTIC_PROMPT_VERSIONS[args.diagnostic],
        "system_sha256": hashlib.sha256(system_text.encode("utf-8")).hexdigest(),
        "system_change_from_v1": "none" if args.diagnostic == "v1" else
            "appended one paragraph defining not_provided/not_provided/null when no local_evidence; shared by llm and hybrid",
        "limitations": ["Synthetic standardized contexts, no gameplay execution", "short/long evidence includes recorded customer-score decay differences",
                        "llm short/long are identical-input repetitions", "historical source short animation vs long wait; not a time-only causal claim"]})
    save("requests.json", jobs)
    print("Output:", out, flush=True)
    print("Input checks passed.", len(jobs), "requests planned.", flush=True)
    if not args.live:
        print("PREVIEW ONLY: zero requests. Add --live to send.")
        return
    rows = []
    for index, job in enumerate(jobs, 1):
        row = {k: job[k] for k in ("repeat", "urgency", "duration", "mode")}
        row["index"] = index
        req = urllib.request.Request(ENDPOINT, data=json.dumps(job["request"]).encode(),
                    headers={"Authorization": "Bearer " + key, "Content-Type": "application/json"})
        stop = False
        try:
            with urllib.request.urlopen(req, timeout=60) as response:
                wire = json.loads(response.read().decode())
            save(f"response_{index:03}.json", wire)
            choice = wire["choices"][0]
            raw = choice["message"].get("content")
            result = assess(raw, contexts[(job["urgency"], job["duration"], job["mode"])])
            if choice.get("finish_reason") != "stop":
                result["schema_valid"] = False
                result["errors"].append("incomplete_response")
            row.update({k: v for k, v in result.items() if k != "answer"})
            row.update(result.get("answer", {}))
            row.update(raw_reply=raw, response_model=wire.get("model"), usage=wire.get("usage"), finish_reason=choice.get("finish_reason"))
        except urllib.error.HTTPError as error:
            row.update(schema_valid=False, errors=["http_" + str(error.code)])
            stop = True
        except (OSError, ValueError, KeyError, IndexError, TypeError) as error:
            row.update(schema_valid=False, errors=[type(error).__name__])
        rows.append(row)
        save("results.json", rows)
        with (out / "results.csv").open("w", newline="", encoding="utf-8-sig") as handle:
            writer = csv.DictWriter(handle, fieldnames=list(dict.fromkeys(k for r in rows for k in r)))
            writer.writeheader(); writer.writerows(rows)
        summary = []
        for urgency, duration, mode in contexts:
            rr = [r for r in rows if (r["urgency"], r["duration"], r["mode"]) == (urgency, duration, mode)]
            valid = [r for r in rr if r.get("schema_valid")]
            summary.append({"urgency": urgency, "duration": duration, "mode": mode, "attempted": len(rr), "valid": len(valid),
                "go_now": sum(r.get("decision") == "go_to_customer_now" for r in valid),
                "finish_first": sum(r.get("decision") == "finish_current_step_first" for r in valid)})
        save("summary.json", summary)
        with (out / "summary.csv").open("w", newline="", encoding="utf-8-sig") as handle:
            writer = csv.DictWriter(handle, fieldnames=list(summary[0])); writer.writeheader(); writer.writerows(summary)
        print(index, "/", len(jobs), job["urgency"], job["duration"], job["mode"], row.get("decision", "ERROR"), flush=True)
        if stop:
            print("HTTP failure; stopped without retry. Partial results preserved.")
            break
    print("Saved:", out, flush=True)


if __name__ == "__main__":
    main()
