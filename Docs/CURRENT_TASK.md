# Current Task

Updated: 2026-11-14 JST

## Status

D-009 first slice (suspended-plan pool) was built and run in PIE once (2026-11-14, research log
`npc_agent_20261113_185521_4af52770.jsonl`). The six problems found there are fixed in code on 2026-11-14 by Claude.
The user built `LLMNPCPrototypeEditor Win64 Development` successfully on 2026-11-14. A later natural-play run
partially exercised the fix: three checks passed, two adjacent paths passed without reaching the exact target
branch, and three checks were not triggered (see Natural-Play Regression Run 3 below). Do not treat the full
stabilization matrix as verified yet.
LLM arbitration and reply/execution consistency remain later stages. A plan-pool scenario injector was added
afterwards; it was built and its PIE run passed (see below). The forced-resume-failure and plan-category validation
helpers were then built and passed all six automated PIE checks with none skipped (see below).

## Validation Helpers: Forced Resume Failure + Plan-Category Fixture (2026-11-14, Claude; built by user; PIE verified)

Research-only. They only construct inputs and call the production paths; scoring, hard gates, plan classification
(`ShouldPersistActivePlan`) and resume logic are unchanged. Files: `NPCAutonomyComponent.h/.cpp`,
`NPCAutonomyPlanPoolExperiment.cpp`, `CafeExperimentCommands.cpp`.

### Implemented and built

- Scenario `resume_failure_single`: one Ready medium plan, `check_supplies` (preference), plants fixed at 98, no seat
  or service dependency. Loaded/rolled back by the existing injector.
- `Cafe.PlanPool.Validation.FailNextResumeStart`: allowed only while `resume_failure_single` is loaded and not already
  armed. Sets `bValidationFailNextResumeStart`. In `TryStartCurrentPlanStep`, only when `bIsResume`, the flag is set
  and the active plan is an injected plan, after the activity/availability checks and before `StartActivity`, it
  consumes the flag, sets `LastPlanStepFailureReason = forced_validation_resume_start_failure` and returns false.
  The failure then goes through the unchanged `ApplyPlanPoolLocalDecision -> RestoreSuspendedPlan ->
  TryStartCurrentPlanStep(true) -> ReturnPlanToPoolAfterResumeFailure`. No count or log is faked.
- `Cafe.PlanPool.Validation.InterruptFixture <leisure|preference|task>`: preconditions = autonomy on, idle, no
  ActivePlan, empty pool, no scenario loaded, no pending decision/appraisal/embodied response/seat invitation/running
  queue. Builds a temporary `medium` ActivePlan (ids 9501+) and calls the real
  `SuspendOrDiscardPlan("validation_fixture_interrupt")`. Steps: leisure = `phone_at_counter, daydream_at_counter`;
  preference = `check_supplies, inspect_cafe_placeholder`; task = `water_flower` (no plant bound). Each step must
  exist and have the claimed category at runtime, otherwise the command is rejected (activity ids are the ones seen
  in earlier PIE logs; categories are checked in code, not assumed).
- `Cafe.PlanPool.Validation.Reset`: removes only plans whose ids the fixture created; refused (nothing changed) if the
  pool holds any plan that is neither a validation nor an injected-scenario plan; clears the one-shot flag and the
  validation freeze.
- Logging: `[PlanPoolValidation]` (flag armed / consumed / cleared, fixture start / rejected, reset) plus research
  events `plan_pool_validation_fail_armed|fail_consumed|flag_cleared|fixture_run|fixture_rejected|reset`.

### Leak protection

- The flag is one-shot (cleared when consumed) and only fires for plan ids in the injected-scenario set, so a real
  plan can never be hit.
- Cleared by: consumption, `Cafe.PlanPool.Scenario.Reset` (and load rollback, via `ClearPlanPoolExperimentState`),
  `Cafe.PlanPool.Validation.Reset`, and `EndPlay` (`ClearPlanPoolValidationState`).
- `InterruptFixture` freezes automatic pool resumption and new planning (same two guards as the scenario freeze:
  `bPlanPoolValidationFrozen`) so a pooled fixture plan is not resumed before you can read the result. The freeze is
  lifted by `Validation.Reset` / `EndPlay`. Scenario load is rejected while validation state is active.
- Side effect to know: the fixture increments `TotalPlanInterruptions` and writes the normal `plan_cleared` /
  `plan_pool_suspended` research events (it uses the production path on purpose).

