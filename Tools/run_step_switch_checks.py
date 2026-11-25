"""Isolated UE action checks. Synthetic/local decisions only; never sends model requests.

Default: legacy mechanics cases (Cafe.StepSwitch.Test).
--arbitration: offline Cafe.StepSwitch.Arbitrate cases (local reference + injected replies). Any llm/hybrid case
without inject= is refused, and OPENAI_API_KEY is removed from the child environment. Default prompt is v3;
cases containing prompt=v2 / prompt=v1 reproduce the frozen v2 / v1 prompt+context pairs.
--live ROUNDS ["remaining kind utterance [prompt=v2|v1]"]: real requests (see main).
--replay DIR [v1|v2|v3]: re-check an existing *_arb_offline run from its saved logs; launches nothing.
"""
from pathlib import Path
import csv
import json
import math
import os
import re
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
EDITOR = Path(r"F:\UE_5.7\Engine\Binaries\Win64\UnrealEditor.exe")
DEFAULT_CASES = [
    "local_score 1 2 wait",
    "local_score 6 2 wait",
    "local_score 3 2 animation",
    "local_score 6 2 water",
    "local_score 1 6 wait",
    "yield_now 1 2 wait",
]
ARB_CASES = [
    "local 1 wait normal",
    "llm 1 wait urgent inject=yield",
    "hybrid 6 water relaxed inject=finish",
    "hybrid 1 animation normal inject=missing_field",
    "llm 6 wait normal inject=wrong_type",
    "hybrid 6 wait normal inject=invalid_enum",
    "llm 1 wait normal inject=empty_reason",
    "llm 1 wait normal inject=bad_json",
    "hybrid 6 water normal inject=network_error",
    "llm 1 wait normal inject=timeout",
    "llm 6 wait normal inject=wrong_id",
    "hybrid 1 wait normal inject=duplicate",
    "llm 3 wait later inject=late_after_abort",
    "hybrid 1 wait normal last inject=finish",
    # v2/v3: a frozen-v1 label must be an invalid enum and fall back.
    "hybrid 1 wait normal inject=v1_label",
    "llm 6 wait normal inject=v1_label",
    # v3 hint at the 3 s zero point of G(t) (pause fires at the first sample <= 3.0 s, so G >= 0).
    "hybrid 3 animation relaxed inject=finish",
    # v2 regression: frozen v2 prompt/context, byte-identical v2 shared context (CRC), no v3 hint.
    "hybrid 1 animation normal inject=finish prompt=v2",
    "llm 6 animation urgent inject=yield prompt=v2",
    # v1 regression: labels, fallback and byte-identical v1 shared context (CRC) still reproduce.
    "llm 1 wait urgent inject=yield prompt=v1",
    "llm 6 wait normal inject=invalid_enum prompt=v1",
]
LABELS = {1: {"yield_now": "yield_now", "finish_step_then_yield": "finish_step_then_yield"},
          2: {"yield_now": "go_to_customer_now", "finish_step_then_yield": "finish_current_step_first"}}
LABELS[3] = LABELS[2]  # v3 keeps the v2 option ids
# Shared-context CRCs observed for two-step check_supplies runs (independent of remaining time and of wait/animation).
# v3 keeps the v2 shared facts byte-identical, so v2 and v3 share one table.
SHARED_CRC = {1: {"normal": "7f627751", "urgent": "e6fb3b78"},
              2: {"urgent": "484eee4e", "normal": "4c1b10c8", "relaxed": "51a3a7de"}}
SHARED_CRC[3] = SHARED_CRC[2]
HINTS = {"close": "the current step is close to completion", "much": "the current step still has a fair amount of work left",
         "neutral": "the current step is neither close to completion nor far from it"}
FALLBACK_PREFIX = {
    "missing_field": "invalid_reply:missing_field:reason",
    "wrong_type": "invalid_reply:wrong_type:customer_urgency",
    "invalid_enum": "invalid_reply:invalid_enum:decision",
    "empty_reason": "invalid_reply:empty_reason",
    "bad_json": "invalid_reply:bad_json",
    "network_error": "transport:",
    "timeout": "decision_timeout",
    "wrong_id": "decision_timeout",
    "v1_label": "invalid_reply:invalid_enum:decision=",
}


