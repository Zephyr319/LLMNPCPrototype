# Accepted Design Decisions

Updated: 2026-11-14 JST

## D-001: Actors and Components Own Gameplay Truth

The world snapshot is a read model captured on demand. Do not create a second writable state table that must be
synchronized manually.

## D-002: Keep Workflow, Posture, Position, and Activity Separate

Service phase describes where the cafe workflow is. Pose describes the player's body. Zone describes location.
Activity describes what the player is doing. One fact must not be inferred from another when an authoritative
source exists.

## D-003: Local Authority, LLM Semantic Judgment

Local code enforces physical feasibility, service/safety rules, occupied resources, and final execution. The LLM
interprets context and proposes dialogue, plans, appraisal, and expression. A rejected proposal must not be
described as if it executed.

## D-004: Planned and Expressive Behavior Are Separate Layers

Task continuity is handled independently from face, gaze, gesture, voice style, and later humming. Compatible
expression may accompany a task; an incompatible expression must be repaired, delayed, or rejected explicitly.

## D-005: Prefer Event-Driven LLM Calls

Continuous local values update without an LLM call. Invoke the LLM for meaningful context change, conversation,
new planning, interruption interpretation, or memory appraisal, not on a fixed short timer.

## D-006: Preserve Existing Blueprint Contracts

Additive C++ changes should retain legacy Blueprint-visible fields and events unless a migration is explicitly
planned and tested.

## D-007: Research Scope

The present contribution is the coordination and evaluation of task continuity and embodied response during
player intervention. Do not dilute the evaluation by adding VR or a large unrelated action library before the
core mechanism is stable.

## D-008: Handoff Discipline

The code plus `PROJECT_STATE.md`, `CURRENT_TASK.md`, and this file are the cross-agent source of truth. Update the
current task after meaningful work; update stable documents only when accepted architecture changes. Preserve the
dirty working tree and never erase another agent's unrelated changes.

## D-009: Suspended-Plan Arbitration - Local Gate, Scores as Evidence, LLM Decides

When one or more plans are suspended, local code only determines feasibility: invalid (goal gone),
blocked (service forbids it now), steps broken (goal valid, steps unusable), or ready. Only an invalid
plan is abandoned locally. Concern scores are evidence and produce a local default suggestion; they no
longer drop a plan by threshold. The LLM chooses resume, keep suspended, abandon, or replan for each
plan within the options the gate allows, may override the scores, and every override is logged. An
out-of-range or failed LLM answer falls back to the local default. The LLM call is skipped only when
there is a single ready plan and the local default is also "resume". The pool has a small fixed capacity.

Allowed outcomes per gate (refined 2026-11-14): Invalid = none (abandoned locally); Blocked = keep suspended /
abandon; StepsBroken = replan / keep suspended / abandon; Ready = resume / keep suspended / abandon. Replan means
"the goal is still worth finishing but the current steps can no longer be executed", so it is allowed only for
StepsBroken; a Ready plan that should wait is kept suspended. An answer outside these sets is rejected as a whole
(`outcome_not_allowed`) and the local default is used; it is never repaired into another outcome. Reason: in the
pre-experiment the model without scores labelled 3 of 20 Ready plans "replan" (pre-experiment semantic ambiguity
that led to this explicit rule; not a final experimental result).

Execution refinement (2026-11-14): experiment-only execute applies a validated whole-pool result only after a second
full context preflight. Stale / changed-context answers never execute a fallback. Same-context transport or validation
failures execute the saved local default. Any result containing replan cancels the whole operation until real replanning
exists. Keep / abandon are applied before a single resume; resume uses the production start / failure-cooldown path.

Status: partially implemented. The three-entry pool, per-plan feasibility gates, concern evidence, temporary local
resolver, scenario injector and validation helpers are implemented and PIE-tested. LLM / hybrid dry-run is implemented
and rule-validated (39/39). Experiment-only execute v1 is built and passed its PIE regression (12/12);
replan execution and integration into normal play are not implemented, so normal play still uses the temporary local
resolver.


## D-010: Experimental Current-Step Finish Convenience (2026-11-16)

For the isolated paused-action experiment, replace progress credit with a signed remaining-time term
`G(t)=40*(3-t)/(3+t)`. Use the live paused queue work time; never interpret an unknown duration or a
not-started customer task as zero remaining work. Keep commitment, remaining-task bonus and decay.
Capture scores once at pause so model/simulated latency does not change that decision's evidence.
This score is advisory and its three-second zero point is not a hard interruption gate. Local experimental
selection compares old versus customer scores; ties give the customer priority. Finishing means completing
only the current activity step, then suspending remaining old steps. Record cleanup/return overhead
separately; unknown estimates stay unknown. Normal gameplay and prior v3/v4 experiment scoring remain
unchanged. Real LLM integration and score visibility for the next llm/hybrid comparison are deferred.

## D-011: Step-Switch Model Arbitration Uses an Evidence-Pack Boundary (2026-11-16)