### PIE commands (not yet run)

Forced resume failure:

```text
Cafe.PlanPool.Scenario.Load resume_failure_single 1234
Cafe.PlanPool.Validation.FailNextResumeStart
Cafe.PlanPool.Scenario.Resolve local execute
Cafe.PlanPool.Scenario.Show
Cafe.PlanPool.Scenario.Resolve local execute        (within 5 s of the first execute)
(wait more than 5 s)
Cafe.PlanPool.Scenario.Resolve local execute
Cafe.PlanPool.Scenario.Reset
```

Expected after the first execute: `[PlanPool] resume failed`, ResumeAttempt=1, ResumeFailure=1, ResumeCount=0, Gate
Blocked, reason `resume_retry_cooldown`, retry_not_before about now+5 s, `[PlanPoolValidation]` armed + consumed lines.
Within 5 s: plan not attempted again, counts unchanged, no activity. After 5 s: normal start, Attempt=2, Failure=1,
ResumeCount=1.

Plan categories (run each from an idle NPC, empty pool, no scenario loaded):

```text
Cafe.PlanPool.Validation.InterruptFixture leisure     -> [PlanPool] not kept, RemainingTask=0 RemainingPreference=0, pool 0/3
Cafe.PlanPool.Validation.Reset
Cafe.PlanPool.Validation.InterruptFixture preference  -> [PlanPool] suspended, pool 1/3
Cafe.PlanPool.Validation.Reset
Cafe.PlanPool.Validation.InterruptFixture task        -> [PlanPool] suspended, pool 1/3
Cafe.PlanPool.Validation.Reset
```

### Automated run (2026-11-14, Claude; built by user; PIE run PASSED, 6/6 checks, none skipped)

Added after the manual run missed the 5 s cooldown check (command timing) and the leisure fixture (NPC was in an
ambient activity). `Cafe.PlanPool.Validation.RunAll` starts a 0.5 s timer-driven sequence that issues the same calls as
the manual commands and then checks state: load `resume_failure_single` (seed 1234) -> arm flag -> execute (expect
attempt/failure/resume 1/1/0, Blocked `resume_retry_cooldown`, ~5 s) -> execute again inside the cooldown (counts
unchanged, no activity) -> execute after the cooldown (expect 2/1/1, `check_supplies` running) -> Scenario reset ->
leisure / preference / task fixtures, each after a Validation.Reset. Each step waits for an idle NPC (max 240 s, then
recorded as SKIPPED). Rejected up front if the pool, a scenario or validation state is not empty. Summary lines
`[PlanPoolValidation] auto: ...` with PASS / FAIL / SKIPPED per check and an overall line; also a research event
`plan_pool_validation_auto_finished`. `Cafe.PlanPool.Validation.AbortAuto` stops it and cleans up; EndPlay clears the
timer. Do not interact with the cafe (no customer service, no dialogue) while it runs.

Result (log 10:14 UTC / 19:14 JST): first execute 1/1/0 blocked `resume_retry_cooldown` retry_in=5.0s PASS; execute inside
the cooldown attempt 1->1 failure 1->1, no activity PASS; execute after the cooldown 2/1/1 `check_supplies` PASS;
leisure `not_kept` pool 0/3 PASS; preference `suspended` pool 1/3 PASS; task `suspended` pool 1/3 PASS; overall PASS.
This closes the two items left open by the manual run below (cooldown refusal, leisure fixture).

### PIE result (2026-11-14, log opened 10:04 UTC / 19:04 JST)

Compiled by the user. Verified from `Saved/Logs/LLMNPCPrototype.log`:

| Check | Result |
|---|---|
| Flag armed only with `resume_failure_single` loaded | PASS (`FailNextResumeStart armed`) |
| First execute fails through the real path | PASS: `resume selected` -> `restored to foreground` -> `forced resume start failure consumed` -> `[PlanPool] resume failed ... resume_start_failed:forced_validation_resume_start_failure gate=blocked gate_reason=resume_retry_cooldown resume_attempt=1 resume_failure_count=1 retry_not_before=30.0 (in 5.0s)` |
| Flag consumed once, normal behaviour afterwards | PASS: second execute (25 s later) started `check_supplies` normally, `ResumeAttempt=2 ResumeFailureCount=1 ResumeCount=1` |
| Re-execute inside the 5 s cooldown is refused, counts unchanged | **NOT TESTED**: the next command after the failure ran 9 s later (Show), already past the cooldown |
| `InterruptFixture preference` | PASS: `[PlanPool] suspended`, pool 1/3, ActivePlan cleared |
| `InterruptFixture task` | PASS: `[PlanPool] suspended` (score 60 = 45 + task 15), pool 1/3 |
| `Validation.Reset` | PASS: removed 1 validation plan, unfrozen; reset with nothing active prints "no validation state to clear" |
| `InterruptFixture leisure` | **NOT TESTED**: correctly rejected (`activity_running:phone_at_counter; action_queue_running`) because the NPC was playing the ambient phone activity; the precondition check worked, the leisure result is still open |
| `Scenario.Reset` after execute | PASS (restores plants and decay scale; injected plan was already running, so removed=0) |

The two items missed in this earlier manual run were both covered by the later automated run above.

## Plan-Pool Scenario Injector (2026-11-14, Claude; built by user, PIE run passed)

Research-only tool to build fixed multi-plan pools on demand, so the local resolver (and later LLM / hybrid) can
be compared on identical inputs. The pool stabilization fix below is still only built, not PIE-verified.

Files: new `Private/NPCAutonomyPlanPoolExperiment.cpp`; `NPCAutonomyComponent.h/.cpp`,
`CafeExperimentCommands.cpp`, `CafePlanPanelWidget.cpp`.

- Shared resolver: `TryResumeBestSuspendedPlan` was split into the read-only `ComputePlanPoolLocalDecision`
  (gate + score + breakdown + local recommendation per plan, `FNPCPlanPoolLocalDecision`) and
  `ApplyPlanPoolLocalDecision` (stores results, abandons Invalid, resumes through the existing restore / start /
  retry-cooldown path). Production resume, dry-run and execute all use these two functions; no formula was copied.
- Scenarios are built-in C++ fixtures (`v1`): `clear_winner`, `near_tie`, `invalid_target`, `steps_broken`,
  `semantic_conflict`. Activity ids come from the runtime library seen in PIE logs (`water_flower`,
  `check_supplies`, `inspect_cafe_placeholder`, `review_shift_notes`, `organize_counter_placeholder`,
  `sit_with_player`); plants `Plant_01..03`. Missing objects reject the load with a list.
- Load preconditions: autonomy enabled, no activity / planning / appraisal / embodied response / seat invitation /
  running action queue, service state allows autonomy, no foreground plan, empty pool. Otherwise rejected with
  reasons; real state is never cleared.
- Load sets plant moisture through `AWaterablePlantActor::SetWaterNeed` (non-meaningful change), clears cooldowns of
  the scenario activities, sets `Cafe.Plant.DecayScale` to 0, injects records with ids `9000 + slot`, then checks the
  production gates against each fixture's expected gate. A mismatch rolls everything back (e.g. `steps_broken`
  needs the customer in the cafe and standing).
- Seed only shuffles the order records enter the pool (default seed 1).
- Freeze (while loaded): `EvaluateAutonomyNow` skips automatic pool resumption, new planning requests, recall and
  ambient activities. A foreground plan still runs its steps (service cleanup, or the plan an execute resumed).
- `Resolve local dryrun` only calls the const resolver: no plan moves, no counters or cooldowns change, no activity
  starts. `Resolve local execute` applies the same decision object. `llm` / `hybrid` print `Not implemented`.
- `Reset` removes only injected ids, restores plant moisture, cooldowns and the decay scale, and unfreezes. After an
  execute it notes that a formal trial should reload the scenario or restart PIE. `EndPlay` always restores the
  decay-scale variable.
- Logs: `[PlanPoolExperiment]` lines (printed only when a command runs) with scenario, version, seed, candidate
  order, gate + reason, score + breakdown, recommendation, mode, result, elapsed since load, compute ms. Research
  events: `plan_pool_experiment_loaded|load_rejected|resolved|reset`.
- P panel: `Experiment / Seed / Frozen / Injected Plans` line and `[实验]` marks on injected rows (read-only).

PIE result (2026-11-14, log opened 18:19 JST, research log `npc_agent_20261114_092022_cc864665.jsonl`):