LABELS[4] = LABELS[3]
SHARED_CRC[4] = SHARED_CRC[3]
LABELS[5] = LABELS[3]
SHARED_CRC[5] = SHARED_CRC[3]
LABELS[6] = LABELS[3]
SHARED_CRC[6] = SHARED_CRC[3]


def prompt_version(case, default=3):
    tokens = case.split()
    for version in (1, 2, 3, 4, 5, 6):
        if f"prompt=v{version}" in tokens:
            return version
    return default


def load_events(text):
    match = re.search(r"session log started\. Path=.*?(npc_agent_[^\s]+\.jsonl)", text)
    assert match, "Missing structured research log"
    source = ROOT / "Saved/ResearchLogs" / match[1]
    records = [json.loads(line) for line in source.read_text(encoding="utf-8-sig").splitlines() if line.strip()]
    return source, [r["payload"] for r in records if r["event_type"] == "step_switch_experiment"]


def inject_kind(case):
    return next((t[7:] for t in case.split() if t.startswith("inject=")), "")


def arb_terminal(case, text):
    kind = inject_kind(case)
    if kind == "late_after_abort":
        return "[StepSwitch] reply_discarded" in text
    done = any(f"[StepSwitch] {e}" in text for e in ("completed", "aborted", "failed", "rejected", "load rejected"))
    if kind in ("timeout", "duplicate", "wrong_id"):
        return done and "[StepSwitch] reply_discarded" in text
    return done


