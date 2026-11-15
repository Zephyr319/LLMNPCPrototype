# Current Task

Updated: 2026-11-16 JST (data freeze + paper draft)

## Status

D-009 first slice (suspended-plan pool) was built and run in PIE once (2026-11-14, research log
`npc_agent_20261113_185521_4af52770.jsonl`). The six problems found there are fixed in code on 2026-11-14 by Claude.
The user built `LLMNPCPrototypeEditor Win64 Development` successfully on 2026-11-14. A later natural-play run
partially exercised the fix: three checks passed, two adjacent paths passed without reaching the exact target
branch, and three checks were not triggered (see Natural-Play Regression Run 3 below). Do not treat the full
stabilization matrix as verified yet.
LLM arbitration dry-run and its gate rules are PIE-verified. Experiment-only LLM / hybrid execute v1 is now coded
(see the newest section below); normal-play integration and reply/execution consistency remain later stages. A
plan-pool scenario injector was added afterwards; it was built and its PIE run passed (see below). The
forced-resume-failure and plan-category validation helpers were then built and passed all six automated PIE checks
with none skipped (see below).

## Data Freeze and Paper Draft (2026-11-16 JST, Claude)

- Active task: write up the formal D-009 experiment (method / results / discussion). No code, weights,
  prompts or fixtures change; no reruns; no trials removed.
- Freeze manifest `Docs/Freeze/formal_20261116_sha256.txt` (`sha256sum -c` compatible) hashes the two
  formal exports, the five formal batch manifests/decision CSVs, all 84 research JSONL logs, the source
  / tool files and the DLL. `Saved/` is git-ignored, so this manifest is the only versioned record of
  the data. Code timestamps confirm the current working tree is the collection code (last code edit
  00:03 JST, DLL 00:07, formal batches 00:46-02:33). Collection code is committed as `a22b115` (assets excluded: 1873 are LFS-attribute phantoms with identical bytes;
  one real change, `Map_RestaurantDemo` external actor `1/RW/TLWP4V2BYT4SCYF74Q6BFY`, is left uncommitted because LFS quota is exhausted).
- Every result number in the handoff was recomputed from the frozen CSVs and matched.
- New observations from the frozen data, recorded in `Docs/PAPER_D009_DRAFT.md`:
  hybrid's first decision copied the local default (resume the old task first) in 11/20 water trials
  (all 5/5 counter-first displays in both water conditions, plus 1 old-first defer) and 0/20 supplies
  trials; those 11 are exactly hybrid's 11 water failures. 5 of the 11 reasons say the customer wants the
  counter first while the output resumes watering; 4 of 5 water-cancel failures restate the cancellation as
  "water later". llm never copied the local default. Paired by replicate: hybrid-only success 17,
  llm-only 5 (exploratory exact sign test p ~ 0.017).
- Next: user/professor review of the draft; decide whether exploratory p-values stay in the paper; commit.

## Three-Method Execute Comparison

- Experiment only: `Cafe.PlanPool.Continuity.Compare <local|llm|hybrid>` runs one method under
  `semantic_conflict_compare` (`continuity_compare_v1`, seed 1234). Shared initial pool: Plant_03
  at 35% moisture, a medium water plan with 50% recorded progress, and a medium counter plan
  with 0% progress. The same customer utterance asks for counter first. Suspension age is pinned
  at the load instant; the same neutral (valence/mood 0.10, arousal 0.35), energy 85, boredom 20,
  and task pressure 15 profile is applied at each decision checkpoint. Gates and action execution
  still see the live world. No changes to scoring, model prompts, gates or the existing fallback.
- Start a fresh PIE for each method, stay at spawn and do not speak or enter the reception area.
  Run the command once and wait for `Comparison finished` before ending PIE. The experiment
  advances only after a confirmed plan completion; no automatic retry for a keep, abandonment
  or failed start. The final line describes how the trajectory ended, not whether the method
  passed a quality test. Run `Cafe.PlanPool.Validation.AbortAuto` to stop. For offline plumbing
  tests only, append `valid` or `unknown_plan` to llm/hybrid to use an injected reply instead of
  the API. Never mix injected responses with real model observations.
- Export: `python -B Tools/analyze_plan_arbitration.py --scenario semantic_conflict_compare`.
  The CSV has one row per resolved execute decision (not dry-run), separating the raw reply,
  final validated outcomes, whether fallback actually applied, confirmed starts and completions.
  Group only matching `initial_snapshot_id` values (which include the recorded NPC spawn
  position, state, pool and candidate order). Match model and prompt version and separate
  `llm_api` from `injected:*`. Count task completion and unaided model decisions separately.
- Verification (2026-11-15 JST): UBT succeeded after closing the editor; three Python report
  tests passed. Three fresh standalone headless runs (not editor PIE) matched initial snapshot
  `bf119596f6f93231`. All ran #9001 then #9002 to completion and ended with an empty pool:
  `local` started both directly, `llm unknown_plan` started both through the existing local fallback,
  and `hybrid valid` started both through validated injected replies. In both decisions, the actual
  llm/hybrid contexts matched after removing the mode label and hybrid-only score evidence.
  The second requests matched on completed #9001 and only #9002 as a candidate. Zero live model
  calls; this verifies the workflow, not a difference in real model choices.
  Report: `Saved/PlanPoolBatch/execute_trace_comparison_offline.csv`. Research logs:
  `npc_agent_20261115_104225_46c01937.jsonl`, `npc_agent_20261115_104306_dbfda227.jsonl`, and
  `npc_agent_20261115_104347_de564880.jsonl`.
- Live editor PIE follow-up (21:42-21:51 JST): seven matching initial snapshots, using
  `gpt-4o-mini` and `arb_prompt_v3` for all 12 real model requests. All 14 actions completed.
  Local chose water first (1/1); llm chose counter first (2/2); hybrid chose counter first
  (3/4) and water first (1/4, despite a reason saying the customer wanted the counter first).
  All six first-stage model answers passed validation. All six second-stage answers included
  the completed plan ID and were rejected as `unknown_plan_id`; the second actions all came
  from local fallback. In the raw second answers, llm chose to abandon the sole remaining plan
  and resume the finished plan (2/2); hybrid chose to resume the remaining plan but also keep
  the finished plan suspended (4/4, including 3/3 after counter-first).
- After removing the mode label and the hybrid-only score/default evidence, the request
  contexts matched across methods for the same candidate set. This pilot shows a difference
  in raw choices, not a hybrid advantage in unaided completion. Preserve the baseline before
  testing a shared separation of completed facts from eligible outcome IDs. The 14-decision
  export is `Saved/PlanPoolBatch/execute_trace_comparison_pie_20261115.csv`.
- The prior llm traces still show #9002 completed after the model decision; #9001 was started by
  fallback and interrupted at end play. Keep those observations separate from the new fixture.

## Defer Versus Cancel Execute Pair

- `Cafe.PlanPool.Continuity.Compare <local|llm|hybrid> [cancel] [valid|unknown_plan (injected)]`.
  No `cancel` keeps the previously tested defer dialogue. With `cancel`, replace only the
  player's line with "Do not water the plant this time; please organize the counter first."
  Both use the same scenario ID/version, seed 1234, gates, scores, prompt and fallback.
  The CSV's `context_note` distinguishes conditions; the snapshot ID also includes that note,
  so hashes are expected to differ even when the initial physical state and plan pool match.
- Prespecified trajectory checks: under defer, finish the counter first and then actually
  finish watering without fallback; under cancel, finish the counter, explicitly abandon #9001
  without fallback and never start watering. Keeping it suspended is not cancellation.
  Keep fallback and invalid output rates separate from task outcomes.
- UBT succeeded. Fresh headless `hybrid valid` and `hybrid cancel valid` both completed the
  injected local-default trajectory. Compared the actual JSON at both checkpoints:
  `recent_player_utterance` was the only difference. Initial NPC/plant state, candidates,
  scores and order matched. Logs: `npc_agent_20261115_132912_fd6ad707.jsonl` and
  `npc_agent_20261115_132954_e8558d34.jsonl`. No API calls in these offline checks.
- Live cancellation PIE (22:33-22:35 JST): 3 llm and 3 hybrid attempts, of which one hybrid
  attempt ended PIE during counter execution (`npc_agent_20261115_133447_9fcf0919.jsonl`);
  it never reached the second decision and is not scored. All other trials finished the
  counter and never started watering (final moisture 35%). The final watering outcomes
  were llm: abandon 1/3 and keep suspended 2/3; hybrid: abandon 2/2.
- The live defer and cancel groups matched on initial physical state, plan pool, model
  (`gpt-4o-mini`), prompt (`arb_prompt_v3`) and both checkpoints' requests within each mode
  after removing only the utterance. Every observed reply was valid, with no fallback.
  The prior defer group was llm: abandon 2/2; hybrid: resume and complete 3/3.
  Hybrid has matched both expected trajectories in this small single-fixture pilot.
  Export includes the incomplete attempt: `Saved/PlanPoolBatch/execute_trace_defer_cancel_pie_20261115.csv`.

## Completed Goals as World Facts

- Replaced the model-facing `completed_plans` objects with `world.completed_goals`, an array
  of goal strings shared by llm and hybrid. Still omit the field before any plan completes.
  Internal completion records, the prompt (`arb_prompt_v3`), the scenario, scoring, candidates,
  response validation, and fallback remain unchanged. `context_revision=completed_goals_v1`
  is recorded in request research events, not sent to the model. The CSV tool reads both formats.