| Check | Result |
| --- | --- |
| List / Load / Show / Reset for all five scenarios | Pass; every load reached its expected gates |
| clear_winner | #9001 watering 99.3 vs 40.6 / 17.4 -> resume #9001; execute started `water_flower` on Plant_01 |
| near_tie | 40.1 / 39.2 / 38.3 -> resume freshest; ordering stable across dry-runs |
| invalid_target | #9001 `invalid(target_no_longer_needs_water)`; execute abandoned it and started `check_supplies` |
| steps_broken | sit plan `steps_broken(no_seat_opposite_player_or_not_served)`, kept; other plan recommended |
| semantic_conflict | context utterance shown and logged; local recommends watering 92.6 vs 43.0 |
| Dry-run side effects | none: no activity start, no plan move, counters unchanged between repeated dry-runs |
| Freeze | no activity, planning or ambient start inside any loaded window; ambient resumed after Reset |
| `Resolve llm` | `Not implemented` |
| Reset | removed only injected ids; restored plant moisture, cleared cooldowns and decay scale |
| Resume statistics | `ResumeCount=1` only after the step started; `ResumeAttempt=1` |
| P panel / log flood | panel open the whole run; one `[WaterResume]` line (the selected plan only) |
| Research events | loaded 5, resolved 8, reset 5, gate_changed 5, selected 2, abandoned 1 |

Observations: scores fall with time since load (clear_winner 99.3 -> 83.3 after 102 s; all plans decay together
so ordering held), so formal trials should resolve right after loading. On execute every injected plan logs a
`gate changed` line because injected records start as `blocked(experiment_injected)`; harmless noise. The
pool-stabilization fix was exercised only through these paths; its eight natural-play checks are still pending.

PIE commands (in order, NPC idle, customer present and standing for `steps_broken`):

```text
Cafe.PlanPool.Scenario.List
Cafe.PlanPool.Scenario.Load clear_winner 1234
Cafe.PlanPool.Scenario.Show
Cafe.PlanPool.Scenario.Resolve local dryrun
Cafe.PlanPool.Scenario.Resolve local dryrun        (same output as above except elapsed/compute time)
Cafe.PlanPool.Scenario.Resolve llm                 (expect: Not implemented)
Cafe.PlanPool.Scenario.Resolve local execute
Cafe.PlanPool.Scenario.Reset
Cafe.PlanPool.Scenario.Load near_tie 1234      -> dryrun -> Reset
Cafe.PlanPool.Scenario.Load invalid_target 1234 -> dryrun -> execute -> Reset
Cafe.PlanPool.Scenario.Load steps_broken 1234   -> dryrun -> Reset
Cafe.PlanPool.Scenario.Load semantic_conflict 1234 -> Show -> dryrun -> Reset
```

## Pool Stabilization Fix (2026-11-14, built; not yet PIE-verified)

Files: `NPCAutonomyComponent.h/.cpp`, `NPCAutonomyTypes.h`, `CafePlanPanelWidget.cpp`, `LLMClient.cpp`.

