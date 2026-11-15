#!/usr/bin/env python3
"""Run numbered formal execute trials in fresh, hidden UE standalone instances."""

import argparse
import csv
import json
import os
import re
import subprocess
import time
from datetime import datetime, timezone
from pathlib import Path

from analyze_plan_arbitration import FIELDS, analyze
from analyze_trials import load

ROOT = Path(__file__).resolve().parents[1]
ENGINE = Path(r"F:\UE_5.7\Engine\Binaries\Win64\UnrealEditor.exe")
MAP_PATH = "/Game/RestaurantDemo/Maps/Map_RestaurantDemo"
STANDALONE_MAP = "Map_RestaurantDemo"
SCENARIOS = ("water-defer", "water-cancel", "supplies-defer", "supplies-cancel")
CANCEL_LINE = re.compile(r"^player: \u8fd9\u6b21\u4e0d\u7528")
NORMAL_ENDS = {"pool_empty", "no_completed_action_to_advance"}
FINISH_MARKER = "[PlanPoolComparison] comparison finished:"


def scenario_id(scenario):
    return "supplies_conflict_compare" if scenario.startswith("supplies") else "semantic_conflict_compare"


def command_for(scenario, method, repeat, offline):
    parts = ["Cafe.PlanPool.Continuity.Compare", method]
    if scenario.startswith("supplies"):
        parts.append("supplies")
    if scenario.endswith("-cancel"):
        parts.append("cancel")
    parts.extend(("formal", str(repeat)))
    if offline and method != "local":
        parts.append("valid")
    return " ".join(parts)


def completed_trials(events, offline):
    """Yield terminal numbered trials, not necessarily successful task outcomes."""
    loaded, requests = None, []
    runtime_map = ""
    for event in events:
        kind = event.get("event_type")
        item = event.get("payload", {})
        if kind == "session_started":
            runtime_map = item.get("map", "")
        elif kind == "plan_pool_experiment_loaded":
            loaded, requests = item, []
        elif kind == "plan_pool_experiment_reset":
            loaded = None
        elif kind == "plan_pool_arbitration_requested" and loaded is not None:
            if item.get("execution") == "execute":
                requests.append(item)
        elif kind == "plan_pool_comparison_finished" and loaded and runtime_map == STANDALONE_MAP:
            repeat = loaded.get("formal_replicate", 0)
            scene = loaded.get("scenario_id")
            method = item.get("mode")
            end = item.get("result", "").split(";", 1)[0]
            if not repeat or end not in NORMAL_ENDS or scene != item.get("scenario_id"):
                continue
            if method != "local":
                source = "injected:valid" if offline else "llm_api"
                if not 1 <= len(requests) <= 2 or not all(
                    r.get("source") == source and r.get("context_revision") == "formal_task_facts_v1"
                    and r.get("mode") == method and r.get("formal_replicate") == repeat for r in requests
                ):
                    continue
            elif requests:
                continue
            pair = "supplies" if scene == scenario_id("supplies-defer") else "water"
            condition = "cancel" if CANCEL_LINE.match(loaded.get("context_note", "")) else "defer"
            if scene == scenario_id(f"{pair}-{condition}"):
                yield (f"{pair}-{condition}", method, repeat), item["result"], len(requests)


def editor_is_open():
    result = subprocess.run(
        ["tasklist.exe", "/FI", "IMAGENAME eq UnrealEditor.exe", "/FO", "CSV", "/NH"],
        capture_output=True, text=True, errors="replace", check=True,
    )
    return any(row and row[0].lower() == "unrealeditor.exe" for row in csv.reader(result.stdout.splitlines()))