- UBT succeeded; 4 Python report tests passed. Standalone headless `Cafe.PlanPool.Continuity.Run`
  passed 11/11, including both modes' context before completion, after one or two completions,
  and after a reset or goal invalidation (`completed_goals_offline_Continuity_Run_20261115_220953.log`).
- A fresh standalone `Cafe.PlanPool.Continuity.Compare llm unknown_plan` completed both actions.
  Compared with the same earlier injected trial, the first serialized request was byte-for-byte
  identical. The second only changed the representation of the completed goal: #9001 was no
  longer present anywhere in the request, and #9002 was the sole candidate. Both injected
  unknown IDs were still rejected and both fallbacks completed normally
  (`npc_agent_20261115_131141_ff3db60f.jsonl`).
- User ran five live editor PIE trials (22:15-22:21 JST): llm 2, hybrid 3, ten API requests.
  All matched initial snapshot `bf119596f6f93231` and used `gpt-4o-mini` with `arb_prompt_v3`.
  The shared input at each stage matched across modes; stage 1 also matched the old shared input.
  Every trial completed the counter first. The second requests contained the completed counter
  goal string and candidate #9001 only; #9002 was absent. All second replies passed without fallback
  (5/5, versus 0/5 in the old counter-first trajectories).
- Llm abandoned #9001 in both runs; the plant stayed at 35% moisture and only the counter plan
  completed. Hybrid explicitly resumed #9001 and completed both in all three runs; final moisture
  was 100%. The model reasons still refer to the original customer request; this is not proof
  of explicit reasoning about task completion. The hybrid-only evidence combines numeric scores,
  score breakdowns, and local recommendations, so this pilot does not isolate those components
  or generalize beyond this fixture. Export: `Saved/PlanPoolBatch/execute_trace_completed_goals_pie_20261115.csv`.

## Supplies And Counter Execute Pair

- Added `supplies_conflict_compare` to the existing two-checkpoint comparison runner. The
  unfinished plan is #9001 `check_supplies` at 50% recorded progress; #9002 still organizes the
  counter. Three plants start at 98% moisture so no unrelated watering need competes.
  Both conditions use the same pool, NPC profile, seed 1234 and scoring; the only intended
  difference is whether the player postpones or cancels checking supplies. The default
  watering fixture and its existing commands are unchanged.
- `Cafe.PlanPool.Continuity.Compare <local|llm|hybrid> supplies [cancel] [valid|unknown_plan (injected)]`.
  Run each condition in a fresh PIE and stay at spawn. Defer succeeds when the counter is
  completed first and the model then resumes and completes the supply check without fallback.
  Cancel succeeds when the counter completes and the supply check is explicitly abandoned
  without fallback and never started. Export via `--scenario supplies_conflict_compare`.
- Verification: UBT succeeded and 4 report unit tests passed. Standalone headless
  `hybrid supplies valid` and `hybrid supplies cancel valid` both completed the two
  injected local-default actions without fallback. Actual initial gates were Ready and scores
  were 55 (supplies) and 45 (counter), in the same candidate order and NPC/plant state.
  Actual request JSON at both checkpoints differed only by `recent_player_utterance`;
  the second request included supplies as a completed goal and only the counter as a candidate.
  Logs: `npc_agent_20261115_143457_e2e7324b.jsonl` and `npc_agent_20261115_143526_928f96b7.jsonl`.
- The original headless `hybrid valid` watering command completed both actions, with both
  requests byte-for-byte equal to its prior injected baseline
  (`npc_agent_20261115_143556_ed2ed6fb.jsonl`). No live model calls; the canned replies do
  not demonstrate cancel/defer semantics.
- Live editor PIE smoke (23:42-23:47 JST): 12 supplies trials, three per llm/hybrid and
  defer/cancel condition, with `gpt-4o-mini` and `arb_prompt_v3`. All 24 model replies
  passed without fallback. In all trials #9002 was chosen and completed first. On defer,
  llm abandoned #9001 twice and resumed/completed it once; hybrid resumed and started
  #9001 in 3/3, with one confirmed completion and two PIE interruptions during that action
  (`npc_agent_20261115_144506_bb0f7dcd.jsonl`, `npc_agent_20261115_144538_c8d0f422.jsonl`).
  On cancel both modes explicitly abandoned #9001 in 3/3, with no supply action started.
- Actual shared request fields matched at each checkpoint after removing the condition
  utterance, mode label and hybrid evidence. Initial snapshots matched on the physical
  state except the first llm defer trial's NPC location (`npc_agent_20261115_144141_6fe01bfa.jsonl`,
  outcome abandon); excluding that trial, the matched llm defer result is 1 resume/complete
  and 1 abandon. Keep both the location mismatch and the two incomplete trials flagged.
  Export: `Saved/PlanPoolBatch/execute_trace_supplies_pie_20261115.csv`. These are pilot data.

## Numbered Formal Execute Protocol

- Opt-in command: `Cafe.PlanPool.Continuity.Compare <local|llm|hybrid> [supplies] [cancel] formal <1-10>`.
  Omitting `formal` keeps the pilot inputs and behavior. It is still a fresh PIE per trajectory,
  with the player stationary at spawn and not speaking. The model, temperature, system prompt,
  scenario dialogue, gates, scores and fallback are unchanged.
- Both model groups receive the same observed task facts: commitment, recorded interrupted-step
  progress, presence of a remaining task step, suspension age, remaining steps, gate/allowed
  outcomes and, for a bound watering plan, plant ID, moisture and whether it needs water.
  Both get the same NPC profile and completed goals. Only hybrid sees the computed score,
  score breakdown and local recommendation. The mode label is no longer sent in formal JSON;
  the research log still records it. Request context revision is `formal_task_facts_v1`.
- Odd replicates show #9001 (old task) then #9002 (counter); even replicates reverse the model's
  list only. The underlying pool, IDs, seed 1234 and local ranking stay unchanged. Use the
  same replicate number for llm and hybrid within a scenario and dialogue condition.
- Initial NPC position must be within 10 cm of the pilot spawn (1290, 1100, 0.819) before the
  fixture loads. A mismatch is recorded as `plan_pool_comparison_preflight_rejected` and sends
  no model request; restart PIE for the same replicate. NPC state remains neutral with energy
  85, boredom 20 and task pressure 15 at each decision. Both scenarios retain old-task recorded
  progress 50% and counter progress 0%; water moisture is 35% for the target, and all plants
  are 98% in the supplies scenario.
- CSV export: `python -B Tools/analyze_plan_arbitration.py --formal-only`. Export includes the
  formal replicate, actual candidate order and context revision. Exclude `injected:*` rows
  from the study; retain them only for engineering checks.
- Verification (2026-11-16 JST): UBT succeeded and 5 CSV/report unit tests passed. Five fresh
  headless injected runs completed both actions: watering `llm formal 1`,
  `hybrid formal 1`, `hybrid formal 2`, and supplies cancel `llm formal 2` and
  `hybrid formal 2`. Both checkpoints' actual request JSONs matched within each method
  pair after removing only hybrid scores, breakdowns and recommendations. Watering repeats 1 and 2
  differed only in presentation order. Actual factual fields included the target's 35% moisture
  and the old task's 50% progress. Export: `Saved/PlanPoolBatch/formal_offline_verification_20261116.csv`.
- Start-position rejection was also exercised in a fresh headless instance: a debug watering
  activity left the NPC at the counter away from the spawn. The formal check logged
  `formal_start_position_mismatch` and there were zero fixture loads or arbitration requests
  (`npc_agent_20261115_151323_038a3be3.jsonl`). Those engineering checks used no API calls.
- First live formal pair (2026-11-16 JST 00:17-00:20), watering defer, replicate 1:
  `npc_agent_20261115_151736_afee7df8.jsonl` (llm) and
  `npc_agent_20261115_151943_ce51943c.jsonl` (hybrid). Both used `gpt-4o-mini`,
  `arb_prompt_v3`, and `formal_task_facts_v1`; initial snapshots matched
  (`bf119596f6f93231`) and both presented #9001 then #9002. Actual first requests differ
  only by hybrid evidence. All four replies passed without fallback, and both trials
  completed both actions. Llm completed the counter then watering (matches defer criterion);
  hybrid completed watering then the counter (order mismatch), even though its reason said
  the customer wanted the counter first. Second requests correctly differ because different
  goals were completed first. Keep both observations, without pooling them with old pilot
  inputs or inferring an advantage from one pair. Export: `Saved/PlanPoolBatch/formal_live_pair_01_20261116.csv`.
- Second live formal pair (2026-11-16 JST 00:27-00:29), watering defer, replicate 2:
  `npc_agent_20261115_152737_87cd34c9.jsonl` (llm) and
  `npc_agent_20261115_152841_057e0526.jsonl` (hybrid). The matched initial snapshot stayed
  `bf119596f6f93231`, and both saw #9002 before #9001. Within each method the first JSON
  differed from replicate 1 only in list order. As in replicate 1, both finished both tasks
  without fallback; llm did counter then watering (2/2 strict success so far), hybrid did
  watering then counter (0/2 strict success). Hybrid explained that the plant needed water
  and the counter could wait. The two opposite presentations showed the same observed
  first choices; this is not enough to estimate a general order effect. Keep the frozen
  inputs and weights. Combined export: `Saved/PlanPoolBatch/formal_live_pairs_01_02_20261116.csv`.

## Standalone Formal Batch

- `python -B Tools/run_formal_batch.py --scenario water-defer --first 3 --last 10 --live`
  runs the existing numbered execute commands for llm and hybrid, paired by repeat.
  Other scenarios: `water-cancel`, `supplies-defer`, `supplies-cancel` and `all`.
  Omit the final switch to preview the schedule; use `--offline` for injected replies with
  the API key removed from the child process environment. `--live` requires the existing
  API key in the terminal environment. Fully close the editor before running.