| # | Problem in PIE | Root cause | Fix |
| --- | --- | --- | --- |
| 1 | After the player left a real seated conversation, plan #3 stayed parked on `sit_with_player` and became `steps_broken: no_seat_opposite_player_or_not_served` | The graceful seat-leave path called `SuspendOrDiscardPlan` and treated the exit as interrupted. The tick check then re-fired `InterruptAutonomy("player_left_social_seat")` during the stand-up, ending it through the hard path | If the session had really started (`bSeatedConversationSessionStarted`) and the reason is `player_left_social_seat`, the plan is not parked; the exit is non-interrupted, `CompleteSeatedConversationExit` applies success and `FinishActivity` advances the plan. The tick no longer re-interrupts during `SocialSeatExiting`. If the stand-up itself is cut, the step is still counted as completed. Approach / consent / entry failures and forced interruptions are unchanged |
| 2 | Player said 来陪我坐下聊聊天吧, she agreed, plan #3 resumed and asked for permission again | The model returned decision `sit_opposite_player` with no action (player not yet seated), so nothing reached the seat module; the resumed `sit_with_player` step always started the invitation flow | `ULLMClient` records a structured consent (`GrantPlayerSeatConsent("strategy_decision")`) whenever the decision is `sit_opposite_player`; `RequestSitOppositePlayer` also records it. `StartActivity(sit_with_player)` skips the question when consent is fresh (90 s) and consumes it on seating. A pooled plan waiting on `sit_with_player` is restored and run by the customer's invitation. `FinishActivity` no longer advances a plan whose current step is a different activity |
| 3 | `medium` leisure plans entered the pool | `ShouldPersistActivePlan` trusted the LLM commitment label | Category rule via `GetRemainingPlanStepCategories` (see D009_DESIGN §3). Non-kept plans log `[PlanPool] not kept` |
| 4 | Failed resume could retry every ~2 s; `ResumeCount` grew before the step started | No per-plan cooldown; counters incremented in `RestoreSuspendedPlan` / before `StartActivity` | Failed attempt returns the original record via `ReturnPlanToPoolAfterResumeFailure`: `ResumeFailureCount + 1`, Gate Blocked `resume_retry_cooldown`, `RetryNotBeforeWorldTime = now + SuspendedPlanResumeRetrySeconds` (5 s). `ResumeCount`, `TotalPlansResumed` and `plan_resumed` only after `StartActivity` succeeds; attempts counted in `ResumeAttemptCount` |
| 5 | 360 `[WaterResume]` lines | P panel (0.2 s) and the 2 s pool scan called the logging validator | `EvaluateSuspendedPlanGate` / `ValidateWaterStepForResume` take `bEmitLog`; panel, prompt context and the scan are silent. Diagnostics are written once for the plan actually selected (`[PlanPool] resume selected`) and on gate changes |
| 6 | `score=60.5` with `breakdown=base45 + task15 + water16` | Score computed before the plan entered the pool, breakdown recomputed inside the event writer after (the unfinished-watering bonus depends on the pool) | `RefreshSuspendedPlanScore` stores score and breakdown from one computation; `RecordSuspendedPlanEvent` takes both as arguments and never recomputes. Suspend, gate change, capacity eviction, selection, keep and abandon all follow this |

Activity categories as reported in the latest log context: task = `water_flower`, `inspect_table_area`,
`tidy_table_area`, `collect_tableware`; preference = `check_supplies`, `inspect_cafe_placeholder`,
`sit_with_player`; leisure = `phone_at_counter`, `doze_at_counter`, `daydream_at_counter`,
`straighten_uniform_placeholder`, `rest_on_sofa`. Others (e.g. `organize_counter_placeholder`) were not in that
context and should be checked in the action-set asset, because the category now decides pool membership.

New log keys: `[PlanPool] suspended|not kept|gate changed|resume selected|resume failed|restored|abandoned`,
`[AutonomyPlan] resumed`, `[NPCSeatInvitation] customer invitation recorded as consent`,
`[NPCSeatInvitation] permission question skipped`, `[NPCSeat] stand-up interrupted after a normal ending`,
`[AutonomyPlan] finished activity is not the current plan step`. Research events add `seat_consent_granted`,
`seat_consent_reused`, `plan_pool_resume_failed`, and `resume_attempt`, `resume_failure_count`, `retry_not_before`
fields on pool events.

Residual risks: a plan parked on `sit_with_player` by a forced interruption still becomes StepsBroken if the player
stays standing (only the normal-ending case was in scope); consent from a standing player's request remains valid
for 90 s and lets a later seat step skip the question; resume-failure fault injection has no dedicated command yet.

## Completed in the Latest Change

- Replaced the single suspended-plan slot with a three-entry `SuspendedPlans` pool while keeping `ActivePlan` as
  the foreground plan for Blueprint compatibility.
- Moved unfinished watering target/time, player release state, suspension time, resume count, Gate, score, and
  outcome onto each suspended-plan record.
- Added Invalid / Blocked / StepsBroken / Ready local feasibility gates. Only Invalid is abandoned immediately.
- Added a temporary pre-LLM resolver: select the highest Ready plan using the existing concern formula and rival
  margin; unselected low-score plans remain suspended rather than being deleted.
- Explicit cleanup and a newly accepted LLM plan now park an existing persistent foreground plan instead of
  overwriting it. Pure low-commitment leisure behavior remains nonpersistent.
- Added structured pool lifecycle events and P-panel rows for plan id, goal, Gate, score, outcome, release state,
  current step, interruption reason, and Gate reason.
- Exposed suspended-plan summaries to the world snapshot and dialogue/planning contexts.
- Full C++/UHT build passed on 2026-11-14.

## Previous Canonical-State Change

- Added canonical service phases independent of player posture and location.
- Added player service presence, physical pose, zone, table-area membership, and activity to the world snapshot.
- Made interactive dialogue, autonomous decisions, and proactive/social dialogue read the same snapshot model.
- Reused one captured snapshot inside an interactive request to avoid duplicate and potentially inconsistent
  observations.