def check_arbitration_case(case, text, default_prompt=3):
    parts = case.split()
    mode, kind = parts[0], inject_kind(case)
    version = prompt_version(case, default_prompt)
    labels = LABELS[version]
    source, events = load_events(text)

    def by(name):
        return [e for e in events if e["event"] == name]

    requested = by("arbitration_requested")
    assert len(requested) == 1, "exactly one decision request per run"
    req = requested[0]
    if float(case.split()[1]) > 6:
        assert case.split()[2] == "wait"
        assert abs(req["remaining_at_pause"] - float(case.split()[1])) < .25, "long wait did not pause near requested time"
    assert req["context_version"] == ("step_switch_context_v6_consequences" if version == 6 else "step_switch_context_v4_provenance" if version == 4 else f"step_switch_context_v{version}")
    assert req["prompt_version"] == ("none(local)" if mode == "local" else f"step_switch_prompt_v{5 if version >= 5 else min(version, 3)}")
    assert req["source"] == ("local" if mode == "local" else f"injected:{kind}")
    assert req["data_class"] == ("local_reference" if mode == "local" else "engineering_injection")
    shared, full = json.loads(req["shared_context_json"]), json.loads(req["context_json"])
    assert "local_evidence" not in shared
    evidence = full.pop("local_evidence", None)
    assert full == shared, "shared facts must be identical; only local_evidence may differ"
    assert (evidence is not None) == (mode == "hybrid"), "local evidence only for hybrid"
    assert req["input_extra"] == ("local_evidence" if mode == "hybrid" else "none")
    blob = req["shared_context_json"]
    assert "score" not in blob and "remaining_at" not in blob, "no scores or measured seconds in shared facts"
    step = shared["current_plan"]["current_step"]
    assert step["state"] == "paused_awaiting_decision" and step["finished"] is False
    assert [o["decision"] for o in shared["options"]] == [labels["yield_now"], labels["finish_step_then_yield"]]
    utterance = parts[3]
    if parts[2] in ("wait", "animation") and utterance in SHARED_CRC[version] and "last" not in parts:
        assert req["shared_context_crc"] == SHARED_CRC[version][utterance], f"v{version} shared context no longer byte-identical"
    assert "current_step_progress_hint" not in blob, "hint must never be in the shared facts"
    if mode != "hybrid":
        assert "current_step_progress_hint" not in req["context_json"], "llm/local must not receive the hint"
    if evidence is not None:
        assert ("suggestion_explanation" in evidence) == (version == 6)
        assert ("interpretation_limits" in evidence) == (version == 6)
        if version == 6:
            expected = "remains unfinished" if req["local_suggestion"] == "finish_step_then_yield" else "will not start until"
            assert expected in evidence["suggestion_explanation"]
            assert "does not establish" in evidence["interpretation_limits"]
        assert ("score_meaning" in evidence) == (version >= 5)
        if version >= 5:
            assert "immediate execution-order" in evidence["score_meaning"]
            assert "not a binding decision" in evidence["score_meaning"]
        assert ("provenance" in evidence) == (version >= 4)
        if version >= 4:
            assert "actual execution state" in evidence["provenance"] and "designed heuristics" in evidence["provenance"]
        assert evidence["local_suggestion"] == labels[req["local_suggestion"]]
        if version >= 3:
            g = req["finish_bonus"]
            expected_hint = HINTS["close"] if g > 0 else HINTS["much"] if g < 0 else HINTS["neutral"]
            assert evidence["current_step_progress_hint"] == expected_hint, (g, evidence["current_step_progress_hint"])
            if parts[1] in ("1", "3"):
                assert evidence["current_step_progress_hint"] == HINTS["close"]
            if parts[1] == "6":
                assert evidence["current_step_progress_hint"] == HINTS["much"]
            assert "do not judge how urgent the customer is" in evidence["note"] and "unknown" in evidence["note"]
            assert "customer's words are not used" not in evidence["note"]
        else:
            assert "current_step_progress_hint" not in evidence
            assert "uncertain" in evidence["note"] and "customer's words are not used" in evidence["note"]
    decisions = by("decision")
    discarded = by("reply_discarded")
    local = req["local_suggestion"]
    if kind == "late_after_abort":
        assert not decisions and not by("customer_started"), "late reply must not execute or fall back"
        assert by("aborted") and discarded and discarded[0]["discard_reason"] == "late:run_ended"
        return {"case": case, "result": "passed", "mode": mode, "source": req["source"], "local_suggestion": local,
                "final_decision": None, "decision_source": "discarded",
                "discard_reason": discarded[0]["discard_reason"], "research_log": str(source)}
    assert len(decisions) == 1, "exactly one final decision"
    d = decisions[0]
    assert "[StepSwitch] aborted" not in text and "[StepSwitch] completed" in text
    assert len(by("customer_started")) == 1, "customer task starts exactly once"
    if mode == "local":
        assert d["decision_source"] == "local" and d["final_decision"] == local
    elif kind in ("yield", "finish", "duplicate"):
        assert d["decision_source"] == "model" and d["model_valid"] is True and not d["fallback"]
        expected = {"yield": "yield_now", "finish": "finish_step_then_yield"}.get(kind)
        if expected:
            assert d["final_decision"] == expected
        else:
            assert d["final_decision"] != local  # duplicate injects the opposite of the local suggestion
        # The raw label is the version's model-facing label; the executed decision is the internal one.
        assert d["raw_model_decision"] == labels[d["final_decision"]]
        assert d.get("model_decision_internal", d["final_decision"]) == d["final_decision"]
    else:
        assert d["decision_source"] == "fallback" and d["fallback"] is True and d["final_decision"] == local
        assert d["fallback_reason"].startswith(FALLBACK_PREFIX[kind]), d["fallback_reason"]
        if kind == "invalid_enum":
            assert d["raw_model_decision"] == "finish_whole_plan"
        if kind == "v1_label":
            assert version >= 2, "v1_label is only meaningful under prompt v2/v3"
            assert d["raw_model_decision"] in LABELS[1].values() and not d.get("model_decision_internal")
    if kind in ("timeout", "duplicate"):
        assert discarded and discarded[0]["discard_reason"] == "duplicate_or_late:decision_already_made"
    if kind == "wrong_id":
        assert discarded and discarded[0]["discard_reason"] == "request_mismatch"
    if "remaining_at_reply" in d:
        assert abs(d["remaining_at_reply"] - d["remaining_at_pause"]) < 0.06, "work advanced while awaiting"
    paused = re.search(r"\[StepSwitch\] paused remaining=([\d.]+) moisture=(-?[\d.]+)", text)
    if "moisture_at_reply" in d and paused:
        assert abs(d["moisture_at_reply"] - float(paused[2])) < 0.01, "plant watered while awaiting"
    final = d["final_decision"]
    if final == "yield_now":
        assert not by("step_completed")
        assert re.search(r"reason=step_switch_yield_now goal=.+? step=1/", text)
    elif "last" in parts:
        assert len(by("step_completed")) == 1
        assert re.search(r"\[StepSwitch\] customer_started .*pool=0", text)
    else:
        assert len(by("step_completed")) == 1
        assert re.search(r"reason=step_boundary_yield goal=.+? step=2/2", text)
        assert "activity started. Activity=inspect_cafe_placeholder" not in text
    completed = by("completed")[0]
    return {"case": case, "result": "passed", "mode": mode, "prompt_version": req["prompt_version"],
            "source": req["source"], "local_suggestion": local,
            "reported_urgency": d.get("reported_urgency"), "raw_model_decision": d.get("raw_model_decision"),
            "model_decision_internal": d.get("model_decision_internal"),
            "model_valid": d.get("model_valid"), "final_decision": final, "decision_source": d["decision_source"],
            "fallback_reason": d.get("fallback_reason"), "remaining_at_pause": d["remaining_at_pause"],
            "remaining_at_reply": d.get("remaining_at_reply"),
            "pause_to_customer_start": completed.get("pause_to_customer_start"),
            "decision_to_customer_start": completed.get("decision_to_customer_start"), "research_log": str(source)}


