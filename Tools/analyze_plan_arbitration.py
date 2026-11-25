#!/usr/bin/env python3
"""Export each experiment execute decision and its observed action lifecycle."""

import argparse
import csv
import hashlib
import json
from pathlib import Path

from analyze_trials import load

FIELDS = (
    "log", "load_seq", "stage", "scenario", "scenario_version", "seed", "formal_replicate", "initial_snapshot_id",
    "mode", "source", "model", "prompt_version", "context_revision", "request_id", "decision_seq",
    "candidate_order", "candidates", "local_outcomes", "raw_outcomes", "raw_reply", "customer_urgency",
    "final_outcomes", "final_sources", "reply_status", "fallback_reason", "fallback_applied",
    "execution_reason", "local_resume_id", "final_resume_id", "attempted_plan_id",
    "started_plan_id", "started_by", "start_status", "start_seq", "completion_status", "completion_seq",
    "completion_reason", "run_result", "initial_state", "decision_state",
    "context_note", "completed_plans_in_request",
)


def compact(value):
    return json.dumps(value, ensure_ascii=False, sort_keys=True, separators=(",", ":"))


def object_from_json(raw):
    try:
        value = json.loads(raw)
    except (TypeError, ValueError):
        return {}
    return value if isinstance(value, dict) else {}


def payload(event):
    return event.get("payload", {})


def scenario_windows(events):
    window = []
    for event in events:
        kind = event.get("event_type")
        if kind == "plan_pool_experiment_loaded":
            if window:
                yield window
            window = [event]
        elif window:
            window.append(event)
            if kind in {"plan_pool_experiment_reset", "session_ended"}:
                yield window
                window = []
    if window:
        yield window


def plan_values(plans, key):
    return ";".join(
        f"{item['plan_id']}:{item[key]}" for item in plans
        if isinstance(item, dict) and "plan_id" in item and key in item
    )


def local_execute(event):
    return event.get("event_type") == "plan_pool_experiment_resolved" and payload(event).get("mode") == "execute"


def model_execute(event):
    return payload(event).get("execution") == "execute" or payload(event).get("dry_run") is False


def find_completion(window, start, plan_id):
    for event in window[start + 1:]:
        kind = event.get("event_type")
        item = payload(event)
        if item.get("plan_id") != plan_id or item.get("scenario_id") != payload(window[0]).get("scenario_id"):
            continue
        if kind == "plan_completed":
            return "completed", event.get("seq", ""), ""
        if kind in {"plan_cleared", "plan_resumed", "plan_pool_suspended"}:
            return "not_completed", "", item.get("reason", kind)
    return "not_observed", "", "no completion event before end of trial/log"