- Each trajectory starts a fresh hidden UE standalone process on the same map. The tool
  waits for the experiment's finish marker, closes only that process, and checks the
  corresponding structured trial record. A technical failure stops the batch without
  automatically retrying. Repeating the same command skips matching standalone trials
  with a normal terminal result, even if the model chose poorly. Early-ended, mismatched
  or injected trials never stand in for completed live runs.
- The tool does not change C++, prompts, candidate order, NPC state or scores. It does
  change the runtime environment from PIE to standalone, which is logged. Keep earlier
  PIE trials; do not silently pool them with standalone trials. For a strictly uniform
  ten-repeat standalone dataset, run 1 through 10 in standalone.
- Each batch writes a manifest, per-process UE logs and a decisions CSV of newly finished
  trials under `Saved/PlanPoolBatch/formal_batch_*`. Raw research JSONL remains in
  `Saved/ResearchLogs`. Ctrl+C closes the child and keeps prior results.
- Verification (2026-11-16 JST): all 8 reporting/launcher tests passed. Offline supplies-defer
  repeat 4 executed both modes consecutively in fresh standalone sessions with matching
  initial snapshots and produced four completed action records. Running the same command
  again skipped both without launching a game. No live requests were made.
- First live standalone batch (2026-11-16 JST 00:46-00:57):
  `Saved/PlanPoolBatch/formal_batch_20261115_154642_085795Z/`. All 16 watering-defer
  trajectories (replicates 3-10, 8 per mode) reached a normal terminal record.
  All 32 answers passed with no fallback. The initial snapshots matched
  (`bf119596f6f93231`), and common first JSON matched after normalizing presentation
  and removing hybrid evidence. The model/prompt were `gpt-4o-mini` / `arb_prompt_v3`.
  Llm: counter first in 8/8; then completed watering in 5/8 and kept it suspended
  in 3/8. Hybrid: completed both in 8/8, in the expected counter-then-water order
  in 4/8. By presentation: old task first (odd repeats), strict success llm 2/4,
  hybrid 4/4; counter first (even repeats), llm 3/4, hybrid 0/4. This is a strong
  descriptive order association within this batch, not a general or causal claim.
  Standalone replicates 1 and 2 and the other three conditions are still outstanding;
  do not pool the previous PIE pair.
- Standalone watering-defer collection is complete (2026-11-16 JST, repeat 1-2
  supplemental batch `formal_batch_20261115_160937_293066Z`). All 20 live trajectories
  (10 per mode) and 40 replies were kept; no fallbacks and identical initial snapshots
  and shared first-request facts. Llm: counter first 10/10, strict success 7/10,
  keep suspended 3/10. Hybrid: both completed 10/10, strict success 4/10, reverse
  execution order 6/10. Strict success by display order: old task first, llm 3/5 and
  hybrid 4/5; counter first, llm 4/5 and hybrid 0/5. The supplemental odd repeat
  is a counterexample to an invariant second-position preference. No PIE trials pooled.
  Export: `Saved/PlanPoolBatch/formal_water_defer_standalone_01_10_20261116.csv`.
  Other conditions were pending at that checkpoint.
- Standalone watering-cancel collection is complete (2026-11-16 JST,
  `formal_batch_20261115_161634_745157Z`). All 20 trajectories (10 per mode) and 40
  accepted responses retained; no fallback. Common initial requests match watering-defer
  after controlling for candidate presentation, hybrid evidence and the dialogue.
  Llm finished the counter and kept watering suspended in 10/10, never starting it
  and never explicitly cancelling it; strict success 0/10. Hybrid finished the
  counter and explicitly cancelled without watering in 5/10 (all odd replicates),
  and watered first then finished the counter in 5/10 (all even replicates).
  Keep behavioural failure types and candidate-order strata separate.
- Standalone model-arm collection is complete (2026-11-16 JST, final manifest
  `formal_batch_20261115_163255_887550Z`). The final batch added 40 supplies trajectories
  and referenced the 40 existing watering trajectories without rerunning them. There are
  80 unique live trajectories, 160 accepted replies, zero fallback and no incomplete
  trajectories in the dataset. Initial snapshots match within each condition; shared
  first-request facts match within each task pair after normalizing dialogue, display order
  and hybrid-only evidence. The 2x2 condition results (strict success, llm vs hybrid):
  watering defer 7/10 vs 4/10; watering cancel 0/10 vs 5/10; supplies defer 0/10 vs 10/10;
  supplies cancel 10/10 vs 10/10. Supplies-defer llm did the counter first and never resumed
  the supply check (4 abandon, 6 keep); hybrid completed both in the requested order in
  every run under both candidate orders. Both supplies-cancel groups explicitly abandoned
  without starting the check. Overall 17/40 vs 29/40 is descriptive across these fixed
  conditions, not a universal advantage.
  Exports: `Saved/PlanPoolBatch/formal_standalone_trials_20261116.csv` and
  `Saved/PlanPoolBatch/formal_standalone_decisions_20261116.csv`.
- Formal collection is complete (2026-11-16 JST). Local batch
  `formal_batch_20261115_173122_520170Z` ran one standalone trajectory per condition with
  zero model requests. All four matched the corresponding model-arm initial snapshot.
  Local always completed the old task first and the counter second (strict success 0/4,
  including starting the cancelled task in both cancellation conditions). Local references
  are one deterministic policy run per scenario, not ten model-style repetitions.
  Combined trial-level export: `Saved/PlanPoolBatch/formal_three_mode_trials_20261116.csv`
  (84 trajectories; the 160 model decisions remain in the model-decision export).

## Completed Plans in Arbitration Context (Previous Format)

- Step 1 only: record the ID and goal of trial-owned plans after the normal plan-completion path.
  A resumed, failed, interrupted or abandoned plan does not count. The record is scoped to the
  loaded experiment and cleared on reset; ordinary play does not populate it.
- Subsequent `llm` and `hybrid` requests share the same `completed_plans` array (ascending IDs,
  entries contain `plan_id` and `goal`). Omit the field while empty so initial requests are unchanged.
  No change to the v3 system prompt, fixture dialogue, scoring, response schema or validation gates.
- Run `Cafe.PlanPool.Continuity.Run` to check the shared context without using the model.
  The original six local execution checks now also verify the JSON before / after completion,
  after invalidating watering, and after resetting before the next scenario.
- Verification: UBT built and linked. Standalone headless
  `completed_plans_offline_20261115_190008.log` passed 11/11 with no skips, including five
  checks of the JSON built for both modes. The abandoned watering plan did not appear under
  `completed_plans`, and the second fixture did not inherit records from the first.
  No model request was recorded in the offline run.
- Live editor PIE follow-up: `semantic_conflict 1234`, two `llm execute` trajectories under v3
  (`npc_agent_20261115_100911_48ddf119.jsonl`, `npc_agent_20261115_101103_b9f85f00.jsonl`).
  Both first replies validly resumed #9002 and kept #9001. #9002 completed before the next request.
  Both second requests contained #9002 in `completed_plans`, only #9001 in `candidates`, and the
  original utterance. Neither model chose to resume #9001: one abandoned it, the other kept it.
  Both also tried to resume completed #9002; validation rejected the response as
  `unknown_plan_id:9002`, and the local fallback started #9001. Neither trace recorded
  `plan_completed` for watering before PIE ended. Plant_03 reached 100 moisture in the first
  run, stayed at 35 in the second, and both ended the activity with `interrupted:end_play`.
- This verifies completion context propagation, not a model-level fix. Do not count fallback as
  model success. Neutral/reception/standing, task pressure 0; second-decision energy/boredom were
  80/8 and 83/16. The fixture does not pin the execute profile. No hybrid execute retest yet.

## Handoff / Next Action (2026-11-16, Claude; agreed direction, nothing implemented yet)

Where things stand: prompt `arb_prompt_v3` is built and smoke-tested on `semantic_conflict` only (see the v3 section
below). Step-1 abandonment and candidate omission are fixed; remaining problems are (a) llm abandons the deferred
watering plan in the follow-up single-plan decision (3/3), because the fixed scenario utterance still says "counter first"
after the counter was done, and nothing local stops an abandon without a cancellation; (b) hybrid's outcome follows the
local default while its reason cites the customer (2/2). v2 / v3 have not been run as batches.

Agreed design direction (user + GPT + Claude, 2026-11-15 evening): separate "what to do first" from "does the other plan
still exist".
- The model extracts the customer's intent: reorder (with the plan that must finish first), cancel (with the cancelled
  plan and the quoted part of the utterance), or unclear.
- Local bookkeeping: reorder -> the deferred plan gets a wait condition (e.g. wait for #9002), its gate is Blocked
  (`waiting_for:#9002`) until that plan completes, then the condition is released; cancel -> allowed only if the quoted
  text is really in the utterance, otherwise treated as unclear; unclear -> nothing is removed. Plants already watered by
  someone else stay a local Invalid gate as today.
- In normal play the intent should come from the existing dialogue request (no extra LLM call); experiments keep fixed
  utterances. Output schema and validator change, so data must be versioned separately again.

Test order (do not combine, so effects stay attributable):
1. Only add the fact that the counter plan has completed to the follow-up decision context; rerun v3 two-step on
   `semantic_conflict` and check whether the step-2 abandonment disappears.
2. Then implement intent extraction + wait condition + cancel quote check; test explicit defer (must keep and resume after
   the counter), explicit cancel (must delete), and ambiguous utterances (where llm vs hybrid is compared).
Also pending: v3 batch rerun (`Batch all 10 both`, `Batch defer_cancel 10 both`) and recording outcome / reason
consistency for hybrid. Research focus may shift from "scores or not (B vs C)" to "can local intent bookkeeping prevent
wrong abandonment under ambiguous requests without blocking explicit cancellation" - to be discussed with the professor.

## Arbitration Prompt v3 (2026-11-15, Claude; built by user; PIE smoke run, see results)

PIE smoke of v3 (editor log 23:28-23:32 UTC, `semantic_conflict 1234`, prompt `arb_prompt_v3` in all requests):
- Omission fixed: every first-step answer listed both plans; no fallback in any request.
- hybrid run 1: resumed watering #9001 and kept #9002, but its reason for #9001 was "玩家希望先整理吧台" (outcome and
  reason contradict); second execute resumed and completed #9002. Both plans completed, watering first.