def run_trial(engine, research_dir, engine_log, command, timeout, allow_api):
    before = set(research_dir.glob("npc_agent_*.jsonl"))
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    args = [
        str(engine), str(ROOT / "LLMNPCPrototype.uproject"), MAP_PATH,
        "-game", "-nullrhi", "-nosound", "-unattended", "-nosplash", "-windowed",
        f"-ExecCmds={command}", f"-abslog={engine_log}",
    ]
    env = os.environ.copy()
    if not allow_api:
        env.pop("OPENAI_API_KEY", None)
    with subprocess.Popen(args, cwd=ROOT, startupinfo=startup, env=env,
                          creationflags=subprocess.CREATE_NO_WINDOW) as game:
        try:
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline:
                log_text = engine_log.read_text(encoding="utf-8", errors="replace") if engine_log.exists() else ""
                if any(FINISH_MARKER in line and line.endswith("\n") for line in log_text.splitlines(keepends=True)):
                    return sorted(set(research_dir.glob("npc_agent_*.jsonl")) - before)
                if game.poll() is not None:
                    raise RuntimeError(f"UE exited without a finish marker ({game.returncode})")
                time.sleep(0.5)
            raise RuntimeError(f"timed out after {timeout} seconds")
        finally:
            if game.poll() is None:
                game.terminate()
                game.wait(timeout=15)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--scenario", choices=(*SCENARIOS, "all"), default="water-defer")
    parser.add_argument("--first", type=int, default=1)
    parser.add_argument("--last", type=int, default=10)
    parser.add_argument("--methods", nargs="+", choices=("local", "llm", "hybrid"), default=("llm", "hybrid"))
    parser.add_argument("--engine", type=Path, default=ENGINE)
    parser.add_argument("--timeout", type=int, default=180, help="seconds per UE process")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--live", action="store_true", help="run; model modes send paid OpenAI requests")
    mode.add_argument("--offline", action="store_true", help="run with built-in synthetic responses")
    args = parser.parse_args()
    if not 1 <= args.first <= args.last <= 10 or args.timeout < 1:
        parser.error("expected 1 <= first <= last <= 10 and a positive timeout")
    todo = [(s, m, n) for s in (SCENARIOS if args.scenario == "all" else (args.scenario,))
            for n in range(args.first, args.last + 1) for m in dict.fromkeys(args.methods)]
    if not (args.live or args.offline):
        for s, m, n in todo:
            print(command_for(s, m, n, False))
        print(f"{len(todo)} planned runs. Nothing started; add --offline or --live to execute.")
        return 0
    if os.name != "nt" or not args.engine.is_file():
        parser.error("Windows and a valid UnrealEditor.exe (--engine) are required")
    if editor_is_open():
        parser.error("fully close Unreal Editor before starting the batch")
    if args.live and any(m != "local" for m in args.methods) and not os.environ.get("OPENAI_API_KEY", "").strip():
        parser.error("OPENAI_API_KEY is not visible to this terminal")

    root = ROOT / "Saved" / "PlanPoolBatch"
    root.mkdir(parents=True, exist_ok=True)
    lock = root / "formal_batch.lock"
    try:
        lock_handle = lock.open("x", encoding="ascii")
    except FileExistsError:
        parser.error(f"another batch may be active: {lock}")
    batch_dir = root / datetime.now(timezone.utc).strftime("formal_batch_%Y%m%d_%H%M%S_%fZ")
    try:
        batch_dir.mkdir()
        print(f"Batch output: {batch_dir}", flush=True)
        research_dir = ROOT / "Saved" / "ResearchLogs"
        previous = {}
        for file in sorted(research_dir.glob("npc_agent_*.jsonl")):
            for key, outcome, requests in completed_trials(load(file), args.offline):
                previous[key] = (str(file), outcome, requests)
        with (batch_dir / "manifest.jsonl").open("w", encoding="utf-8") as manifest, \
                (batch_dir / "decisions.csv").open("w", encoding="utf-8-sig", newline="") as summary:
            writer = csv.DictWriter(summary, FIELDS)
            writer.writeheader()
            for index, key in enumerate(todo, start=1):
                s, m, n = key
                entry = {"scenario": s, "method": m, "repeat": n, "offline": args.offline, "runtime": STANDALONE_MAP}
                engine_log = batch_dir / f"{s}_{m}_{n:02}.log"
                prefix = f"[{index}/{len(todo)}] {s} {m} #{n}"
                try:
                    if key in previous:
                        path, outcome, count = previous[key]
                        entry.update(status="skipped_existing", outcome=outcome, requests=count, research_log=path)
                    else:
                        print(f"{prefix} starting", flush=True)
                        entry["engine_log"] = str(engine_log)
                        files = run_trial(args.engine.resolve(), research_dir, engine_log,
                                          command_for(s, m, n, args.offline), args.timeout, args.live and m != "local")
                        matches = [(f, outcome, count) for f in files
                                   for found, outcome, count in completed_trials(load(f), args.offline) if found == key]
                        entry["new_research_logs"] = [str(f) for f in files]
                        if len(matches) != 1:
                            raise RuntimeError("expected one normal terminal research record; check the UE and JSONL logs")
                        file, outcome, count = matches[0]
                        entry.update(status="finished", outcome=outcome, requests=count, research_log=str(file))
                        writer.writerows(analyze(load(file), file.name))
                        summary.flush()
                    print(f"{prefix} {entry['status']}: {entry['outcome']}", flush=True)
                except (OSError, RuntimeError, subprocess.SubprocessError, KeyboardInterrupt) as exc:
                    entry.update(status="interrupted" if isinstance(exc, KeyboardInterrupt) else "failed",
                                 error=str(exc))
                    print(f"{prefix} stopped; no automatic retry. See {batch_dir}", flush=True)
                    return 130 if isinstance(exc, KeyboardInterrupt) else 1
                finally:
                    manifest.write(json.dumps(entry, ensure_ascii=False) + "\n")
                    manifest.flush()
        return 0
    finally:
        lock_handle.close()
        lock.unlink()


if __name__ == "__main__":
    raise SystemExit(main())