def analyze_window(window, log_name):
    loaded = payload(window[0])
    scenario = loaded.get("scenario_id")
    state = loaded.get("state", {})
    initial = {
        key: loaded.get(key) for key in
        ("scenario_id", "scenario_version", "seed", "context_note", "candidate_order", "candidates", "state")
    }
    snapshot_id = hashlib.sha256(compact(initial).encode("utf-8")).hexdigest()[:16] if state else ""
    result = next((payload(event).get("result", "") for event in window
                   if event.get("event_type") == "plan_pool_comparison_finished"), "")
    requests = {}
    received = {}
    starts = {}
    decision_state = {}
    stage = 0
    for index, event in enumerate(window):
        kind = event.get("event_type")
        item = payload(event)
        request_id = item.get("request_id")
        if kind == "plan_pool_arbitration_requested" and model_execute(event):
            requests[request_id] = item
        elif kind == "plan_pool_arbitration_received":
            received[request_id] = item
        elif kind == "plan_resumed" and item.get("scenario_id") == scenario:
            starts[item.get("plan_id")] = index
        elif kind == "plan_pool_continuity_decision":
            decision_state = item.get("state", {})

        is_local = local_execute(event)
        if not is_local and not (kind == "plan_pool_arbitration_resolved" and model_execute(event)):
            continue
        if item.get("scenario_id") != scenario:
            continue
        stage += 1
        request = requests.pop(request_id, {}) if not is_local else {}
        response = received.pop(request_id, {}) if not is_local else {}
        context = object_from_json(request.get("context_json"))
        world = context.get("world", {})
        completed_goals = world.get("completed_goals")
        plans = item.get("candidates" if is_local else "plans", [])
        local_id = item.get("selected_plan_id" if is_local else "local_default_resume_plan_id", 0)
        final_id = local_id if is_local else item.get("final_resume_plan_id", 0)
        attempted_id = local_id if is_local else item.get("applied_resume_plan_id", 0)
        start = starts.get(attempted_id)
        started = start is not None if is_local else bool(item.get("resume_started"))
        starts.clear()
        raw = item.get("model_raw", "")
        raw_plans = object_from_json(raw).get("decisions", [])
        source = "local" if is_local else item.get("source", "")
        fallback = bool(item.get("fallback"))
        applied_fallback = fallback and item.get("execution_applied") is True and any(
            plan.get("source") == "local_fallback" for plan in plans
        )
        if is_local or source.startswith("local_only:"):
            reply = "not_requested"
        elif item.get("fallback_reason", "").startswith("stale_response:"):
            reply = "stale"
        elif response.get("transport_ok") is False:
            reply = "transport_failed"
        else:
            reply = "rejected" if fallback else "accepted"
        completion = ("not_started", "", "")
        started_by = ""
        if started:
            completion = find_completion(window, start if start is not None else index, attempted_id)
            started_by = "local" if is_local else next(
                (plan.get("source", "") for plan in plans if plan.get("plan_id") == attempted_id), ""
            )
        start_status = "started" if started else (
            "start_failed" if (is_local and attempted_id) or item.get("resume_failed") else "not_started"
        )
        yield {
            "log": log_name, "load_seq": window[0].get("seq", ""), "stage": stage,
            "scenario": scenario, "scenario_version": loaded.get("scenario_version", ""),
            "seed": loaded.get("seed", ""), "formal_replicate": loaded.get("formal_replicate", ""),
            "initial_snapshot_id": snapshot_id,
            "mode": "local" if is_local else item.get("mode", ""),
            "source": source, "model": item.get("model", ""), "prompt_version": request.get("prompt_version", ""),
            "context_revision": request.get("context_revision", ""),
            "request_id": "" if is_local else request_id, "decision_seq": event.get("seq", ""),
            "candidate_order": compact(item.get("candidate_order", [])),
            "candidates": compact(plans),
            "local_outcomes": plan_values(plans, "recommendation" if is_local else "local"),
            "raw_outcomes": plan_values(raw_plans if isinstance(raw_plans, list) else [], "outcome"),
            "raw_reply": raw, "customer_urgency": item.get("customer_urgency", ""),
            "final_outcomes": plan_values(plans, "recommendation" if is_local else "final"),
            "final_sources": "local" if is_local else plan_values(plans, "source"),
            "reply_status": reply, "fallback_reason": item.get("fallback_reason", ""),
            "fallback_applied": applied_fallback, "execution_reason": item.get("result" if is_local else "execution_reason", ""),
            "local_resume_id": local_id or "", "final_resume_id": final_id or "", "attempted_plan_id": attempted_id or "",
            "started_plan_id": attempted_id if started else "", "started_by": started_by, "start_status": start_status,
            "start_seq": window[start].get("seq", "") if started and start is not None else "",
            "completion_status": completion[0], "completion_seq": completion[1], "completion_reason": completion[2],
            "run_result": result, "initial_state": compact(state),
            "decision_state": compact(decision_state if is_local else {
                **context.get("npc", {}), **{key: value for key, value in world.items() if key != "completed_goals"}
            }),
            "context_note": loaded.get("context_note", ""),
            "completed_plans_in_request": (
                ";".join(goal for goal in completed_goals if isinstance(goal, str))
                if isinstance(completed_goals, list) else plan_values(context.get("completed_plans", []), "goal")
            ),
        }
        decision_state = {}


def analyze(events, log_name):
    for window in scenario_windows(events):
        yield from analyze_window(window, log_name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", nargs="*", type=Path, help="one or more JSONL files or folders")
    parser.add_argument("--scenario", help="only include this scenario ID")
    parser.add_argument("--formal-only", action="store_true", help="include numbered formal runs (including injected checks)")
    parser.add_argument("--csv", type=Path, default=Path("Saved/PlanPoolBatch/execute_trace.csv"))
    args = parser.parse_args()
    files = {
        path for argument in args.paths or [Path("Saved/ResearchLogs")]
        for path in (argument.glob("*.jsonl") if argument.is_dir() else [argument])
    }
    if not files:
        parser.error("no research logs found")
    rows = [
        row for file in sorted(files) for row in analyze(load(file), file.name)
        if (not args.scenario or row["scenario"] == args.scenario)
        and (not args.formal_only or row["formal_replicate"])
    ]
    args.csv.parent.mkdir(parents=True, exist_ok=True)
    with args.csv.open("w", encoding="utf-8-sig", newline="") as handle:
        writer = csv.DictWriter(handle, FIELDS)
        writer.writeheader()
        writer.writerows(rows)
    print(f"{len(rows)} execute decisions -> {args.csv}")


if __name__ == "__main__":
    main()