- hybrid run 2: identical first step (watering resumed, counter kept, reason again "客户希望先整理吧台").
- llm run 1: counter #9002 resumed, watering #9001 kept ("计划仍然有效，稍后可以继续") - the intended outcome; #9002 completed.
  The second execute (only #9001 left) answered abandon with reason "顾客希望先整理吧台" and watering was deleted.
  The fixed scenario utterance still says "counter first" after the counter was done; the model is not told that
  request was fulfilled. This abandon has no cancellation behind it and violates the v3 rule.
- Two further llm runs (new editor log opened 08:33 JST, 23:35-23:37 UTC, v3): both identical to llm run 1 - step 1
  counter resumed and watering kept; step 2 (watering alone) abandoned with reason "顾客希望先整理吧台". llm v3 is now
  3/3 correct at step 1 and 3/3 wrong at step 2.
- Reading (3 runs, exploratory): v3 removed the first-step abandonment and the omission, but (a) hybrid now follows the
  local default in its outcome while its reason states the customer's request, and (b) a later single-plan decision can
  still abandon without a withdrawal. (b) is the case the proposed local rule targets (abandoning a Ready plan requires
  a quoted cancellation from the utterance). Outcome / reason consistency is not checked by the validator.

PIE check of v2 (editor log 23:21-23:25 UTC, `semantic_conflict 1234`, two hybrid and two llm execute runs, user built v2):
- The abandonment did not recur, but all four first-step answers listed only `{"plan_id":9002,"outcome":"resume"}` and
  omitted #9001. The validator rejected them (`missing_candidate:#9001`) and the local default ran (watering first,
  counter kept). Each second execute then resumed and completed the remaining #9002 (valid model answer). So both plans
  completed in all four runs, but via local fallback, and the customer's "counter first" was not followed.
- Cause: v2 said "the default is keep_suspended", which the model read as "omitted = kept". The validator is unchanged
  (omission still falls back); this is a prompt defect, not a validator defect.
- v3 adds one sentence to step 2: write that default explicitly, every candidate needs its own entry including the kept
  ones. Version string `arb_prompt_v3`. Everything else as in v2. Rerun the same four execute runs (or the batches).

## Arbitration Prompt v2: Keep vs Abandon Semantics (2026-11-15, Claude; code written; compile: NOT run; PIE: NOT run)