For the paused-step experiment, llm and hybrid receive the same versioned shared context
(`step_switch_context_v1`, prompt `step_switch_prompt_v1`): paused-not-finished current step, plan goal and
steps, customer goal and fixed utterance, both options' real effects, local gates; no scores and no exact seconds.
hybrid additionally receives only `local_evidence` (scores, parts, local suggestion, uncertainty note). Results
compare evidence packs, not the score alone. Output is one step-level choice with strict enum/type validation.
Same-context failures fall back to the local suggestion frozen at the pause; stale replies never execute.
Status: implemented in code; build, offline injection and PIE not yet run.


## D-012: Normal-Play Customer Deferral Reuses the Step-Switch Local Score (2026-11-30, user approved)

In normal play, when an LLM strategy reply requests a customer action while Sumiha is still performing an ordinary
queued task step of her active plan, local code scores "finish this step first" with the D-010 formula: the old plan
with G(t) from the live remaining work time versus a not-started medium-commitment task with no finish credit;
equality favors the customer, unknown remaining time never defers. If finishing wins, the action is held, a fixed
line 「少々お待ちください。こちらを済ませたら、すぐに参ります。」 is queued after the reply (no extra LLM call), and at the
step boundary the remaining steps are parked (or the plan completes) before the held action is dispatched. A timeout
(remaining + 6 s) or any other interruption dispatches it; a newer player request or teardown drops it. Experiments
(step-switch phase, non-regression plan-pool runs) are excluded; `Cafe.CustomerDeferral 0` disables it, and should be
used for research runs that must match earlier behavior. LLM prompts, scores and the experiment code are unchanged.
Events: `customer_deferral_scored|cancelled|dispatched`. Status: implemented in code; build and PIE not yet run.
Amendment (2026-11-30, user approved): the same local score now also runs when the LLM embodied policy for a preserved
task step arrives. If finishing wins, stop/transition/soft_pause becomes continue (local feasibility overrides the
body policy, D-003), so the step survives until a customer action in that reply can be held. Prop/gesture conflicts
can still force a transition.
Amendment (2026-12-09, user requested for the demo): normal play uses a tunable zero point N for the finish convenience,
`40*(N-t)/(N+t)`, CVar `Cafe.CustomerDeferral.NeutralSeconds` (default 6; 3 reproduces the D-010 value). Reason: with
LLM reply latency (~6 s) and 12-17 s watering, the 3 s window was too narrow to show the difference. Step-switch and
plan-pool experiments keep the frozen 3 s formula; their data and prompts are unaffected.

## D-013: Customer-Requested Tasks via request_task (2026-11-30, user approved)

The interactive strategy prompt gains one action, `request_task` with item `water_plant` or `tidy_area`, plus rules:
accept an explicit watering request only when the new context field `plants_needing_water` is non-empty, accept an
explicit tidy request outside State served (served keeps clean_table). Local code (`RequestPlayerTask`) validates and
creates a medium-commitment plan (`water_flower`, or `inspect_table_area` + `tidy_table_area`; served -> existing
customer-table cleanup), parking any unfinished plan. Rejections speak a fixed line. This changes the player-dialogue
prompt; experiment prompts (D-009/D-011) are unchanged. Status: implemented in code; build and PIE not yet run.

## D-014: Demo Research-Mode Switch (2026-12-01, requested for presentation comparison)

`Cafe.ResearchMode` (default 1 = ON; F9, pause-menu button, or console) switches this study's two judgments for live
comparison. ON = current normal play: judgment 1 is the D-012 finish-this-step deferral, judgment 2 is the plan-pool
local gate (an already watered target is Invalid and abandoned); new: when that abandonment happens and the player
added water after the plan was suspended, a fixed line thanks the player. OFF = control: no deferral (customer always
first, cut the step now) and the pool resumes the most recently suspended plan as it was: no concern score, keep
threshold, rival competition or goal re-check; for a stale watering plan the "needs water" world-state, scene-target,
target-validity and binding filters are bypassed (recorded plant only), so she waters the full plant again (one loop).
Service/physical gates (service state, player release, missing/reserved plant) still apply in OFF (D-003). Only normal
play is affected: step-switch / plan-pool experiments and validation runs ignore the switch; scores, prompts and
experiment code are unchanged. Lines are fixed text (no LLM), spoken only after the matching local decision.
A top-left Slate badge (viewport content, so it appears in Pixel Streaming) shows mode, current step remaining time and
the latest judgment note. Status: implemented and built 2026-12-01; PIE not yet run.

## D-015: Judgment-Mode Switch for the LLM / Local Division of Labour (2026-12-28, user requested)

`Cafe.JudgmentMode` selects who decides judgment 1 in normal play: demo (default, D-012 unchanged), A/B/C (LLM decides with
dialogue / raw state / raw state + score), D (LLM sets the request weight, local score decides), E (fixed weight, local).
She keeps working during the reply; the model is shown the work expected to be left when it arrives, local scoring uses the
work really left (amended the same day after PIE: freezing looked like a hang; `Cafe.JudgmentFreeze 1` keeps it for controlled runs). All five
use the same formula, zero point, reply-wording rule and fixed waiting line; the judgment is a field of the existing reply
request. Comparisons: A-B value of state, B-C value of the score, E-D value of LLM-set weights, B-D who should decide
(B-D also differs in what the LLM sees). Invalid output falls back to the fixed-weight result and is logged. Judgment 2 and
the frozen D-009/D-011 experiments are unchanged. Status: built and unit-tested; PIE not yet run.
