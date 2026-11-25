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