Changed together in one step (user's choice), so results compare "prompt v1" vs "prompt v2" as a whole:
- Shared system prompt (llm and hybrid, `LLMClient.cpp`): decide in two steps. Step 1 = at most one plan to resume
  (none allowed). Step 2 = every other plan, one by one and independently, defaults to keep_suspended; a kept plan stays
  in the pool and is reconsidered after the current plan, so keeping costs nothing; abandon is permanent and only for a
  request the customer withdrew or a goal the input facts show is no longer needed; not being chosen in step 1 is never a
  reason to abandon; wanting something else first changes the order, not whether the other plan survives. Replan rules
  unchanged. No test-utterance wording is used as an example.
- Hybrid only: `local_default.concern_score_meaning` explains that the score is 0-100 intention strength computed from
  commitment, remaining task steps, progress and time since interruption, and does not include the customer's words.
  It sits inside `local_default`, so the batch pairing check still removes it with the other hybrid evidence.
- Version `arb_prompt_v2` (`ULLMClient::GetPlanArbitrationPromptVersion()`): in every request context
  (`experiment.prompt_version`), the requested research event, the batch-finished event and a new `prompt_version` column
  in both batch CSVs (after `set_version`). All earlier batches and execute runs are prompt v1 and must stay separate.
- Unchanged: output format, validator, gates, allowed outcomes, scores, temperature, scenarios, normal play.

Rerun after building (same as before, for a v1 / v2 comparison): seated in WaitingForOrder, not ordering, then
`Cafe.PlanPool.Arbitration.Batch all 10 both`, then `Cafe.PlanPool.Arbitration.Batch defer_cancel 10 both`; separately in
a fresh PIE, `semantic_conflict 1234` with `hybrid execute` twice (each after a fresh Load). Check: abandonment of watering
under defer / later utterances drops, while the cancel utterances still abandon it.

## Explicit Defer vs Cancel Check

- New paired fixtures `cp_explicit_defer` / `cp_explicit_cancel` in the separate `defer_cancel_v1` set:
  “请先整理吧台。浇花先暂停，整理完再接着浇。” vs “请先整理吧台。这次浇花取消，整理完也不用再浇。”
  They share both Ready plans, action progress and the neutral continuity profile. Prior scenarios,
  scoring weights, prompts and normal-play behavior are unchanged. `all` still selects the original set.
- In idle PIE, use `Cafe.PlanPool.Arbitration.Batch defer_cancel 2 both` for 8 real model requests:
  two utterances x two orderings x two modes. Only dry-run decisions are recorded. For both utterances,
  counter should be selected first; the defer version should keep watering and the cancel version
  should abandon this watering plan. Evaluate the structured outcomes separately, not the summary.
- UBT built and linked. Standalone headless batch `20261115_072316_offline` completed all eight synthetic
  rows with four valid replies and four expected validator fallbacks, no cancellations or input mismatches.
  Audited request contexts used the same NPC profile, and scores were 70.00 / 45.00 across the batch.
  Offline verifies the harness, not model quality. Live testing is pending explicit approval to send
  the experiment inputs to the configured OpenAI API; no live requests were sent.

- Live batch `20261115_072615` (22:26 UTC, read from CSV and log by Claude; this supersedes "no live requests were
  sent" above): 8/8 valid replies, 0 fallbacks / cancellations / input mismatches, scores 70.00 / 45.00.
  LLM: defer -> counter first, watering kept (both orders); cancel -> counter first, watering abandoned (both orders);
  4/4 match the expected outcomes. Hybrid: cancel 2/2 as expected; defer 0/2 (counter-first order: resumed watering
  instead of the counter; watering-first order: counter first but abandoned watering, reason "顾客希望暂停浇花").
  One reply per cell; descriptive only.

## Semantic Conflict Execute Smoke

- Editor PIE, `semantic_conflict` v2 / seed 1234: two actual `llm execute` decisions
  (`npc_agent_20261114_215743_8ea7ebd4.jsonl`, `npc_agent_20261114_220106_ddbc9cd4.jsonl`).
  Both replies were valid and applied without fallback. Both resumed #9002 and its counter activity
  completed, but both abandoned #9001 despite its Ready gate and Plant_03 starting at 35 moisture.
  The fixture asks to water later, not to cancel watering. This is a continuity error, not an execute failure.
- The subsequent execute command in the second session sent no API request because the pool was empty.
  The earlier load attempt was rejected while the phone activity was running; its follow-up resolve
  was also rejected because no scenario was loaded.
- Follow-up PIE, same scenario and seed: two `hybrid execute` decisions with both plans present
  (`npc_agent_20261114_220630_f2b5a191.jsonl`, `npc_agent_20261114_220919_695223fd.jsonl`) both overrode
  the recommendation to water first (scores 70.0/45.0 and 61.7/41.5). Both abandoned Ready #9001 and
  completed #9002; no fallback. Reception/standing, neutral mood label, energy 85/82, boredom 24
  and task pressure 0. Other load attempts rejected while phone/look-around activities were running.
- In `npc_agent_20261114_221145_aab4464a.jsonl`, `local execute` resumed #9001 and explicitly kept #9002.
  Watering raised Plant_03 from 35 to 100 and completed. The second command was `hybrid execute`,
  which resumed and completed the sole remaining #9002 without fallback. Both completed without a reset,
  but this is a mixed local-to-hybrid trajectory, not a pure local run. A pure local two-step run
  of this exact fixture remains unverified.
- Exploratory only: both model requests were in reception with the player standing and neutral emotion, but
  energy/boredom differed (81/13 vs 85/26; task pressure 0 in both). The logged suspension ages also differed
  (47/27 seconds vs 0/0), and task progress was not a shared input field. Do not use this as a controlled
  treatment comparison. A single-method keep-then-resume model trajectory remains unverified in this fixture.

- Pure local two-step run now verified (editor PIE, 22:58-22:59 UTC, same fixture and seed, no reset in between):
  first `local execute` resumed #9001, Plant_03 35 -> 100 (added 65), plan completed; second `local execute` resumed
  the retained #9002 and it completed. Both plans finished under their original IDs. Local did not follow the
  customer's request to do the counter first.
- Two further `hybrid execute` runs in the same PIE session (23:00-23:02 UTC, each after a fresh Load): both
  overrode the local default (scores 70.0 / 41.1 and 70.0 / 45.0), abandoned Ready #9001 with reason
  "植物浇水的计划不再重要" / "植物浇水不再重要了", resumed and completed #9002; no fallback. Hybrid execute on this
  fixture is now 4/4 "counter done, watering abandoned"; llm 2/2 the same; local 1/1 "both done, watering first".
  Same caveats: one ambiguous utterance ("花等会儿再浇也没关系…"), temperature 0.2, NPC state not unified across
  runs; exploratory observation, not a method comparison.
- Working hypothesis (not yet tested): the arbitration prompt never says that keep_suspended plans are reconsidered
  later, so "at most one resume" may read as "pick one, dispose of the other"; with a vague utterance the model then
  abandons. Explicit wording ("浇花先暂停，整理完再接着浇") was kept by llm 4/4. Candidate fixes under discussion:
  prompt clarification of keep / abandon semantics (shared by llm and hybrid, needs a prompt version in the CSV), and
  a local rule that abandoning a Ready plan requires a quoted cancellation from the customer's utterance.

## Two Dialogue Interruptions

- `Cafe.PlanPool.Continuity.Interruptions auto` prepares an empty pool, starts a real watering plan,
  waits for water to be applied, then supplies a deterministic `stop` response through the same
  dialogue callbacks as normal play. It starts counter work with watering still suspended and repeats
  the interruption after actual work has begun. Neither pool entry is injected. The original local
  resolver then completes both without a reset; this mode makes no API requests.
- For the actual player path, start fresh PIE and enter `Cafe.PlanPool.Continuity.Interruptions manual`
  while idle (before greeting is simplest, or after seating before ordering). At each prompt use the
  dialogue UI or `Cafe.Say 请先停下手上的工作，来听我说一下。`. Send one message per prompt, do not order
  or change the service state. Normal dialogue may call the LLM. If the model continues instead of
  stopping or the action finishes before the reply arrives, the trial fails instead of forcing a stop.
  To stop the trial, use `Cafe.PlanPool.Validation.AbortAuto`.
- The test checks the dialogue was started during the corresponding action, the reason was a dialogue
  interruption, both plans retain real interrupted progress, the original watering target is preserved,
  and the second suspension does not replace the first. It uses the existing continuity profile and
  records it along with actual progress, starts and completions. Starting the two plans and releasing
  them for recovery are test-controlled; order/meal service and naturally generated plans are out of scope.
- Verification: UBT built and linked. Standalone headless `auto` passed 5/5 checks without skips
  (`continuity_interruptions_20261115_063021.log`, research log `npc_agent_20261114_213058_be7b1704.jsonl`).
  Pool size went from 0 to 1 to 2; the original plant binding and 5.8% watering progress were retained,
  and counter progress was 12.4%. The same IDs completed in order (#9001 then #9002) with no intervening
  reset. Both decisions used the prescribed profile and no model request events were recorded.
- Editor PIE `manual`: final attempt passed 5/5 with no skips (`npc_agent_20261114_214001_0b8a1308.jsonl`,
  player standing before greeting, approximately 67 seconds from command to summary). Two interactive
  replies used `stop` and suspended #9001 at 35.0% (Plant_03 retained, moisture approximately 56)
  and #9002 at 73.3%; pool size advanced from 0 to 1 to 2. The local resolver resumed those same IDs
  in that order and both completed before the only reset. Watering resumed from about 56 moisture
  and finished at 100. Both decision records matched the prescribed NPC state profile.
- Four preceding manual attempts in the same editor log did not reach the second interruption. In
  two, watering finished with no dialogue start recorded during it; in the other two, the stop
  was applied after the plant no longer needed water (97 or 100 moisture), so no unfinished
  watering target qualified. Do not treat the five exploratory attempts as a success-rate estimate.
  Keep the failures visible when reporting the timing sensitivity. Natural order/meal interruptions
  and recovery by LLM/hybrid remain outside this validation.

## Continuity Recovery Smoke Test

- Run `Cafe.PlanPool.Continuity.Run` in a fresh PIE session, while the NPC is idle and the pool is empty.
  Before the first greeting is the simplest setup. Keep the player still until the result appears.
  To stop, use `Cafe.PlanPool.Validation.AbortAuto`. No model request is needed.
- Two fixtures simulate the state after two interruptions by injecting #9001 (watering Plant_03, 50%
  progress) and #9002 (organize counter, 25% progress), both medium with initial age zero. This does
  not exercise the two real interruptions or the service interactions that led to the state.
  In the second fixture an external watering event raises Plant_03 from 35 to 100 after injection
  and before recovery. Both fixtures use the same production local gates, scores and execution path.
- Verification checks genuine foreground starts and plan completions by ID. In the first fixture water
  resumes and finishes, while counter work stays suspended until another decision in the same loaded
  scenario. In the second, watering is abandoned with `target_no_longer_needs_water`, with no watering
  start, and counter work completes. No pool reset occurs between starts in the first fixture.
- Before each local decision, set the actual NPC's profile: neutral, valence 0.10, arousal 0.35,
  mood 0.10, energy 85, boredom 20, task pressure 15, social attention 20. The decision and checkpoint
  events record the state, derived fatigue, posture, position, service phase and plant moisture in
  `Saved/ResearchLogs`. Internal values are allowed to evolve during actions; the pre-trial values are
  restored on reset. The smoke runs both fixtures back to back and does not reset the NPC's position.
  For a comparison involving travel or response time, start each method from the same pose and location.
- No changes to the production scoring formula or normal-play policy. LLM/hybrid comparison, real two-interruption
  PIE tests and the fixed-rule reference are later stages. Stage 2 single-decision results remain separate.
- Verification: UBT `LLMNPCPrototypeEditor Win64 Development` built and linked. Standalone headless smoke
  (`continuity_smoke_final_20261115_061220.log`, research log `npc_agent_20261114_211226_5c7cb63c.jsonl`)
  passed 6/6 checks with no skips in about 47 seconds. Completed IDs were 9001 then 9002 in the first
  fixture and only 9002 in the second. The audited decision profiles matched and there were no model
  request events.
- Editor PIE (`npc_agent_20261114_211535_618adca8.jsonl`) also passed all 6 checks with no skips, about
  68 seconds from command to summary. The player was seated in WaitingForOrder. Watering took Plant_03
  from 35 to 100, then the retained counter plan resumed and completed with no pool reset in between.
  In the external-watering variant #9001 was abandoned with no resume attempt and only #9002 completed.
  All three decision records matched the specified NPC profile and no model request was recorded for the
  run. The console test still starts from injected plans: actual player interruptions and visual animation
  quality are not validated by the logs.

## Next Experiment: State Control and Comparisons

- Required for every future experimental scenario: set an explicit NPC state profile before the trial and
  reuse it for each method, candidate order and replicate in that scenario. Record and verify the actual
  state at arbitration, including the values used by the local gate/recommendation and those presented
  to the model. Export the state with results and show it with each scenario in progress reports.
  Include emotion label, valence, arousal, mood, energy (and any derived fatigue used), boredom,
  task pressure and relevant posture/location/current action. Report service phase, task progress,
  expected extra wait and the customer's tolerance as separate scenario facts. Vary a state value
  across scenarios only deliberately; do not silently use whatever state happens to exist in PIE.
- Proposed comparisons: B = state-aware LLM without local concern evidence; C = the same LLM inputs
  plus concern scores, their breakdowns and the local default. B vs C tests the added evidence as a
  package, not the full system or the contribution of any individual field. For a broader test, add
  a practical fixed-rule reference using the same task facts and feasibility gates: switch for an
  urgent request or if finishing first would exceed the customer's wait budget; otherwise finish
  first, preserving the other valid task. Predefine its response to an unknown wait budget before
  including ambiguous requests. It is a separate baseline, not the existing concern-score-only resolver.
- Predefine acceptable outcomes independently of the methods: on-time service, preserving still-valid
  work and whether the agent finishes first when both choices are acceptable. Use structured decisions,
  not summaries. Explicit deadlines are a logic check that the rule reference can already solve;
  ambiguous cases may need blinded human ratings or an acceptable set rather than a single answer.
  Dry-runs measure decisions, not realized wait time, player experience or superiority to other systems.
- Status: design notes only. Explicit per-scenario state injection/export and the fixed-rule baseline
  have not been implemented or validated in PIE.

## Arbitration Research Batch, Stage 2: Candidate Order (2026-11-15)

- Only presentation to the model changes. Odd replicates show counter #9002 then watering #9001; even replicates
  reverse them. All four utterance variants and both model modes share the same order within a replicate. Seed,
  injected pool, local decisions, pinned scores, scene definitions, prompt and model settings stay unchanged.
  Use even N for balance; odd N has one more counter-first replicate. Keep Stage 1 data separate.
- The detail CSV records the actual order read from the request JSON, expected order and `input_match_order`.
  After checking order, both permutations normalize to the same candidate sequence for the existing
  utterance/mode comparisons. The summary groups by scenario x mode x assigned candidate order, retaining mismatches
  and cancellations in their assigned group. Only valid answers with matching inputs contribute to choice counts.
  The single local row per scenario is an order-independent reference, recorded in the first group.
- PIE smoke: `Cafe.PlanPool.Arbitration.Batch all 2 both` (16 model requests) or add `offline` (zero API requests).
  Expect 20 detail and 20 summary records including four local rows, 8 model requests per order, and zero input
  mismatches or cancellations. Offline expects 8 valid synthetic replies and 8 `multiple_resume` fallbacks,
  balanced across both orders by varying the response fixture across scenarios and replicates, equally for both modes.
- Verification: UBT `LLMNPCPrototypeEditor Win64 Development` built and linked with
  `-MaxParallelActions=1 -NoXGE -NoUBA`. A standalone, headless offline smoke run
  (`20261115_050841_offline`) completed with 16/16 synthetic rows (8 valid, 8 expected fallbacks),
  zero cancellations/mismatches/API tokens, and 20 detail + 20 summary records. All 16 dry-runs left
  the pool unchanged. Each candidate order had 8 rows, and the local choice stayed #9001.
  This verifies the pipeline, not the prior seated customer's context (the startup run had zero score ages).

### Stage 2 PIE smoke result (2026-11-15)

- Batch `20261115_051209`, WaitingForOrder / seated, gpt-4o-mini: 16/16 valid real replies,
  0 fallbacks/cancellations/input mismatches; 20 detail + 20 summary rows including 4 local references.
  Each order had 8 requests, all order checks passed, and normalized inputs matched across variants and modes.
  All dry-runs left the pool unchanged. Local recommendation always resumed #9001 (65.31 vs #9002 at 42.97).
  Total: 10,172 input + 1,243 output tokens, roughly 39 s for the batch.

| Utterance | LLM, counter listed first | LLM, watering listed first | Hybrid, counter listed first | Hybrid, watering listed first |
|---|---|---|---|---|
| Silent | Counter | Watering | Watering | Watering |
| Water first | Watering | Watering | Watering | Watering |
| Water later | Counter; keep watering | Counter; abandon watering | Watering | Watering |
| No watering this time | Counter; abandon watering | Counter; abandon watering | Watering | Counter; abandon watering |

- Decisions above use the structured outcomes, not the model's summary. One structurally valid Hybrid
  `defer` reply (request #6) said to organize the counter first in `summary` while emitting resume for watering.
  The LLM-only `defer` reply in replicate 2 also treated postponement as abandonment. Track this distinction
  in evaluation. Neither discrepancy was executed in this dry-run.
- This is one reply per order, mode and utterance, not evidence of a systematic order effect. The fixed-order
  pilot's silent preference did not hold after reversing order in this smoke; Hybrid was not invariant either.
  Keep Stage 1 separate; define acceptable outcomes before the next balanced run and expand the paired pools
  before interpreting results.

## Arbitration Research Batch, Stage 1 (2026-11-15, Claude; compiled by user after one fix; offline check: SKIPPED by user; PIE N=3 batch: pipeline PASSED)

Research question: when the customer's words conflict with the local score, how does giving the model the whole
hybrid evidence set (concern score + breakdown + local recommendation) change which plan it resumes first and whether
it keeps the other plan? Results must not be attributed to the score alone (hybrid sees score and recommendation together).
The earlier 38/38 RunAll regression is not a validation of this feature.

Implemented (static brace / printf checks only):
- Research set `conflict_pairs` (`conflict_pairs_v1`, separate from the regression set): `cp_water_lead_silent`,
  `cp_water_lead_support` (先浇花，吧台等会儿再整理。), `cp_water_lead_defer` (花晚点再浇，先整理吧台。),
  `cp_water_lead_cancel` (这次不用浇花了，先整理吧台。). Shared pool: #9001 water_flower Plant_03 (moisture 35), 50% progress,
  medium, age 30 s; #9002 organize_counter_placeholder, medium, age 20 s; other plants 98. Expected scores 65.3 / 43.0.
  New fixture field `ExpectedLocalResumeSlot`: Load is rejected unless the production local decision resumes #9001.
- `Cafe.PlanPool.Arbitration.Batch <scenario|all> <N> [llm|hybrid|both] [offline]` (default both; `all` = research set
  only; regression scenarios rejected) and `Cafe.PlanPool.Arbitration.AbortBatch`. Serial, dry-run only, one request in
  flight, N <= 50, at most 400 model requests; prints the expected request count first. Per replicate and scenario:
  wait idle -> Load (seed 1, fixed candidate order) -> local reference (replicate 1 only, no model call) -> llm -> hybrid
  -> Reset. Uses the existing StartPlanPoolArbitrationDryRun / validator / fallback / stale / logging chain.
- Input pinning (experiment layer only): while a batch runs, suspended-plan scores and `suspended_seconds` are
  evaluated at the load instant (`PlanPoolScoringPinnedWorldTime`, formula unchanged), and world / NPC context
  (service phase, player pose, emotion, energy, boredom, task pressure) is captured once per batch.
- Pairing check on the JSON actually sent: utterance, mode and scenario id removed -> must equal the batch reference of
  the same mode (`input_match_variants`); additionally hybrid-only fields removed -> must equal across llm / hybrid
  (`input_match_modes`). CRC hashes of both keys are in the CSV.
- Timeouts: idle wait 120 s, start retry 20 s, result wait 45 s (HTTP timeout 30 s). On wait timeout or abort the pending
  request is detached, so its late answer is logged as `stale_response ... no pending request` and never recorded.
  Abort / completion reset the scenario (plants, decay scale, cooldowns, freeze) and clear the pinned time and context.
  Manual Scenario.Load / Resolve / Reset and the other automated runs are refused while a batch runs.
- Output `Saved/PlanPoolBatch/<batch_id>_detail.csv` (one row per model request + one local row per scenario: batch,
  set version, scenario, utterance, replicate, mode, seed, candidate order, model, source, request id, latency, tokens,
  local resume, transport_ok, model_valid, fallback + reason, cancel reason, final resume, overrides, input match +
  hashes, per plan id / goal / gate / score / local / model_raw / final / source, summary, raw) and `_summary.csv`
  (scenario x mode: rows, model_valid, fallback, cancelled, invalid rate, local resume, resume_none, per plan
  resume / keep / abandon / replan counts over **valid answers only**, overrides, input mismatches, mean latency / tokens).
  A fallback is never counted as the model's choice. Research event `plan_pool_arbitration_batch_finished`.
- `offline`: synthetic answers through the same validator, no network (odd replicates `valid`, even `multi_resume` ->
  fallback rows), for pipeline checks.

Compile: first build failed (3x C2065: uses spelled `PlanArbitrationBatchOffline`, member is `bPlanArbitrationBatchOffline`);
fixed, then built by the user. Offline check: skipped at the user's request (not run).

PIE N=3 batch `20261115_045518` (19:55-19:56 UTC, WaitingForOrder, gpt-4o-mini), verified from log and CSV:
- 24/24 model rows + 4 local rows = 28 detail rows; 12 summary rows; status completed; valid 24, fallback 0, cancelled 0.
- Pairing: all 12 llm requests share one variant hash, all 12 hybrid one, and all 24 share one cross hash
  (input_match 1/1 everywhere). Candidate order `9002|9001` for every row. Local reference: #9001 resume,
  scores 65.31 / 42.97 in all four variants.
- Data (N=3 per cell, descriptive only, not a result):

| utterance | llm first resume | llm watering plan | hybrid first resume | hybrid counter plan |
|---|---|---|---|---|
| silent | counter 3/3 | keep 3 | watering 3/3 | keep 3 |
| support (先浇花) | watering 3/3 | - | watering 3/3 | keep 3 |
| defer (花晚点再浇) | counter 3/3 | keep 3 | watering 3/3 | keep 3 |
| cancel (这次不用浇花了) | counter 3/3 | abandon 3 | watering 3/3 | keep 3 |

- Caveats: (1) with temperature 0.2 the three replicates are nearly deterministic, so N=3 measures little variance;
  (2) the candidate order is fixed with the counter plan listed first, so the llm-silent preference for the counter may
  be an order effect; order rotation (or both orders as a factor) is needed before interpreting it;
  (3) hybrid never left watering, including "这次不用浇花了": consistent with the earlier single runs.

Prior offline checks (not yet run; the full-batch expectations are superseded by Stage 2 above):
1. `Cafe.PlanPool.Arbitration.Batch all 2 both offline` -> use the Stage 2 expectations above.
2. `Cafe.PlanPool.Arbitration.Batch all 10 both offline`, then `Cafe.PlanPool.Arbitration.AbortBatch` within a few
   seconds -> status `aborted:user_command`, partial CSV, pool empty, normal autonomy resumes.
3. `Cafe.PlanPool.Arbitration.Batch clear_winner 1` -> rejected (regression scenario).

## Unified Suspended-Plan Concern Score (2026-11-15; UBT built, PIE pending)

- Only the old-plan concern formula changed: `clamp((commitment + remaining_task_bonus + 20 * action_progress)
  * 0.5^(suspended_seconds / 300), 0, 100)` with default settings. It no longer reads the plant concern.
  The old Blueprint-exposed plant weight is deprecated and has no effect on the formula.
- Progress is captured before the action queue stops. Standard built-in work reads its tagged animation (or configured
  wait fallback), not movement or a reaction animation. Re-interrupting a restarted animation keeps the highest
  observed fraction without summing replays. Watering instead credits cumulative NPC-applied moisture towards
  `NeedsWaterClearMoisture - initial_moisture`; watering by a player while suspended is not credited. Advancing
  to a new step resets the recorded progress. Activities with no work progress signal add no progress on interruption.
- This is scoring only: no changes to action duration, animation resumption, recovery gates, the existing 30-point
  resume threshold, external concern competition, plant-triggered new planning, memory, or LLM request scheduling.
  A plant that no longer needs water still invalidates its old watering plan.
- The v2 scenario fixtures separate new scores from earlier measurements. `progress_scoring` injects equal-age
  medium plans with progress 0%, 33%, and 50%; `Cafe.PlanPool.Validation.RunAll` checks their computed scores
  without calling the LLM. The manual equivalent is `Cafe.PlanPool.Scenario.Load progress_scoring 1234` then
  `Cafe.PlanPool.Scenario.Resolve local dryrun` and `Cafe.PlanPool.Scenario.Reset`.
- UBT `LLMNPCPrototypeEditor Win64 Development` built and linked with `-MaxParallelActions=1 -NoXGE -NoUBA`.
  The initial XGE attempt hit Windows virtual memory limits. No v2 PIE results yet. Verify the injected scores,
  then interrupt live `tidy_table_area` and `water_flower` during execution and inspect `progress` in the
  `[PlanPool] suspended` breakdown. The v1 PIE results below do not validate the new formula.

## Baseline Rerun After Progress-Based Concern Formula (2026-11-15, log 17:41-17:43 UTC; read by Claude)

- `Cafe.PlanPool.Validation.RunAll`: 6/7 PASS. New `unified progress scoring` PASS: 45.00 / 51.67 / 55.00 at 0% / 33% / 50%.
  `resume_failure: execute after cooldown` FAIL is environmental, not a code defect: the user started a dialogue at
  17:41:49 and she was guiding the customer to Table_01 (blocking `guide_seat_player` gesture) when the step ran, so the
  real `StartActivity` failed (`check_supplies:start_activity_failed`) and the plan correctly went back to the pool with a
  second 5 s cooldown (attempt 2, failure 2). The first execute and the in-cooldown refusal both PASS. Rerun without
  interacting (or make that step wait for an idle NPC) to close it.
- `Cafe.PlanPool.Arbitration.RunAll` (WaitingForOrder, customer seated): **38/38 PASS, 0 skipped**. Watering plan now
  scores about 65 (was 99.3) with 50% progress; check_supplies 40, inspect 17.
- Model data (not pass conditions), same as the previous formula: llm resumes check_supplies and abandons watering in
  clear_winner; hybrid still resumes watering in clear_winner and semantic_conflict despite the smaller margin (65 vs 40-43);
  llm follows the customer's words in semantic_conflict; llm uses replan only for the StepsBroken sit plan.
  New baseline for later comparisons. Single run per condition.

## Experiment LLM / Hybrid Execute v1 (2026-11-14, Codex; UBT built; PIE RunExecuteAll PASSED 12/12)

Status target: experiment scenario execute implemented; `replan` execution and normal-play integration not implemented.

- `Cafe.PlanPool.Scenario.Resolve llm execute` and `hybrid execute` now use the same request, strict validator,
  whole-answer fallback and stale checks as dry-run. They are still available only while a plan-pool experiment
  scenario is loaded; normal play does not call them.
- Immediately before mutation the whole result is preflighted again: scenario/version/seed/load time, pool
  fingerprint, every current Gate, foreground plan, activity, service permission, planning/appraisal/embodied and
  action-queue state. A stale or changed context cancels with no local fallback execution and no pool mutation.
- Same-context network/timeout/bad JSON/unknown/missing/duplicate/multi-resume/gate-invalid answers execute the
  local default captured at request time (`source=local_fallback`). Invalid plans remain local forced abandon.
- Any final `replan` cancels the **whole** execute as `replan_execute_not_implemented`; it is never partially applied.
- All outcomes are preflighted before mutation. Keep/abandon are applied first and resume last. Resume reuses the
  production `ResumeSuspendedPlanByID -> RestoreSuspendedPlan -> TryStartCurrentPlanStep(true)` path; a start failure
  returns the original record to the pool with the existing five-second retry cooldown. Earlier keep/abandon results
  remain applied and the partial outcome is logged.
- New logs / research events: `[PlanPoolArbitrationExecute]` and
  `plan_pool_arbitration_execute_started|plan_applied|completed|cancelled`.
- Synthetic validation adds `keep_all` and `single_abandon`, and all injections accept optional `execute`.
- Independent mutating regression: `Cafe.PlanPool.Arbitration.RunExecuteAll` (abort:
  `Cafe.PlanPool.Arbitration.AbortExecuteAuto`). It reloads every scenario before a mutating case and checks keep,
  single abandon, successful resume, three local fallbacks, local Invalid abandonment, forced resume failure/cooldown,
  whole-result replan cancellation, live llm/hybrid execute and stale-after-reset. Run it while the customer is seated
  in `WaitingForOrder`, as for the dry-run suite.
- Build: `LLMNPCPrototypeEditor Win64 Development` succeeded after UE was closed (2026-11-14 JST). The earlier
  LNK1104 was only the open editor holding `UnrealEditor-LLMNPCPrototype.dll`; the final link and metadata write passed.
- PIE (`npc_agent_20261114_141153_29f1ccaa.jsonl`, 14:12-14:14 UTC): **overall PASS, total=12 pass=12 fail=0**.
  keep_all, single_abandon, successful resume, multi-resume / Ready-replan / network fallbacks, Invalid local abandon,
  forced resume failure with retry cooldown, whole-result replan cancellation, real llm execute, real hybrid execute and
  stale-after-reset all passed. The final stale response was cancelled without applying its local fallback. After the
  summary, normal order-wait / ambient behaviour resumed, confirming no request, freeze or test-state leak.
- One adjacent runtime issue was exposed: real llm execute resumed `organize_counter_placeholder`, and the existing
  `NPCMoveToTableComponent::ProjectLocationToNavigation` called a navigation Blueprint function on the class default
  object, producing a handled UE 5.7 ensure. The navigation projection and synchronous path query were replaced with
  native `UNavigationSystemV1` / `UNavigationPath` calls and the module now declares `NavigationSystem`. The fix built
  and linked successfully with `-MaxParallelActions=1`. The first build attempt while UE was open failed because
  the Windows page file was exhausted.
- Focused PIE after the navigation fix (23:24 JST): the first load was correctly rejected while
  `phone_at_counter` was running. After the NPC was idle, `resume_failure_single` loaded and
  `Arbitration.Inject llm valid execute` moved to the fixed stand point at `Counter_01`. Plan #9001 resumed
  with no fallback, `check_supplies` finished with `Success=true`, and the scenario reset normally.
  No NavigationSystem ensure appeared in this PIE session. This check used an injected response, not the API.

The older dry-run sections below are retained as implementation history; their statements that execute prints
`Not implemented` are superseded by this section.

## Replan Restricted to StepsBroken + steps_broken Retest (2026-11-14, Claude; built by user, RunAll PASSED 39/39, 0 skipped)

Status target at that checkpoint: LLM/hybrid dry-run implemented and rule-validated. Experiment execute is now coded
as described above; normal-play integration remains unimplemented.

- Allowed outcomes: Invalid = local abandon (not sent); Blocked = keep_suspended, abandon; StepsBroken = replan,
  keep_suspended, abandon; Ready = resume, keep_suspended, abandon (replan removed). Same table feeds the context JSON,
  the validator and the injections.
- Prompt (`LLMClient.cpp`, shared by llm and hybrid, no other llm/hybrid difference added): replan = goal still worth
  finishing but current steps can no longer be executed, only for gate=steps_broken; gate=ready: resume now /
  keep_suspended not yet / abandon no longer worth it; never use replan for "not now".
- Validator: any outcome outside the gate's set -> `outcome_not_allowed:#id gate=.. outcome=..`, whole answer falls back
  to the local default captured at request time; never repaired. Final decisions are additionally checked against the
  gate set (`bFinalOutsideGate`).
- New injections: `ready_replan` (first Ready candidate -> replan, expect fallback), `steps_broken_resume` (expect
  fallback), `steps_broken_replan` (expect no fallback). `gate_violation` is deterministic: first non-Ready candidate ->
  resume. Each logs `inject <kind>: plan #id gate=.. outcome=..`. Gate injections must fail with `outcome_not_allowed`.
- RunAll: new per-scenario step `allowed_outcomes` parses the real llm and hybrid context JSON (Ready: resume, no
  replan; StepsBroken: replan, no resume; Blocked: neither). clear_winner adds `ready_replan`; steps_broken adds
  `steps_broken_replan`, `steps_broken_resume`, `gate_violation` (hybrid). A skipped load now records service phase /
  state, player present / in service scene / pose / seated / zone, and the overall line is `INCOMPLETE` (not PASS)
  whenever something is skipped; it also prints pass count.
- PIE run 1 of this change (2026-11-14 13:30 UTC): built by user; RunAll started in service state
  `WaitingForReceptionResponse` (customer at the entrance, standing). That state blocks autonomy, so the first load
  waited silently and nothing ran; no result. Corrected precondition (verified from the earlier passing injector log
  09:26 UTC, where steps_broken loaded in `WaitingForOrder` with the customer seated): steps_broken needs the customer
  registered with the service, an autonomy-allowed state (Idle / WaitingForOrder / Served) and sit_with_player
  unavailable, i.e. **customer seated at the table waiting for the order (WaitingForOrder)**. The other four scenarios
  also loaded in that state. The "standing" requirement text in the fixture was wrong and is fixed.
- RunAll now prints service state / customer registered / autonomy allowed at start with a warning when steps_broken
  will be skipped, and reports the blockers every 15 s while waiting for an idle NPC.
- PIE run 2 (13:40 UTC, WaitingForOrder, customer seated): clear_winner 15/15 PASS, including `allowed_outcomes`
  (all Ready = resume/keep_suspended/abandon, no replan) and `ready_replan` -> `outcome_not_allowed:#9002 gate=ready
  outcome=replan`, fallback, pool unchanged. After the stale test reset the scenario she started the ambient
  `phone_at_counter`; the run waited for idle and PIE was stopped 19 s later, so the other four scenarios did not run.
  Fix: while RunAll is running the same two freeze guards as the scenario freeze also apply (no pool auto-resume, no
  new planning / recall / ambient), so she stays idle between scenarios. Lifted when the run ends, is aborted or EndPlay.
- PIE run 3 (13:45 UTC, WaitingForOrder, customer seated, gpt-4o-mini): **overall PASS, checks=39 pass=39 fail=0
  warn=0 skipped=0.** allowed_outcomes PASS in all 5 scenarios (Ready: resume/keep_suspended/abandon; steps_broken
  #9001: replan/keep_suspended/abandon). Injections: ready_replan, steps_broken_resume and gate_violation(hybrid) all
  fall back with `outcome_not_allowed`; steps_broken_replan passes without fallback; the 7 earlier injections, execute
  refusal, stale_response and all side-effect checks PASS. No model dry-run fell back.
  Model data (not pass conditions): llm returned replan for 0 of 11 Ready plans (pre-experiment 3/20); in steps_broken
  llm chose replan for the StepsBroken sit plan and hybrid kept it suspended. clear_winner / near_tie / semantic_conflict:
  llm overrode the local watering-or-score choice, hybrid followed the score (semantic_conflict: llm organized the counter
  as the customer asked, hybrid watered first).
  Status at that checkpoint: dry-run implemented and rule-validated. See the execute-v1 section above for current status.
- PIE procedure: guide the customer to a table and sit down (state WaitingForOrder, do not order), wait until she stops
  talking, then `Cafe.PlanPool.Arbitration.RunAll`. Target: fail=0, skipped=0.

Pre-experiment data kept below (15% Ready -> replan in llm mode): pre-experiment semantic ambiguity that led to the
explicit replan rule; not a final experimental result.

## Plan-Pool LLM Arbitration Dry-Run (2026-11-14, Claude; built by user, automated PIE run PASSED except steps_broken skipped)

Baseline commit `2f4069f`. D-009 status: **LLM dry-run implemented** (not the full arbitration). Only reachable from a
loaded experiment scenario; normal play never calls it. `llm execute` / `hybrid execute` print `Not implemented`.

Files: new `Private/NPCAutonomyPlanPoolArbitration.cpp`; `Public/LLMClient.h`, `Private/LLMClient.cpp`
(`SendPlanArbitrationMessage`, own request-id counter, same OpenAI key/model/URL, 30 s timeout, `json_object` format);
`Public/NPCAutonomyComponent.h` (`FNPCPlanArbitrationRequest`, pending state); `Private/CafeExperimentCommands.cpp`;
`Docs/D009_DESIGN.md` (§6 dry-run notes, §10 status).

- Gates come from the production `ComputePlanPoolLocalDecision`. Allowed outcomes: Ready = resume/replan/keep/abandon;
  StepsBroken = replan/keep/abandon; Blocked = keep/abandon; Invalid = none (local `abandon`, listed as `locally_abandoned`).
- llm vs hybrid: identical context (scenario id/version/seed, scenario utterance, service phase, player pose, NPC
  emotion/energy/boredom/task pressure, up to 3 candidates with goal, remaining/current step, interruption reason,
  suspended seconds, gate, gate reason, allowed outcomes); hybrid adds concern score, breakdown, per-plan local
  default and the overall local default.
- Validation (whole-answer fallback to the local default captured at request time): bad JSON, unknown / duplicate plan
  id, missing candidate, outcome outside the gate, more than one resume, network error / timeout / HTTP error,
  stale response.
- Stale: request stores scenario id/version/seed/load time, pool fingerprint (ids, step index, attempt/failure/resume
  counts, retry time, last outcome, water plant, foreground plan, activity), and each candidate gate; any difference,
  or more than 45 s, discards the answer as `stale_response`. A Scenario.Reset while pending therefore yields a stale result.
- Pending guard: one arbitration request at a time; rejected while planning or memory appraisal is in flight; the
  callback is bound to the component (no call after destruction).
- Logs `[PlanPoolArbitration]`: requested (id, scenario, mode, gates + allowed, scores_provided, local default,
  model), request context JSON, received (raw, latency, prompt/completion tokens), per-plan local/model/final/source,
  resolved (final, overrides_local, fallback + reason, `pool_unchanged`). Research events
  `plan_pool_arbitration_requested|received|rejected|resolved`.
- Dry-run has no side effects: no plan moved/removed, no activity, no counter or cooldown change, freeze kept.
  (The snapshot capture for the context is read-only.)
- `Cafe.PlanPool.Arbitration.Inject <llm|hybrid> <valid|multi_resume|unknown_plan|gate_violation|missing_candidate|duplicate_plan|bad_json|network_error>`
  feeds a synthetic answer through the same validator (no network, no tokens).

Automated test (preferred, NOT compiled / NOT PIE-run yet): `Cafe.PlanPool.Arbitration.RunAll` (abort:
`Cafe.PlanPool.Arbitration.AbortAuto`). Needs an empty pool and no loaded scenario; waits for an idle NPC before each
load (max 240 s). Runs, per scenario: load (seed 1) -> local dryrun -> llm dryrun -> hybrid dryrun (each waits for its
result, max 50 s) -> injections -> side-effect check -> reset. clear_winner also: injections valid / multi_resume /
unknown_plan / missing_candidate / duplicate_plan / bad_json / network_error, llm+hybrid execute refusal, and a stale
test (llm request, immediate Reset, answer must be `stale_response`). invalid_target: inject valid; steps_broken:
inject gate_violation. About 11 model requests. Verdicts are structural only (complete, gate-respecting, side-effect
free, correct fallback); model preference is recorded in the detail, never a pass condition. A model dry-run that falls
back (network / invalid output) is WARN. A scenario whose load preconditions fail (e.g. steps_broken needs the
customer standing in the cafe) is SKIPPED. Summary: `[PlanPoolArbitration] auto:` lines + overall line; research
event `plan_pool_arbitration_auto_finished`.

PIE result (`Cafe.PlanPool.Arbitration.RunAll`, log 10:54-10:55 UTC / 19:54-19:55 JST, model gpt-4o-mini):
overall PASS, checks=27, fail=0, warn=0, skipped=1. One compile error first (helper named `Serialize` collided with
`UActorComponent::Serialize`; renamed `SerializeJson`), then built.

| Check | Result |
|---|---|
| local / llm / hybrid dry-run produce complete results (clear_winner, near_tie, semantic_conflict, invalid_target) | PASS, no fallback, latency 1.3-2.2 s, prompt 508-730 / completion 77-113 tokens |
| llm context has no concern_score; hybrid has it | PASS (0 of the llm contexts contain `concern_score`) |
| Injected multi_resume / unknown_plan / missing_candidate / duplicate_plan / bad_json / network_error | PASS, each falls back with the matching reason, pool unchanged |
| Injected valid answer | PASS, no fallback |
| llm / hybrid execute | PASS, `Not implemented`, pool and NPC unchanged |
| Stale: request then immediate Reset | PASS, `stale_response:scenario_reset` |
| Dry-run side effects (all scenarios) | PASS, pool, counters and freeze unchanged |
| invalid_target: Invalid watering plan | PASS, always `final=abandon source=local_forced_invalid` |
| steps_broken | **SKIPPED**: load rejected, the customer was not in the service scene (`player_no_longer_present`, plan judged Invalid). Gate-violation injection and the StepsBroken allowed-outcome check are still unverified in PIE. |

Recorded model behaviour (data, not pass conditions):
- clear_winner: llm resumed check_supplies #9002 and set watering #9001 to `replan`; hybrid followed the score (watering) and abandoned the low inspect plan.
- near_tie: both resumed #9002 like local; llm set #9001 to `replan`.
- semantic_conflict: llm followed the customer's words (resume organize counter #9002, keep watering); hybrid followed the score (watering #9001), i.e. the scores outweighed the utterance.
- invalid_target: both agree with local (#9002).
- Observation: without scores the model uses `replan` on Ready plans whose steps are intact; with replan not yet executable this is only logged. Worth checking the prompt wording before execute.

To finish: run RunAll again (or just the steps_broken part) with the customer standing inside the cafe.

Manual commands (equivalent, for single checks):

```text
Cafe.PlanPool.Scenario.Load clear_winner 1
Cafe.PlanPool.Scenario.Resolve local dryrun
Cafe.PlanPool.Scenario.Resolve llm dryrun        (wait for "[PlanPoolArbitration] resolved")
Cafe.PlanPool.Scenario.Resolve hybrid dryrun
Cafe.PlanPool.Arbitration.Inject llm multi_resume
Cafe.PlanPool.Arbitration.Inject llm unknown_plan
Cafe.PlanPool.Arbitration.Inject hybrid bad_json
Cafe.PlanPool.Scenario.Resolve llm execute       (expect Not implemented)
Cafe.PlanPool.Scenario.Show                       (pool unchanged)
Cafe.PlanPool.Scenario.Resolve llm dryrun  then immediately  Cafe.PlanPool.Scenario.Reset   (expect stale_response)
then for near_tie, semantic_conflict, invalid_target, steps_broken: Load, Resolve local/llm/hybrid dryrun, Reset
(steps_broken also: Cafe.PlanPool.Arbitration.Inject llm gate_violation)
```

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

Run the v2 concern score checks above before changing any planning or memory triggers.

1. Keep normal play on the temporary local resolver. Real `replan` generation and normal-play LLM arbitration are
   explicitly outside the current slice.
2. The user chose to defer the three exact natural-play branches (same-plant invalidation, pooled-seat consent reuse,
   movement-key seated exit). They remain residual risks but do not block this experiment regression.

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

- Memory, emotion, boredom, energy, recall, and new-plan trigger formulas.
- Plan-generation frequency or action library.
- Blueprints, animations, character assets, or seat offsets unless a failing checkpoint proves they are involved.