- Removed the prompt rule that treated table-area presence as proof of sitting.
- Made `sit_opposite_player` require actual physical player seating.
- Preserved legacy fields and Blueprint-facing interfaces.
- Full C++/UHT build passed.

## PIE Checkpoint Definitions

Run `Cafe.Snapshot log` at these checkpoints and keep the relevant log lines:

1. Player enters reception: phase `reception`, present true, pose standing/walking, zone entrance.
2. Guidance starts: phase `guiding`, activity `following_npc`; pose must remain physical.
3. Player presses F to sit: phase `waiting_for_order`, pose `seated`, seated true.
4. Player leaves the seat: pose changes to standing/walking immediately; table-area or service-readiness flags
   must not make dialogue claim the player is still seated.
5. Order is delivered: phase `served` regardless of whether the player later stands.
6. Meal confirmation and completion: phases `meal_confirmation` then `post_meal`.
7. Ask the NPC to sit opposite while the player is standing: request must not start. Repeat while physically
   seated: it may proceed if an appropriate seat is available.

Also check ordinary dialogue, one autonomous decision, and one proactive/social utterance to confirm each context
reports the same phase/pose/zone combination.

## PIE Run 1 Results (2026-11-14)

`Cafe.Snapshot log` was not executed in this run. Evidence comes from the `[DialogueContext]` line written for
each player utterance (same phase/pose/zone fields). Times are log timestamps (UTC, 2026.11.13).

| Checkpoint | Time | Observed | Result |
| --- | --- | --- | --- |
| 1 Reception | 17:30:23 | phase `reception`, present, pose `standing`, zone `entrance` | Pass |
| 2 Guidance | - | no player utterance during guiding, no context captured | Not covered |
| 3 Seated | 17:30:45, 17:31:09 | phase `waiting_for_order`, pose `seated`, seated true | Pass |
| 4 Left seat | 17:34:50 | seated false, pose `standing`, in_table_area true, zone `Table_01` | Pass (table area did not imply seated) |
| 5 Served | 17:32:26, 17:33:29 | phase `served` | Pass |
| 6 Confirmation / post-meal | 17:34:50, 17:36:44 | `meal_confirmation` then `post_meal`; no regression to `reception` after standing | Pass |
| 7a Sit-opposite while standing | - | not attempted | Not covered |
| 7b Sit-opposite while seated | 17:32:26 | accepted verbally, NPC never sat | **Fail (not caused by snapshot change)** |
| Cross-context consistency | - | only dialogue context logs full state; autonomy logs decision only; social opportunity did not trigger | Not verified |

### Failure 7b: seat move failed because she was already at the seat

- Setup: order served, player seated at `Chair_01_B`. Autonomy plan `sit_with_player` (goal お客様とお話ししたい。)
  moved the NPC to the `Chair_01_A` stand point (X=-186, Y=140) and asked
  少しゆっくりお話ししたいのですが、向かいの席に座ってもいいですか？
- Input (17:32:26): player typed `请坐，谢谢`.
- Visible result: NPC replied お言葉に甘えて、こちらに座らせていただきますね。 and then walked to the counter
  without sitting. The player later asked why she left.
- Log excerpt (17:32:34, same frame): `ExecuteMoveAction Target=Chair_01_A` (same stand point) /
  `MovementMode changed: Idle` / `NPC queued move failed: Furniture Chair_01_A` /
  `Reserved seat not found for NPC`; 17:32:37 `[AutonomyPlan] cleared. Reason=plan_step_failed`.
- Cause (from code, consistent with the log): only one seat command was issued (an earlier "double command"
  guess was wrong). The seat sequence first moves to the seat stand point, where she was already standing. The
  navigation query returned no usable path, and furniture moves require a path, so
  `StartMovingToLocation` failed synchronously ("Scene target path failed", shown on screen only). The move
  failure released the seat reservation, so the following enter-seat step failed. Any move to the point she is
  already standing on had the same failure.
- Fix (2026-11-14, `NPCMoveToTableComponent.cpp`, built; exact scenario not yet reproduced in PIE):
  - If no path is found but she is within `AcceptanceRadius` (2D) of the target, treat it as arrival: set a
    one-point path so the next tick completes through the normal `FinishMoveToTable` success path. Logged as
    `[NPCMove] already at target`.
  - `FailMoveToTable` now writes `[NPCMove] move failed. Reason=... Target=... Message=...` to the log.