def check_case(case, text):
    assert "[StepSwitch] completed" in text
    assert "[StepSwitch] aborted" not in text
    assert len(re.findall(r"\[StepSwitch\] paused ", text)) == 1
    assert len(re.findall(r"\[StepSwitch\] customer_started ", text)) == 1
    source, events = load_events(text)
    score = next(e for e in events if e["event"] == "scored")
    assert score["score_version"] == "finish_convenience_v1"
    t = score["remaining_at_pause"]
    assert math.isclose(score["finish_bonus"], 40 * (3 - t) / (3 + t), abs_tol=1e-4)
    # Check independently against the legacy components, excluding the progress credit.
    for prefix in ("old", "customer"):
        fields = dict(re.findall(r"(base|task|finish_bonus|decay)=(-?[\d.]+)", score[prefix + "_breakdown"]))
        expected = max(0, min(100, (float(fields["base"]) + float(fields["task"]) + float(fields["finish_bonus"])) * float(fields["decay"])))
        assert abs(score[prefix + "_score"] - expected) < .12, (prefix, expected, score)
        assert "progress_bonus=" not in score[prefix + "_breakdown"]
    decision = score["decision"]
    if case.startswith("local_score"):
        expected = "finish_step_then_yield" if score["old_score"] > score["customer_score"] else "yield_now"
        assert decision == expected
    else:
        assert decision == case.split()[0]
    # Captured evidence must remain identical after the synthetic latency and execution.
    for event in events:
        if event["score_captured"]:
            for key in ("old_score", "customer_score", "finish_bonus", "decision"):
                assert event[key] == score[key], (key, event)
    if decision == "yield_now":
        assert "[StepSwitch] step_completed" not in text
        assert "reason=step_switch_yield_now goal=Step switch old work step=1/" in text
    elif "last" in case.split():
        assert re.search(r"\[StepSwitch\] customer_started .*pool=0", text)
    else:
        assert "reason=step_boundary_yield goal=Step switch old work step=2/2" in text
        assert "activity started. Activity=inspect_cafe_placeholder" not in text
    if case.endswith("water") and case.split()[1] == "6":
        match = re.search(r"\[StepSwitch\] paused remaining=([\d.]+) moisture=([\d.]+)", text)
        assert match and float(match[2]) < 95, "Plant must be unsaturated for pause check"
    completed = next(e for e in events if e["event"] == "completed")
    return {"case": case, "result": "passed", "decision": decision, "remaining_seconds": t,
            "finish_bonus": score["finish_bonus"], "old_score": score["old_score"],
            "customer_score": score["customer_score"], "pause_to_customer_start": completed["pause_to_customer_start"],
            "post_work_overhead": completed.get("post_work_overhead"), "research_log": str(source)}


def check_live_case(case, text):
    """Real-model run: check plumbing only; the model's choice itself is recorded, never asserted."""
    mode = case.split()[0]
    source, events = load_events(text)

    def by(name):
        return [e for e in events if e["event"] == name]

    requested = by("arbitration_requested")
    assert len(requested) == 1, "exactly one request per run"
    req = requested[0]
    if float(case.split()[1]) > 6:
        assert case.split()[2] == "wait"
        assert abs(req["remaining_at_pause"] - float(case.split()[1])) < .25, "long wait did not pause near requested time"
    assert req["source"] == "llm_api" and req["data_class"] == "model_trial"
    shared, full = json.loads(req["shared_context_json"]), json.loads(req["context_json"])
    evidence = full.pop("local_evidence", None)
    assert full == shared and (evidence is not None) == (mode == "hybrid"), "input boundary violated"
    decisions = by("decision")
    assert len(decisions) == 1, "exactly one final decision"
    d = decisions[0]
    assert "[StepSwitch] aborted" not in text and len(by("customer_started")) == 1 and by("completed")
    if "remaining_at_reply" in d:
        assert abs(d["remaining_at_reply"] - d["remaining_at_pause"]) < 0.06, "work advanced while awaiting"
    completed = by("completed")[0]
    return {"case": case, "result": "passed", "mode": mode, "model": req["model"],
            "prompt_version": req["prompt_version"], "context_version": req["context_version"],
            "old_score": round(req["old_score"], 2), "customer_score": round(req["customer_score"], 2),
            "local_suggestion": req["local_suggestion"], "reported_urgency": d.get("reported_urgency"),
            "raw_model_decision": d.get("raw_model_decision"), "model_decision_internal": d.get("model_decision_internal"),
            "model_valid": d.get("model_valid"), "final_decision": d["final_decision"],
            "final_decision_label": d.get("final_decision_label"), "decision_source": d["decision_source"],
            "fallback_reason": d.get("fallback_reason"), "model_reason": d.get("model_reason"),
            "reply_latency": d.get("reply_latency"), "prompt_tokens": d.get("prompt_tokens"),
            "completion_tokens": d.get("completion_tokens"), "remaining_at_pause": d["remaining_at_pause"],
            "remaining_at_reply": d.get("remaining_at_reply"), "shared_context_crc": req["shared_context_crc"],
            "pause_to_customer_start": completed.get("pause_to_customer_start"),
            "decision_to_customer_start": completed.get("decision_to_customer_start"), "research_log": str(source)}


def replay(directory, default_version):
    """Re-check a saved *_arb_offline run without launching UE. Old v1 runs: --replay DIR v1."""
    rows = json.loads((Path(directory) / "results.json").read_text(encoding="utf-8"))
    for index, row in enumerate(rows):
        text = (Path(directory) / f"{index}.log").read_text(encoding="utf-8", errors="replace")
        check_arbitration_case(row["case"], text, default_version)
        print("REPLAY PASS", row["case"], flush=True)
    print(f"REPLAY DONE {len(rows)} cases", flush=True)