- Retest: let her invite herself (or ask while seated), answer 请坐, and confirm she sits at `Chair_01_A` and the
  seated conversation opens. Also confirm normal guide, delivery, and counter moves are unchanged.

### Fix: P plan panel flicker (2026-11-14, built; user confirmed fixed in PIE run 2)

- Symptom (reported by the user): the P plan panel flickers and jumps.
- Cause (from code): `UCafePlanPanelWidget::RefreshContent` ran every 0.2 s and cleared and recreated every
  `STextBlock`. New rows with `AutoWrapText` lay out unwrapped on their first frame and wrap on the next, so long
  lines and everything below them jumped five times a second.
- Fix (`CafePlanPanelWidget.h/.cpp` only): rows are created once and updated in place (text, color, font,
  padding only when changed; unused rows collapsed), and wrapping uses a fixed width
  (`PanelWidth - 2 * padding`) instead of `AutoWrapText`. Data source, refresh rate, hotkey and placement are
  unchanged.
- Retest: press P, watch for a few seconds while her plan and concerns change; text should update without
  flicker or vertical jumping. Press P again to close and reopen once.

### Minor observations (no acceptance impact)

- 17:36:12 standing up from `sofa01` after `post_meal` logged "meal completion confirmation started", but
  `ScheduleMealCompletionConfirmation` returned early because departure was already confirmed. Misleading log
  text only.
- 17:31:42-17:31:53 right after delivery, fixed lines お会計は800円です。 and ご来店ありがとうございました。 played
  while the player was still seated. Pre-existing scripted flow, not part of this change.
- VOICEVOX was offline; its connection errors are unrelated.

## PIE Run 2 Results (2026-11-14, log opened 02:48 JST)

Both fixes (7b move, P panel) were built for this run. `Cafe.Snapshot log` was again not executed; evidence is the
`[DialogueContext]` line per utterance plus the social-opening context. Times are log timestamps (UTC, 2026.11.13).

| Check | Time | Observed | Result |
| --- | --- | --- | --- |
| 2 Guidance | 17:50:03 | phase `guiding` (raw `WaitingForPlayerSeated`), pose `standing`, seated false, in_table_area true | Pass |
| 7a Sit-opposite while standing | 17:50:12 | local enforcement skipped (player not seated), LLM actions `[]`, she did not sit; reply お席に着きますね。 | Execution pass, **reply fail** |
| Sit-opposite while seated (direct request) | 17:50:47 | `sit_with_player` started, entered `Chair_01_A`, seated opening triggered | Pass |
| Sit-opposite while seated | 17:52:00 | `explicit sit request failed ... CanRun=false` (post-service bow, movement paused); reply お話ししましょう。 | **Fail (reply/execution mismatch)** |
| Sit-opposite while seated | 17:52:49 | during `organize_counter` plan: `Started=false`, no reason logged; reply もちろんです。お話ししましょう。 | **Fail (reply/execution mismatch)**; start-failure cause not yet investigated |
| Sit-opposite while seated | 17:53:16 | started and sat | Pass |
| Cross-context consistency | 17:50:47 / 17:51:03 | dialogue context and seated social-opening context both report `waiting_for_order`, seated, pose `seated`, zone `Table_01` | Pass (dialogue vs social) |
| 7b invitation path | - | an invitation was queued (17:51:45) but the player spoke first; no `[NPCMove] already at target` line | Not reproduced |
| P plan panel | 17:49:23 | user confirmed: no flicker or jumping | Pass |

Canonical-state acceptance: no context reported `seated` after the player stood; table-area membership never
changed pose; the phase did not regress to `reception` after standing; reception, order, delivery, cleanup and
seated-conversation flows ran.

### Failure: reply/execution mismatch

- Pattern: the strategy reply is spoken in the same frame the action is attempted. When local code rejects or
  fails to start the action, the reply has already promised it and no result reaches the dialogue. This violates
  D-003 ("A rejected proposal must not be described as if it executed").
- 7a case: the snapshot said the player was not seated, yet the LLM returned decision `sit_opposite_player`
  with no action and a reply that promised to sit (the LLM ignored state).
- 17:52:00 and 17:52:49 cases: the rejection came from transient local state (service bow; activity start
  failure) that the LLM could not know in advance.
- Plan: handle in the D-009 coordination work (validate or execute first, then let the reply reflect the real
  result), not as a separate patch. Open item: find why `RequestSitOppositePlayer` returned `Started=false` at
  17:52:49 (no reason logged).

## Natural-Play Regression Run 3 (2026-11-14, partial coverage)

Log: `Saved/Logs/LLMNPCPrototype.log`, PIE session opened 09:31 UTC; research log
`npc_agent_20261114_093156_8bd6a356.jsonl`. The P panel was left open. VOICEVOX / local STT / emotion-server
connection errors are unrelated.

| Check | Result |
| --- | --- |
| 1. Watering interrupted -> cleanup -> resume same plant | **Pass.** Plan #2 parked on `water_flower` for `Plant_02`; after the three-step table cleanup completed it resumed `Plant_02` (`ResumeAttempt=1`, `ResumeCount=1`) and completed the plan |
| 2. Fill the parked plan's plant -> abandon only that plan | **Not covered.** The parked target was `Plant_02`, but the player watered `Plant_01` after plan #2 had already resumed. No natural `target_no_longer_needs_water` abandonment occurred in this session |
| 3. Customer invitation reuses consent without a second question | **Partial.** The customer invited her while standing, sat before the reply returned, and she sat after one agreement with no visible second question. `seat_consent_granted` was recorded, but neither `seat_consent_reused` nor `permission question skipped` occurred, so the pooled-plan consent-reuse branch was not exercised |
| 4. Player stands during a seated conversation -> normal completion | **Partial.** The spoken request `你先去忙吧` produced `player_released_npc`; exit completed with `Interrupted=false`, `ExitSuccess=true`, and no new sit plan. The movement-key / `player_left_social_seat` branch was not exercised |
| 5. Resume start failure -> five-second retry cooldown | **Not covered.** No `plan_pool_resume_failed` event or `[PlanPool] resume failed` line occurred; `ResumeFailureCount` stayed zero |
| 6. Interrupt medium leisure -> not kept | **Not covered.** `phone_at_counter` finished before the first relevant interruption. The only `not kept` line was an `end_play` interruption of a preference plan, which is not this case |
| 7. Interrupt a preference or task-bearing plan -> suspended | **Pass.** Preference plan #1 was parked on service/player/embodied interruption; task-bearing plan #2 was parked with its `Plant_02` binding |
| 8. P panel open -> no repeated WaterResume diagnostics | **Pass.** One natural `[WaterResume]` line appeared for the one selected watering resume; no panel-driven flood occurred |

No plan-pool crash, corrupt record, incorrect target restoration, or score/breakdown mismatch was found. Plan #1
remaining ready in the pool after its score decayed below 30 is the current pre-LLM behavior, not a new regression.

## Next Action

1. The user chose to defer the three remaining exact natural-play branches: same-plant invalidation, pooled-seat
   consent reuse, and movement-key seated exit. They remain residual risks and are not recorded as passed, but no
   longer block the next stage.
2. The built and PIE-tested plan-pool / experiment-tool baseline has been committed before LLM arbitration.
3. Begin D-009 LLM arbitration with a dry-run path first; keep local feasibility gates authoritative and retain the
   current local decision as fallback. Do not enable LLM execution until its output validation and logs pass PIE.

## Acceptance Criteria

- No context reports `seated` after `UPlayerSeatComponent::bIsSeated` becomes false.
- Table-area membership never changes physical pose.
- Service phase does not regress to reception merely because the player stands up.
- Existing reception, order, delivery, cleanup, and seated-conversation flows still work.
- Persistent plans are not overwritten by explicit cleanup or a later plan.
- A resumed watering plan keeps its original plant target; a completed or missing target invalidates only its
  owning plan.
- Pool capacity stays at three, pure leisure interruptions do not fill it, and every suspend/select/abandon event
  appears in the research log and P panel.
- A normally ended seated conversation completes `sit_with_player`; a failed resume waits the retry interval and is
  not counted as a resume; logged scores always match their breakdown.
- Any failure is recorded with the exact input, visible result, and matching log excerpt before code changes resume.

## Do Not Change Yet

- Memory, emotion, boredom, energy, concern, or recall formulas.
- Plan-generation frequency or action library.
- Blueprints, animations, character assets, or seat offsets unless a failing checkpoint proves they are involved.