def main():
    args = sys.argv[1:]
    if args and args[0] == "--replay":
        replay(args[1], int(args[2][1:]) if len(args) > 2 and args[2] in ("v1", "v2", "v3", "v4", "v5", "v6") else 3)
        return
    live = bool(args) and args[0] == "--live"
    arbitration = live or (bool(args) and args[0] == "--arbitration")
    if live:
        # --live ROUNDS [remaining kind utterance], e.g. --live 5 "1 animation urgent". Each round = llm + hybrid,
        # order alternated per round; every run is a fresh process and sends exactly ONE real model request.
        rounds = int(args[1]) if len(args) > 1 else 5
        spec = args[2] if len(args) > 2 else "1 animation urgent"
        assert 1 <= rounds <= 20 and "inject=" not in spec, "rounds 1..20, no inject= in live mode"
        assert os.environ.get("OPENAI_API_KEY", "").strip(), "OPENAI_API_KEY is not set in this shell"
        cases = [f"{mode} {spec}" for r in range(rounds) for mode in (("llm", "hybrid") if r % 2 == 0 else ("hybrid", "llm"))]
        print(f"LIVE: {len(cases)} runs = {len(cases)} real model requests ({rounds} rounds x llm+hybrid, '{spec}')", flush=True)
    else:
        if arbitration:
            args = args[1:]
        cases = args or (ARB_CASES if arbitration else DEFAULT_CASES)
    if arbitration and not live:
        for case in cases:
            assert case.split()[0] == "local" or inject_kind(case), f"refusing a real model request offline: {case}"
    suffix = "_live" if live else "_arb_offline" if arbitration else ""
    output = ROOT / "Saved/StepSwitchChecks" / (time.strftime("%Y%m%d_%H%M%S") + suffix)
    output.mkdir(parents=True)
    command_name = "Cafe.StepSwitch.Arbitrate" if arbitration else "Cafe.StepSwitch.Test"
    rows = []
    for index, case in enumerate(cases):
        log = output / f"{index}.log"
        env = os.environ.copy()
        if not live:
            env.pop("OPENAI_API_KEY", None)
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        command = [str(EDITOR), str(ROOT / "LLMNPCPrototype.uproject"),
                   "/Game/RestaurantDemo/Maps/Map_RestaurantDemo", "-game", "-nullrhi", "-nosound",
                   "-unattended", "-nosplash", f"-ExecCmds={command_name} {case}", f"-abslog={log}"]
        print("START", case, flush=True)
        process = subprocess.Popen(command, cwd=ROOT, env=env, startupinfo=startup,
                                   creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            deadline = time.monotonic() + 140
            text = ""
            while time.monotonic() < deadline:
                text = log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""
                if arbitration and arb_terminal(case, text):
                    time.sleep(1.0)  # let the research log flush the final events
                    text = log.read_text(encoding="utf-8", errors="replace")
                    break
                if not arbitration and any(f"[StepSwitch] {event}" in text for event in ("completed", "aborted", "failed", "rejected", "load rejected")):
                    break
                if process.poll() is not None:
                    break
                time.sleep(.5)
            print("\n".join(line for line in text.splitlines() if "[StepSwitch]" in line), flush=True)
            if live:
                row = check_live_case(case, text)
                row["round"] = index // 2 + 1
                rows.append(row)
                print(f"RUN {index + 1}/{len(cases)} {row['mode']}: urgency={row['reported_urgency']} "
                      f"final={row['final_decision']} source={row['decision_source']} local={row['local_suggestion']}", flush=True)
            else:
                rows.append(check_arbitration_case(case, text) if arbitration else check_case(case, text))
                print("PASS", "arbitration context, decision, execution boundary" if arbitration
                      else "score, frozen evidence, execution boundary and pool", flush=True)
        except Exception as error:
            rows.append({"case": case, "result": "failed", "error": str(error), "log": str(log)})
            if not live:
                raise
            print("FAILED (kept, continuing):", error, flush=True)
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=20)
            (output / "results.json").write_text(json.dumps(rows, indent=2, ensure_ascii=False), encoding="utf-8")
            with (output / "results.csv").open("w", newline="", encoding="utf-8-sig") as handle:
                writer = csv.DictWriter(handle, fieldnames=list(dict.fromkeys(k for row in rows for k in row)))
                writer.writeheader()
                writer.writerows(rows)
    if live:
        for mode in ("llm", "hybrid"):
            ok = [r for r in rows if r.get("mode") == mode and r["result"] == "passed"]
            tally = {}
            for r in ok:
                key = f"{r['final_decision']}({r['decision_source']})"
                tally[key] = tally.get(key, 0) + 1
            print(f"SUMMARY {mode}: {len(ok)} valid runs {tally}", flush=True)
    print("DONE", output, flush=True)


if __name__ == "__main__":
    main()
