# Current Task

## Judgment-mode switch A-E for judgment 1 (2026-12-28, D-015; PIE: B, D, E passed once each; repeated tidying still open)

Reason: after the midterm, professors asked why a local score is needed (Kusumi: let the LLM set the weights; Mano: a
better LLM may be enough). In normal play the LLM took no part in "when to switch". The research question becomes how
the LLM and local code should share this decision.

`Cafe.JudgmentMode` (research mode ON, normal play only):
| Mode | LLM sees | Final decision |
|---|---|---|
| demo (default) | - | local score at reply time, step keeps running (unchanged midterm behaviour) |
| A | dialogue context only | LLM |
| B | + remaining seconds, later steps, plant moisture | LLM |
| C | + B + local scores and suggestion | LLM |
| D | dialogue context only; returns `request_weight` 0-85 | local score with that weight |
| E | - | local score, fixed weight 45 |

- Default since the first PIE: she keeps working while the reply is generated. B/C see the work expected to be left when the
  reply arrives (running average of the latency); D/E and the fallback score the work really left at that moment.
  `Cafe.JudgmentFreeze 1` restores the frozen step for controlled comparisons (visible pause of about 5 s).
- The judgment is an extra field in the existing reply request: no additional LLM call. Shared rule in A-E: the reply does
  not say when she starts; the fixed "please wait" line is still added locally.
- A-E and demo share one formula and one zero point (`Cafe.CustomerDeferral.NeutralSeconds`, 6 s). The old experiments
  keep their frozen 3 s formula.
- Invalid or missing judgment -> fixed-weight local result, logged as `local_fallback`. Never repaired.
- "Dialogue only" still includes the ordinary dialogue context (current activity name, plan goal, thirsty plant IDs),
  because the reply needs it. It has no remaining time or score.
- Files: new `SwitchJudgment.h`, `NPCAutonomySwitchJudgment.cpp`, `SwitchJudgmentTests.cpp`; wiring in
  `NPCAutonomyComponent.*`, `LLMClient.cpp`, `NPCActionQueueComponent.h` (`IsWorkPaused`).
- Backup of all uncommitted source/docs before this change: `Saved/Backups/pre_judgment_flow_20261228/`.
- Events: `switch_judgment_started|resolved|applied|abandoned`. Log prefix `[SwitchJudgment]`.

Build: editor target **Succeeded** 2026-12-28 (first try ran out of compiler memory; use `-MaxParallelActions=4`).
Unit tests (headless editor, no API) 2026-12-28: `Cafe.SwitchJudgment` 1/1 and `Cafe.StepSwitch` 2/2 passed.

First PIE (user, 2026-12-28 21:27, mode B, log `LLMNPCPrototype.log`): "she stands still for a while when asked to clean
the table while watering". Causes from the log:
1. The freeze itself: 5.23 s and 5.10 s. Fixed: no freeze by default.
2. The model chose `clean_table` in WaitingForOrder; the queue rejected it silently, twice, so she stood idle for about 42 s
   after promising. Fixed: outside Served / meal confirmation, `clean_table` is routed to `request_task tidy_area`.
3. The new `decision` field clashed with the reply's own top-level `decision` (wrong value there in 2/2). Fixed: the field is
   now `switch_choice`, prompt `switch_judgment_prompt_v2`. The two v1 utterances must not be mixed with later data.
Seen but not changed: the model said すぐに in 2/2 replies although told not to; v2 names the word explicitly.

Second PIE (user, 2026-12-28 21:33-21:36, mode B): user reports she no longer gets stuck. Log confirms:
- Small talk while watering (「いい天気ですね」, 8.55 s left): `Frozen=false`, she kept watering and finished (moisture 95.3). Check 3 passed.
- The table cleanup in this run came after a served meal, with no judgment started. **The original case (asking to tidy while she
  waters) does not appear in this log**, so check 1 and the clean_table rerouting are still open.
- User then reported "tidies normally" (21:38). No play session newer than 21:36 exists in the logs, so this fits the post-meal
  cleanup; check 1 (request while she is watering) stays open until a log shows it.
- Small talk returned no `switch_judgment` and was logged `local_fallback`. Relabelled afterwards as `no_request` (label only).

Third PIE (user, 2026-12-28 21:39-21:41, mode B, prompt v2): 「テーブルを片付けてください」 while watering, twice; she tidied 0/2.
- Both replies accepted or acknowledged the request but had `actions: []` and no `switch_judgment` (2.90 s and 11.87 s left).
  Likely cause: v2 said "the reply only acknowledges the request"; v1 returned an action in 3/3. Not proven, two samples.
- Second time she also stopped watering and stood idle about 14 s: the unused `embodied_response` template default `stop` was obeyed.
- The user's "tidies normally" (21:38) is therefore superseded.
Fixes: prompt `switch_judgment_prompt_v3` (actions still required; the wording rule covers only `reply`); a clear tidy request without
an action gets `request_task tidy_area` locally (event `player_task_missed_by_model`; all modes, exclude or report these in data);
a default `stop` with nothing requested no longer interrupts her in A-E. Watering requests have no such local safety net.
v1/v2/v3 utterances must not be mixed. Build Succeeded, unit tests 3/3; prompt v3 has not been tried with the real model.

Fourth PIE (user, 2026-12-28 21:47-21:49): mode B set and watering ran, but no player utterance reached the NPC (no dialogue request,
dialogue UI never toggled), so prompt v3 and the fixes are still untested. The step lasts only about 12 s, which is tight for typing.
Also seen: watering ended as completed at moisture 93.7 with needsWater=1 (cleared only at 95); not changed.

One-line test (added 2026-12-28, `CafeExperimentCommands.cpp`; built, unit tests 3/3, NOT PIE-tested):
`Cafe.Demo.Ask <demo|A|B|C|D|E> [seconds left=10] [PlantID=Plant_01] [utterance]` sets the mode, runs `Cafe.Demo.Water <ID> 40` and sends
the utterance (default 「テーブルを片付けてください」) through the Send-button path when that much watering is left. It logs the exact time left.
It replaces the manual typing in checks 1-3 below.
Fifth PIE (user, 2026-12-28 22:01-22:05): the command failed 3/3 ("NPC or dialogue not found"): it looked for the action queue on the
service manager instead of the maid actor. Fixed. Full build Succeeded and unit tests 3/3 at 22:07; the fixed command is NOT PIE-tested. Because it failed before setting the mode, this whole session ran in `demo`:
- 「打扫一下桌子」 while watering, after a served meal, 9.24 s left at the reply: local 51.5 vs 60 -> customer now; cleanup 3/3 steps done. The reply
  took 4.87 s; she did not stand idle.
- No evidence yet for mode B, prompt v3 or the missed-action safety net.

Sixth PIE (user, 2026-12-28 22:08-22:13, prompt v3, `Cafe.Demo.Ask B|D|E`, 1 run each, before ordering): **checks 1 and 2 passed**.
Same utterance 「テーブルを片付けてください」, sent with 10.0 s left:
| Mode | Source | Left at reply | Old vs customer | Latency | Result |
| B | model_decision (normal) | 5.43 s | 62.0 vs 60 (not shown to the model) | 5.68 s | finish first |
| D | model_weight 45 (normal) | 4.46 s | 65.9 vs 60 | 5.53 s | finish first |
| E | local_fixed_weight 45 | 4.80 s | 64.4 vs 60 | 5.18 s | finish first |
All three: watering finished, waiting line spoken, held action dispatched, tidy plan 2/2 completed; tidying began 13.5-14.6 s after the utterance.
Every reply contained `request_task tidy_area`; the local safety net was not used, no fallback.
Limits: one condition, one run each, all three agree, so this shows the mechanism works, not that the modes differ. D returned exactly the
anchor 45, which makes it identical to E here. B's reason only restated the request and did not mention the remaining time.
Open problem (3/3): about 9 s after the requested tidying she plans the same tidying again (inspect, tidy, collect_tableware) and
collect_tableware fails because there is no tableware. `RequestPlayerTask` sets `dining_area_needs_tidy`, which apparently stays set.
Fix (2026-12-28, built, NOT PIE-tested): only `collect_tableware` clears that tag and the requested tidy plan has no such step, so
`ClearActivePlan("completed")` now clears it for a customer-requested tidy plan, unless the service state is Served. All modes incl. `demo`.
Check: after the requested tidying the log shows `dining_area_needs_tidy cleared` and she does not plan the same tidying again.
Not tested: A, C, urgent/relaxed wording, small talk with v3, `demo` regression of the clean_table reroute.

PIE checks (user; about 1 API request per utterance):
1. `Cafe.JudgmentMode B`, `Cafe.Demo.Water <ID> 40`; with about 8-10 s left say 「テーブルを片付けてください」. She keeps watering,
   then the badge shows 判断1（方式 B） and she really goes to tidy; log has `Frozen=false` and `Source=model_decision`.
2. Same with D: `Source=model_weight` and a weight; with E: `local_fixed_weight`.
3. In B, only chat (「いい天気ですね」): watering continues during and after the reply.
4. `Cafe.JudgmentMode demo`: same behaviour as before this change.

Not verified: all runtime behaviour, whether gpt-4o-mini fills the new field reliably.

## High-contrast dialogue input box (2026-12-11, user requested; built, NOT PIE-tested)

Problem: viewers of the demo said the chat input box was too faint to see.

Change (C++ only, `WBP_LLMDialogue.uasset` untouched; `ULLMDialogueWidgetBase::ApplyInputBoxStyle`, called in
`NativeConstruct`):
- Input box background: near-black rounded box, 88% opaque, light outline (2 px); outline turns sky blue (3 px) while
  focused. Text and caret white, padding 14x10, font size at least `InputMinFontSize` (default 22, Blueprint size kept
  if larger).
- New properties (category `NPC Dialogue UI|Input`): `bHighContrastInput` (default true; false restores the Blueprint
  look), `InputMinFontSize`.
- Log: `[DialogueUI] Input box high-contrast style applied (font N)`.

Build: `LLMNPCPrototypeEditor Win64 Development` **Succeeded** 2026-12-11.

Crash fix (2026-12-11): the first version crashed the editor on Play (EXCEPTION_ACCESS_VIOLATION in Slate prepass,
right after the style log line). Cause: UE 5.7 `UEditableTextBox::SetWidgetStyle` calls
`SEditableTextBox::SetStyle(&InStyle)`, which keeps the pointer; our argument was a local, so Slate read freed stack
memory. Fix: after `SetWidgetStyle(Style)` call `SetWidgetStyle(InputTextBox->GetWidgetStyle())` so Slate points at
the UMG widget's own `WidgetStyle` member. Rebuilt: **Succeeded**. Not yet re-run in PIE.

PIE checks (user):
0. Press Play: the editor must not crash when the dialogue widget is created.
1. Open the dialogue with an NPC: the input box is a dark box with a white outline, readable over bright scenes;
   the hint 「メッセージを入力（Enter で送信）」 is visible.
2. Type Japanese text: white, large; outline is blue while typing; Enter still sends and clears the box.
3. Check the log line above appears once per widget construction.
4. Optional: also check over Pixel Streaming / the recorded demo resolution.

Not verified: all runtime behaviour, including hint-text contrast (Slate draws the hint dimmer than typed text).

## Wider "finish this step first" window for the demo (2026-12-09, user requested; built, NOT PIE-tested)

Problem: in research mode ON she switched to the customer even with ~3.7-4.3 s of watering left (log 2026-12-09
11:48/11:49: `Remaining=3.71s Old=55.8 ... Customer=60.0 -> customer now`). Not a bug: D-012 reused the D-010
finish convenience `G(t)=40*(3-t)/(3+t)`, which is negative above 3 s; with medium commitment old = 60 + G(t) versus
customer 60, so she only finished first below 3 s, measured when the LLM reply arrives (~6 s after the player spoke).

Change (D-012 amendment in DECISIONS.md):
- `StepSwitchScoring.h`: new overload `FinishBonus(Seconds, NeutralSeconds)` = `40*(N-t)/(N+t)`; the frozen 3 s
  version is unchanged (experiments and `StepSwitchScoringTests` still use it).
- `NPCAutonomyComponent.cpp`: CVar `Cafe.CustomerDeferral.NeutralSeconds` (default **6**, clamped 0.5-60) used only in
  `ShouldFinishCurrentStepFirst` (normal play). Log line and `customer_deferral_scored` event now include
  `Neutral` / `neutral_seconds`.
- Effect with N=6 (medium commitment): finish first when less than 6 s remain at reply time, e.g. 3.71 s -> old 69.4 >
  60, 4.31 s -> 66.6 > 60, 1 s -> 88.6. Tune live with `Cafe.CustomerDeferral.NeutralSeconds 8` etc.
- Not changed: experiment scoring (D-010/D-011), prompts, research-mode OFF path, held-action timeout (remaining + 6 s).
- Slides: slide 10 example (残り1秒 +20 -> 水やり80) uses N=3; with N=6 the 1 s value is +28.6 (水やり 88.6).

Build: `LLMNPCPrototypeEditor Win64 Development` **Succeeded** 2026-12-09 (no UE process running). User test results: none yet.

PIE checks (user):
1. ON: `Cafe.Demo.Water <ID> 40`; when the badge shows about 10-12 s left, say 「テーブルを片付けてください」.
   Expect `[CustomerDeferral] scored ... Remaining=<6s Neutral=6.0s ... -> finish step first`, note
   判断1: このステップを終えてから対応, 「少々お待ちください…」, watering completes, then tidy.
2. ON, speak right after watering starts (> 6 s left at reply): expect `-> customer now` (still a real judgment).
3. OFF (F9), same timing as 1: she stops at once (`research mode OFF: customer now`).
4. Optional: `Cafe.CustomerDeferral.NeutralSeconds 3` reproduces the old behaviour.

Not verified: all runtime behaviour.

## NPC subtitle moved to bottom centre with adaptive wrapping (2026-12-02, user requested; built, NOT PIE-tested)

Problem: the NPC reply text (`ResponseText` in `WBP_LLMDialogue`) sat at the top-left and was covered by
the on-screen debug log.

Change (C++ only, the `.uasset` is untouched; `ULLMDialogueWidgetBase`):
- New properties `bPlaceResponseAtBottom` (default true), `SubtitleWidthFraction` (0.7),
  `SubtitleBottomMargin` (48 Slate units).
- `NativeConstruct` re-anchors `ResponseText`'s CanvasPanelSlot: horizontally stretched over the centre
  70% of the screen, bottom-anchored 48 units above the bottom edge, auto-sized height.
- Wrapping: `AutoWrapText` on and `WrapTextAt = 0` when at the bottom, so lines wrap at the slot width
  (follows the window size). Text centred, black drop shadow for readability.
- Font: `SubtitleFontScale` (default 1.3) multiplies the WBP font size once; log
  `[DialogueUI] Subtitle font size X -> Y` shows the result. User asked for slightly larger text.
- One-time log `[DialogueUI] WBP slot ...` prints the Blueprint's original anchors/offsets of
  ResponseText, InputTextBox and SendButton (to check overlap with the input box).

Build: `LLMNPCPrototypeEditor Win64 Development` succeeded 2026-12-02.

PIE checks (user):
1. Talk to the NPC: the reply appears at the bottom centre, not top-left; the debug log no longer covers it.
2. A long reply (3+ lines) wraps inside the centre band and grows upward; nothing goes off-screen.
3. Resize the PIE window / try a narrow window: wrap width follows the window.
4. Open full dialogue (input box visible): check whether the input box or Send button overlaps the
   subtitle; if it does, send the `[DialogueUI] WBP slot` log lines.
5. Pixel Streaming / packaged build: same as 1-2 (not yet checked).

Not verified: all runtime behaviour above.

## Faster plant drying for demos (2026-12-02, user requested; built, NOT PIE-tested)

Goal: let the watering task start soon after play begins (demo of the research-mode switch).
- `WaterablePlantActor` constructor: `MoistureDecayPerSecond` 0.1 -> **0.15** (1.5x).
- `BeginPlay` stagger (`bRandomizeInitialMoisture`, still deterministic per PlantID): initial moisture 69..100 ->
  **35..49** (`49 - Hash % 15`). Header comment updated.
- No asset overrides: neither property name appears in `BP_WaterablePlant` or the three placed plant actors, so the
  C++ defaults apply. Experiment fixtures that set moisture explicitly (formal / step-switch / `Cafe.Demo.Water`) are
  unaffected.
- Consequence: every plant starts below `NeedsWaterEnterMoisture` (60), i.e. already "needs water"; plants starting
  below 40 begin at the middle reminder tier and with a higher plant concern score. The NPC may therefore go to water
  soon after start, possibly overlapping the first reception. `Cafe.Plant.DecayScale` still scales decay at runtime.
- Static check: `LLMNPCPrototypeEditor Win64 Development` build **Succeeded** 2026-12-02 (no UE process running).
- User test results: none yet. PIE check: `Cafe.Plant.List` right after start should show moisture 35..49 per plant,
  falling by about 0.15/s (9 per minute); watering should be chosen soon after start.

## Research-mode ON/OFF demo switch (2026-12-01, D-014; built, NOT PIE-tested)

Goal: live comparison "with / without this study" for presentations. Default for normal play: **ON** (= behaviour
before this change). Mode is a global CVar, so it survives F10 restart; packaged start in OFF:
`-ExecCmds="Cafe.ResearchMode 0"`.

### Changes
- `NPCAutonomyComponent`: CVar `Cafe.ResearchMode` (1/0), `IsResearchModeEnabled/SetResearchModeEnabled`,
  `IsNormalPlayForResearchMode` (no step-switch / plan-pool experiment, validation or arbitration run).
  - Judgment 1: `ShouldFinishCurrentStepFirst` (shared by the embodied-policy override and the held-action path of
    D-012) returns "customer now" in OFF after the eligibility checks; ON is unchanged. `Cafe.CustomerDeferral 0`
    still disables deferral in both modes.
  - Judgment 2 ON: `ApplyPlanPoolLocalDecision` unchanged except `MaybeThankPlayerForWatering` after a
    `target_no_longer_needs_water` abandonment: if the plant's last player watering is later than the plan's
    suspension time, speaks 「あ、お水をあげてくださったんですね。ありがとうございます。」 (fixed, `SpeakAutonomyLine`).
  - Judgment 2 OFF: `TryResumeBestSuspendedPlan` -> `TryResumeSuspendedPlanWithoutResearchJudgment`: newest plan,
    no score / threshold / rival; with `bIgnoreWaterNeedForResume` the gate ignores `target_no_longer_needs_water`,
    `IsActivityAvailable`/`GetActivityUnavailableReason` skip the water world-state tag and plant scene-target filter,
    and `ForcedWaterPlantID` binds the recorded plant though it no longer needs water. Watering then plays >= 1 loop
    (existing clamp). Service blocks, player release, missing/reserved plant still stop it.
  - Badge data: `GetResearchModeStepStatus` (activity, remaining seconds, plant moisture, pool size),
    `GetResearchModeRecentNote` (latest judgment, 12 s). Research events: `research_mode_changed`,
    `customer_deferral_skipped_research_off`, `research_mode_stale_plan_abandoned`, `research_off_resume`.
  - `RequestPlayerTask(..., bResearchDemo)` + `StartResearchDemoWatering(PlantID)`: one-step watering plan
    (goal 植物の水やり, trigger `research_demo:water_plant`).
- `WaterablePlantActor`: `LastPlayerWateringWorldTime` set when player watering adds moisture; console
  `Cafe.Demo.Water [PlantID] [moisture=40]` (sets plant dry, starts the real plan; `Cafe.Plant.NpcWater` is ambient
  and cannot be deferred or pooled, so it is unsuitable for this demo).
- `CafePanelSubsystem`: F9 toggles; top-left Slate badge added as game-viewport content (z 1000, hit-test invisible,
  painted into the back buffer -> visible in Pixel Streaming): 研究モード: ON / OFF（対照）, one-line description,
  current step + remaining seconds, latest judgment note (yellow). `CafePauseMenuWidget`: toggle button (useful when a
  browser swallows F9 in streaming).
- Not changed: scores, prompts, D-009/D-011 experiment code, LLM client.

### Static checks
- `LLMNPCPrototypeEditor Win64 Development` build: **Succeeded** 2026-12-01 (also first build that includes the
  uncommitted D-012/D-013 code; that code is compiled but still not PIE-tested). No UE process was running.
- `git diff --check` clean; NPCAutonomyComponent.cpp/.h CRLF kept (a `sed -i` turned the .cpp into LF once; restored
  to CRLF, diff shows only additions + 4 pre-existing deletions).
- Code-path review for OFF re-watering: gate, availability tag, scene-target filter, binding (`NeedsWater` skip) and
  the D-012 checks were each found and bypassed only under the OFF flag; no mid-activity availability re-check exists.

### User test results
- None yet.

### PIE checks (user)
Prep: `Cafe.Plant.List` for IDs; stand near a plant; optionally `Cafe.Panel.Plan` (P). Badge must show in the corner.
1. ON + nearly done: `Cafe.Demo.Water <ID> 40`; when the badge shows about 4-5 s left (LLM latency), send
   `Cafe.Say テーブルを片付けてください` (or type it). Expect note 判断1: このステップを終えてから対応, reply then
   「少々お待ちください。こちらを済ませたら、すぐに参ります。」, watering completes, then tidy; log
   `[CustomerDeferral] scored ... finish step first`, `releasing held action ... step_completed`.
   Too early -> note 判断1: 今すぐ切り替え (correct behaviour, retry later in the step).
2. OFF (F9) + same timing: note 研究モード OFF: 判断なし → 中断, she stops at once and tidies;
   log `[CustomerDeferral] research mode OFF: customer now`.
3. ON + player waters: `Cafe.Demo.Water <ID> 40`, ask to tidy early (> 5 s left) -> badge 保留中: 1; walk to the plant,
   F, water until moisture >= 95 (bar). When tidy ends: note 判断2 ... 水やり済み, thanks line, no watering; log
   `[PlanPool] abandoned ... target_no_longer_needs_water`, `[ResearchMode] player watered`.
4. OFF + player waters: same steps after F9. Expect note 研究モード OFF: 目標を確認せず保留計画を再開, she walks back and
   waters the full plant once, then idles; log `[ResearchMode] OFF resume ... staleTarget=1`,
   `[Watering] bound plant=<ID> why=research_off_resume_without_goal_check`.
5. Streaming: badge visible in the browser; toggle via pause menu if F9 is captured by the browser.

### Not verified
- All runtime behaviour above; LLM actually choosing `request_task` tidy in reception; deferral timing window with
  real latency; badge layout at 960x540 stream resolution and overlap with on-screen debug messages; F9 through the
  browser; packaged build / Arcware upload (cloud still runs the old package).

### Thanks performance for player watering (2026-12-04; built, NOT PIE-tested)
Request: in research mode ON, when the player already watered the plant, she stops, faces the player, does a
thanks gesture while saying the line, and only then goes on (before: line spoken while walking to the next task).
- `ApplyPlanPoolLocalDecision`: if `MaybeThankPlayerForWatering` (now returns bool) started the performance, it
  returns without resuming another kept plan; those are judged again after the hold.
- `StartResearchThanksPerformance` (only if research mode ON, normal play, service state Idle / WaitingForOrder /
  Served, action queue idle, no activity or active plan):
  1. face: player if within `ResearchThanksFacePlayerMaxDistance` (600 cm) via `EnqueueFacePlayer`, else the actor
     is turned toward the plant;
  2. gesture: existing montage `AM_Greet` (`ResearchThanksGestureMontage`, editable) via `Montage_Play`; no new
     assets. If missing/incompatible, no gesture (log `gesture=none`);
  3. hold: `EnqueueWait(max(ResearchThanksHoldSeconds=2.5, montage length + 0.3))` in the existing action queue.
     While the queue runs `CanRunAutonomy()` is false, so no plan / resume / ambient step starts; a customer command
     that takes over the queue clears it (no stuck state);
  4. smile morph (`ApplyExpressionMorphs("smile")`) and the same fixed line via `SpeakAutonomyLine`.
- Busy (service flow, queue running, ...): no forced performance, line only; log `thanks performance skipped (...)`.
  Choice: speak-only instead of postponing, because a delayed bow minutes later would no longer read as a reply.
- OFF unchanged (OFF never reaches this branch). Scores, prompts, D-009/D-011 experiment code unchanged
  (`IsNormalPlayForResearchMode` false there).
- Build `LLMNPCPrototypeEditor Win64 Development`: **Succeeded** 2026-12-04 (no UE process running). CRLF kept.
- PIE (user), scenario 3 (ON + player waters): `Cafe.Demo.Water <ID> 40`, ask her to tidy early (badge 保留中: 1),
  water that plant with F until moisture >= 95, stay within ~6 m of her. When tidy ends expect: she stops, turns to
  you, plays the greet/bow montage, smiles and says 「あ、お水をあげてくださったんですね。ありがとうございます。」,
  stays ~2.5 s (or montage length), then idles / continues; no walk-off during the line. Log:
  `[PlanPool] abandoned ... target_no_longer_needs_water`, `[ResearchMode] player watered <ID>; thanking the player.`,
  `[ResearchMode] thanks performance started. face=player gesture=AM_Greet ...`,
  `[ResearchMode] thanks performance hold ended. queue_busy=0`. Far from her: `face=plant`.
- Not verified: whether `AM_Greet` reads as a thanks bow (it is the greeting montage; its slot may not blend with
  standing idle), FaceTarget facing persisting after the hold, montage continuing ~1-2 s if a customer interrupts
  mid-hold, and everything at runtime.

### Open issue: who decides the switching timing in normal play (recorded 2026-12-02, not fixed)
- Paper framework (user decision, 2026-12-02): the LLM chooses "switch now" vs "finish the current step first",
  using the scene state plus the local scores / recommendation as reference; local code only filters and verifies.
- Current normal-play implementation (D-012): the deferral is decided locally by `ShouldFinishCurrentStepFirst` /
  G(t) scoring when the LLM reply arrives, and the "少々お待ちください…" line is a fixed local line, not LLM output.
  Only the D-011 step-switch experiment lets the LLM choose the timing.
- User considers the normal-play logic likely wrong relative to the framework. Paper first; fix later (move the
  timing choice to the LLM in normal play, keep local verification). Do not change before the user asks.
- Same gap for choosing which suspended plan to resume: the paper says the LLM chooses (with local scores as
  reference); normal play uses `ComputePlanPoolLocalDecision` / `ApplyPlanPoolLocalDecision` locally (the LLM only
  arbitrates in the D-009 experiment).
- Paper also lists as future work: travel distance is not in the scores (remaining time excludes walking), so
  avoiding pointless long round trips is a goal/evaluation criterion, not yet implemented.

## Deferral timing fix + customer-requested tasks (2026-11-30, user approved both; source changed, NOT built/tested)

- Evidence (editor log 13:12-13:30 JST, DLL 13:12): zero `[CustomerDeferral]` lines. 04:25:28 UTC she was watering,
  the LLM embodied policy `stop` interrupted it (`Reason=embodied_response_stop`) before any action reached the
  deferral check. Watering requests were refused because no interactive action could water ("今は水やりをすることが
  できません", action none) while the autonomy planner later watered anyway; tidy requests outside State served were
  blocked by the clean_table rule.
- Fix A (D-012 amendment): `ShouldFinishCurrentStepFirst` helper (same score); called in
  `HandleEmbodiedResponseRequested` for a preserved task step -> policy becomes continue when finishing wins.
- Fix B (D-013): `request_task` action (prompt list + rules), `plants_needing_water` added to the interactive context,
  `ULLMClient::RouteStrategyAction` routes it to `UNPCAutonomyComponent::RequestPlayerTask` (also for held actions);
  rejection lines 「……あ、今はどの植物もお水が足りているようです。」/「申し訳ありません、今はそちらをお手伝いできないようです。」.
- Static: CRLF preserved, targeted diff check clean, signatures checked. Not compiled, no PIE.
- PIE checks: idle + thirsty plant + 「水やりしていただけますか」 -> `[PlayerTask] ... accepted`, `plan created`, she waters;
  no thirsty plant -> she declines (or the rejection line). Idle + 「テーブルを片付けて」 before ordering -> tidy plan.
  While watering, speak near the end -> `embodied policy stop -> continue`, then with an action
  `scored ... finish step first`, line, `releasing held action ... step_completed`.

## Normal-play customer deferral + "please wait" line (2026-11-30, user requested; source changed, NOT built/tested)

- User chose: normal play may defer a customer request, decided by the step-switch local score (D-012), with a fixed line.
- Finding: before this, normal play never deferred: the LLM embodied policy only chose continue/soft_pause/stop/
  transition for the body, and strategy actions were broadcast immediately; deferral existed only in the console
  StepSwitch experiment.
- `LLMClient.cpp`: before each strategy action broadcast (single action and both action_sequence paths) asks
  `UNPCAutonomyComponent::TryDeferCustomerActionUntilStepBoundary`; if held, the reply still plays and
  `CustomerDeferralLine` is queued after it (or spoken directly if the reply is empty). New player requests cancel a
  held action. `DispatchHeldCustomerAction` broadcasts it later.
- `NPCAutonomyComponent.h/.cpp`: CVar `Cafe.CustomerDeferral` (default 1); eligibility = BuiltInQueue task step of the
  active plan still running, not ambient/seated, no experiment running, remaining work known; score via
  `ComputePlanConcern` + `StepSwitchScoring::FinishBonus` exactly as D-010; on defer resumes a soft-paused step, sets a
  remaining+6 s timeout. `AdvanceOrFinishPlan` step boundary parks remaining steps / completes plan, then dispatches.
  `InterruptAutonomy` dispatches a held action on exit (teardown reasons drop it). Logs `[CustomerDeferral]`.
- In practice the formula defers only when the current step is nearly done (G(t) > 0 means < 3 s left for an equal-
  commitment task plan; low-commitment plans need < ~0.7 s). This is by design of D-010, not a bug.
- Static only: targeted `git diff --check` clean, CRLF preserved, signatures checked. NOT compiled, no PIE, not packaged.
- PIE check: let her water a plant / do a task, speak a service request (e.g. 「席に案内してください」) near the end of the
  step: expect `[CustomerDeferral] scored ... -> finish step first`, the reply then 「少々お待ちください…」, step finishes,
  `releasing held action ... step_completed`, then the guide starts. Early in a long step expect `-> customer now`.
  Also: `Cafe.CustomerDeferral 0` restores immediate behavior; F10 restart while held; new utterance while held.
- Cloud demo still runs the previous package; a rebuild + repackage + re-upload is required for Arcware.

## Git checkpoint requested (2026-11-25)

- User requested a local Git commit of the latest project, superseding earlier no-commit instructions for this
  checkpoint only. Include pending experiment code, demo UI/navigation fixes, streaming/upload tools and docs.
- Exclude ignored Secrets, Deploy upload archives/staging, Windows packages, Saved logs and runtime data.
  Checked candidate text for common credential patterns and the current environment API key; no matches found.
- Preserve existing raw-Git/LFS asset storage; stage only real changed paths rather than converting unchanged
  assets through the LFS filter. One changed Plant_02 external actor remains managed by LFS.
- No new UE build, packaging, live API test or gameplay test for this commit; prior verification remains as
  recorded below. No remote push requested or performed.

## Cloud demo live on Arcware: share-link acceptance passed (2026-11-24 21:22 JST)

- Public URL (unauthenticated share link, Project 1): https://share.arcware.cloud/share-10930ed4-8c8a-47ca-83cd-98780d9dda6d
  Share ID "Interview Demo": max 50 uses, ends 30/11/2026 21:56, AFK overwrite on. Trial: 60 min total, expires
  09.12.2026 18:57. Runs on Arcware host (Windows Server 2022, RTX 5090); independent of the user's PC.
- Final Unreal args: `-PixelStreamingWebRTCFps=30 -PixelStreamingWebRTCMaxBitrate=1500000 -ExecCmds="t.MaxFPS 30,
  r.SetRes 960x540w,PixelStreaming2.Encoder.MinQuality 0"` (a leftover `-ExecCmds="t.MaxFPS 60"` also present;
  both executed, final t.MaxFPS=30). Reason: viewer path from LA measured ~0.3-2 Mbps; 1080p/720p dropped to 2-8 fps.
- User reports the incognito share-link acceptance complete. Log `Arcware-b6e50cd2-....log` (12:20:33-12:22:41 UTC)
  confirms: map load 0.12 s, stream cursor on, viewer joined, reception approach/greeting, cursor toggle, player
  dialogue sent, key file loaded, two OpenAI calls HTTP 200, LLM-driven guide to Table_01, player seated ->
  WaitingForOrder, F10 pause, restart reload (0.10 s, cursor re-applied), viewer left. No NAV_FALLBACK, no errors
  other than expected VOICEVOX/STT/emotion connection refusals. Wall crossing: user report only (diag off).
- Not deployed/verified: voice (TTS/STT/emotion), "quit game" on cloud, second visitor after quit, mobile phone on
  the cloud URL, long sessions, concurrency. Each visitor session starts a new instance (new log GUID per session).
- Guide: `Docs/DEMO_GUIDE_JA.md`; submission draft: `Docs/SUBMISSION_DRAFT_JA.md`. Nothing sent on the user's behalf.

## Cloud deployment: Arcware feasibility check (2026-11-24 evening; docs only, no account/upload yet)

- Deadline: submit URL by 2026-11-25. Free trial only; no paid resources without explicit consent.
- Arcware docs (docs.arcware.cloud, read via fetch 2026-11-24; verify in the real console):
  - UE 5.7 listed "Active"; "Both Pixel Streaming & Pixel Streaming 2 plugins are supported", never both.
    Project enables only PixelStreaming2 (uproject checked).
  - Upload: "Zip your package folder"; virus scan + "Gauging" (checks plugin and "if the package is starting
    properly"). Exe position inside zip not documented. Trial: 15 days, 60 streaming minutes total, 1 project,
    2 concurrent streams, 10 GB, 1080p max, no credit card. Upgrades are manual and trigger billing
    immediately after accepting terms - never click upgrade.
  - Project Settings: Unreal Startup Arguments (Simple) / Expert Mode (-ExecCmds, ResX...). `-ini:` pass-through
    NOT documented. No environment-variable or secret setting found. Outbound internet NOT documented.
  - Max instance run-time (minutes, counts from first client connect), AFK timeout (default shown 600 s +
    10 s countdown), Reconnection threshold (billed), Hovering Mouse / Mouse Lock setting, share links
    (`share.arcware.cloud`, token in URL). Preview "spins up an instance". Whether preview/idle counts toward
    trial minutes and what happens after the app quits: NOT documented. Logs only for development builds.
- Package facts: `Windows/` 1.5 GB, executable 17:51 JST (after quit-menu source 17:47), Development build
  (`LLMNPCPrototype.exe`, not Shipping; .pdb present). Packaged `Saved/` contains NPCMemory
  `sumiha_memories.json`, 7 ResearchLogs JSONL, Logs, Crashes, CrashReportClient config: exclude from upload.
- Gaps requiring changes before upload: (1) API key is read only from env var `OPENAI_API_KEY`
  (`LLMClient.cpp:145`) and Arcware has no env setting; (2) VRM4U offscreen crash bypass depends on an
  `-ini:` argument that may not pass through and may not be used in Gauging; (3) stream cursor auto-detect
  needs `PixelStreamingConnectionURL=`/`PixelStreamingURL=` on Arcware's command line (unknown).
- Speech: VOICEVOX/STT/emotion/Style-Bert-VITS2 services will not exist in Arcware; first cloud target is
  text dialogue + NPC actions. Voice not deployed or verified.

### Hosting changes (user chose key file in upload package; source changed, NOT built/packaged/tested)

- `LLMClient.cpp` `GetOpenAIApiKey`: env `OPENAI_API_KEY` first (local behavior unchanged); else reads
  `<ProjectDir>/Secrets/openai_api_key.txt` once (cached), logs only path + loaded/missing, never the key.
  In the package this is `Windows/LLMNPCPrototype/Secrets/` - added only to the upload stage, not to Windows/.
  User should create a dedicated demo key with a spending limit and revoke it after the interview.
- `DefaultEngine.ini`: `[/Script/VRM4U.VrmRuntimeSettings] bDropVRMFileEnable=False` (plugin default is false;
  runtime VRM drop unused). Removes dependence on the `-ini:` launch override for the offscreen crash,
  including Arcware Gauging launches. Local scripts keep passing the override harmlessly.
- `CafePanelSubsystem.cpp`: stream cursor auto mode now enables on any `-PixelStreaming` argument.
- `.gitignore`: `Secrets/`, `**/Secrets/`, `openai_api_key.txt`, `Windows/`, `Deploy/` (none were tracked).
- New `Tools/New-ArcwareUploadZip.ps1` (preview default, `-Run`, `-KeyFile <path>`, `-KeepPdb`): robocopy
  `Windows/` to `Deploy/ArcwareStage_<stamp>` excluding `LLMNPCPrototype\Saved`, `Engine\Saved`, `*.pdb`;
  copies key file to stage Secrets; aborts if Saved/JSONL/memory/dmp remain; zips stage contents at zip root
  (exe at root). Parser: 0 errors; preview ran against 17:51 package (5 paks, 638 MB). Zip not created yet.
- User chose to reuse the existing key (cannot log in to the OpenAI platform now; low balance). Risk noted:
  key stored in the Arcware upload and cannot be revoked quickly. Script gained `-KeyFromEnv` (reads
  OPENAI_API_KEY from process/user/machine scope, never prints it); preview found it in Process scope.
- 18:48 JST user repackaged; 18:51 ran `-KeyFromEnv -Run`. Agent inspection: zip had 106 entries but PS 5.1
  `CreateFromDirectory` wrote backslash separators (non-standard; may extract flat on Linux). Renamed it
  `..._BACKSLASH_DO_NOT_UPLOAD.zip`; script now writes entries with "/" and self-checks. Rebuilt from the same
  stage: `Deploy/LLMNPCPrototype_Arcware_20261124_185059_fixed.zip`, 814 MB, 106 entries, 0 backslashes,
  exe at root, 5 paks, Secrets/openai_api_key.txt present, 0 Saved/JSONL/memory/dmp/pdb. Not uploaded yet.
- User screenshot (Arcware Cloud 1.19.11): account ACTIVE TRIAL, tenant `LLMNPCPrototype`, `Project 1`
  created (Status Disabled, "No package released yet", Instances 0/2, Run time 0.0d). Usage 0 of 60 min.
  Trial expires 18:57 09.12.2026 (covers the 2026-11-27 interview). Projects usage 1/1. No upload yet.
- 19:17 JST upload received (user screenshot): `LLMNPCPrototype_Arcware_20261124_185059_fixed...`, upload id
  9817ccbf-d6ff-4c0b-90f9-0e4a7bc425c5, Auto-release off, status "Av scanning" (step 2 of 4: upload -> AV ->
  Gauging -> release), UE Version "Unknown" so far, estimated removal 22.02.2027. Gauging NOT yet passed.
- 19:25 JST (user screenshot): 814.0 MB, UE Version `5.7.4.0 (PSv2)`, AV + Gauging passed, status
  "Ready to release". Per Arcware docs Gauging checks the plugin and that the package starts; this is the first
  evidence the package launches on their host without the VRM4U crash. Not released, no stream started yet.
- 19:29 JST user clicked Release: status "ROLLING OUT", removal "Kept while released". No stream yet.
- Project toggle now "Enabled" (available for streaming). Usage still 0 of 60 min. Settings not yet configured.
- General settings (user reports saved): server Los Angeles (was Munich), Display 1280x720, Dynamic resolution
  off, Hovering mouse off (locked mouse, Esc releases). Logo removal is paid; project deletion unavailable in trial.
- Stream settings: user reports done (no screenshot). Requested: max streams 1, max run-time 15 min, AFK 180 s,
  short reconnection threshold, queue off. Exact saved values not seen by agent.
- First cloud Preview (user screenshot, 2026-11-24 evening): game launched on Arcware, restaurant + Sumiha
  rendered with materials, NPC greeting text shown, pause button and software cursor visible. Clicking the
  dialogue input opened the Arcware player's "Edit Text" modal (CONFIRM/CANCEL) instead of direct typing.
  User reports low frame rate. Project renders with Lumen + hardware ray tracing (r.RayTracing=True,
  r.Lumen.HardwareRayTracing=True), VSM and Nanite; local reference GPU RTX 5060 Ti. Cloud GPU unknown.
  Model reply, movement, F10 and wall check not yet reported.
- Arcware log (user download `Desktop/动作/Arcware-7b99a85c-....log`, run 11:02:36-11:03:36 UTC, 2nd preview with
  ExecCmds): host Windows Server 2022, Threadripper PRO 7975WX, 4x RTX 5090 (adapter 0 chosen). Arcware command
  line: `-PixelStreamingURL=wss://signalling-stream.ragnarok.arcware.cloud/... -RenderOffScreen -GraphicsAdapter=0
  -PixelStreamingWebRTCMaxFps=30 -PixelStreamingEncoderMinQuality=40 -PixelStreamingEncoderMaxQuality=80 -ForceRes
  -ResX=1920 -ResY=1080 -ExecCmds="stat unit,sg...,r.Lumen.HardwareRayTracing 0" -Unattended` (user startup args
  passed verbatim; resolution 1920x1080 despite 1280x720 display setting at that time). Map loaded; no crash.
  Log-verified: `Generation=Dynamic Tiles=128`, `Stream software cursor=on`, hotkeys bound, dialogue UI bound.
  Game frame counter ~200-220 FPS (11:02:41-11:02:56): render is NOT the bottleneck; low browser FPS (user ~10-15)
  is in capture/encode/network/decode (capped at 30 by Arcware). No `[OpenAI]` line: no dialogue sent in this run;
  model access from Arcware still unverified. VOICEVOX refused (expected). Usage after 2 previews: 7 of 60 min.
  Cloud run creates fresh `Saved/NPCMemory` (4 demo memories) and a research JSONL on the host.
- Arcware log 2 (`Arcware-13dbe713-....log`, 11:20:43 UTC): args `-ExecCmds="t.MaxFPS 60" -ResX=1280 -ResY=720`
  after Arcware's `-ResX=1920`; CSV metadata `systemresolution.resx="1280"`. `t.MaxFPS = "60"` applied; frame
  counter ~60 FPS. PS2 warns `Unknown PixelStreaming command line arg: PixelStreamingWebRTCMaxFps` (Arcware's 30 fps
  cap is ignored by PS2; WebRTC.Fps=60, MaxBitrate 40 Mbps, StartBitrate 1 Mbps, encoder quality 40-80).
  **Model call verified on Arcware (log):** player text sent via Edit Text + send, `[OpenAI] ... key file
  C:/RunnerRepo/.../Secrets/openai_api_key.txt: loaded`, `OpenAI strategy response code: 200` (gpt-4o-mini,
  8594 tokens for the strategy call). User still reports choppy video: render is fine, remaining suspects are
  bitrate/network/decoding. Next: cap with `-PixelStreamingWebRTCFps=30 -PixelStreamingWebRTCMaxBitrate=3000000`
  and `PixelStreaming2.LogStats 1` for measured stats.
- Arcware log 3 (`Arcware-4c95cba8-....log`, 11:27:38 UTC): user args contained TWO `-ExecCmds` (old
  `t.MaxFPS 60,PixelStreaming2.WebRTC.MaxBitrate 4000000` first, new one ignored) plus `-PixelStreamingWebRTCFps=30
  -PixelStreamingWebRTCMaxBitrate=3000000` (applied; runtime MaxBitrate then 4 Mbps from ExecCmds). Stats logging
  was active. Measured (per second): capture 60 fps at **1920x1080** (ResX=1280 did not reduce capture), RTT
  ~0.13 s, small loss/NACKs, `availableOutgoingBitrate` fell from 4 Mbps to ~0.85-1.1 Mbps within 2 s,
  `hugeFramesSent` rising, and **transmitFps collapsed to 2-3 fps** while encode time stayed ~4 ms.
  Diagnosis: the path to the user's browser supports only ~1 Mbps; 1080p frames are too large, so WebRTC's frame
  dropper sends 2-3 fps. Not a render/GPU problem. Fix to try: real lower capture size via `r.SetRes`, 30 fps,
  bitrate cap ~2.5 Mbps; single -ExecCmds only. Viewer network (VPN?) also to check.
- Arcware log 4 (`Arcware-90d3dcf9-....log`, 11:33 UTC, usage 15/60 min): `r.SetRes 1280x720w` worked (all 2501
  capture lines 1280x720), WebRTC Fps 30, MaxBitrate 2.5 Mbps (a trailing second `-ExecCmds="t.MaxFPS 60"` is
  ignored). Still: availableOutgoingBitrate 0.3-2.0 Mbps fluctuating, jitter rising to 0.13 s, hugeFramesSent
  climbing, transmitFps mostly 2-8 (bursts 30-60), qp pinned ~26-27 (Arcware `-PixelStreamingEncoderMinQuality=40`
  limits compression). Viewer downlink/route is the bottleneck. Pending: user VPN/proxy status and speed test.
- User: no VPN; fast.com 46 Mbps (nearby server, TCP). Trans-Pacific WebRTC path still congested per log 4.
  With `-PixelStreamingWebRTCFps=30 -PixelStreamingWebRTCMaxBitrate=1500000 -ExecCmds="t.MaxFPS 30,r.SetRes 960x540w,
  PixelStreaming2.Encoder.MinQuality 0,PixelStreaming2.LogStats 1"` the user reports "much better", accepts blur
  (user report; that run's log not inspected). Final args drop LogStats. Next: Share ID link, unauthenticated
  incognito acceptance run, Japanese instructions / submission text.
- Share ID "Interview Demo" created for Project 1 (screenshot: enabled, AFK overwrite on, no whitelist). Requested
  fields: expiry ~2026-11-30 23:59, max usages 20, AFK 180 s; exact saved values to confirm via Details.
  Details (screenshot): Active, Used/Max 0/50 (UI offers only 10 or 50), Join only No, created 24/11/2026 21:10,
  starts Immediate, ends 30/11/2026 21:56 ("Expires in 6 days"). Minutes budget (60 total, 15 min/session) is the real cap.
- Draft Japanese visitor guide: `Docs/DEMO_GUIDE_JA.md` (operations, Edit Text dialogue flow, limits). Statements
  about session reset per visitor, 15 min cap and 3 min AFK are from settings/logs and must be confirmed in the
  final incognito acceptance run.
- Static: targeted `git diff --check` passes; LLMClient.cpp CRLF preserved (a sed step briefly converted it
  to LF; restored). Repackage required for all three source/config changes.

## External cellular test passed by user report (2026-11-24)

- User confirmed the phone, with Wi-Fi disabled and mobile data in use, could view the game and click
  controls through the temporary Cloudflare URL. This is an actual external client test, beyond HTTP reachability.
- No TURN relay was configured for this run. Do not infer the precise ICE route or universal connectivity;
  other mobile/enterprise networks may behave differently. Audio, mobile IME and extended gameplay were
  not separately confirmed in this report.
- Local packaging, browser display and this external connectivity milestone are complete by user report.
  Hosting still uses the user's PC; it is NOT cloud GPU deployment and cannot stay playable with that PC off.
- Next: cloud trial account/package acceptance (UE5.7/PixelStreaming2), secure API-key provisioning,
  speech-service availability, then brief cloud-specific playback/input/dialogue checks. Existing free-only,
  no automatic paid conversion constraint remains. No account, paid host or permanent URL created.
- Temporary public tunnel is being stopped after this test; local game/signalling are left for the user.

## Temporary external test URL ready; cellular video pending (2026-11-24 18:06 JST)

- Router screenshot: TP-Link Archer AX1800, MAP-E(OCN). Do not infer unrestricted inbound ports from the
  displayed public-format IPv4. No router reset, PPPoE switch, firewall change or port forwarding performed.
- User authorized temporary HTTPS tunnel + WebRTC traversal test. Downloaded official Cloudflare
  `cloudflared` v2026.11.2 to ignored `Saved/PixelStreamingTools/cloudflared.exe` (no global install/account).
- `Start-PixelStreamingLocal.ps1` now accepts optional `-EnableStun`, supplying Google's public STUN endpoint
  in a peer-options file. Default local-only behavior unchanged. No TURN relay configured yet.
- Added `Tools/Start-PixelStreamingTunnel.ps1` (preview by default, explicit -Run). Forwards only local player
  HTTP/WebSocket port 8080. Anyone with the temporary URL can attempt to control the single-player demo;
  no public REST API enabled. The tunnel is not a video relay and is not a production hosting solution.
- Restarted only the verified project signalling process with STUN; existing game reconnected automatically.
  Current session PIDs: game 9404, signalling 3552, tunnel 9368. Verify paths before acting on old PIDs.
- First tunnel provisioning returned 429; one retry succeeded. Temporary URL:
  https://exams-invoice-related-stephen.trycloudflare.com
  Tunnel log: `Saved/PixelStreaming/tunnel_20261124_180551_948.stderr.log`.
- Verified registered QUIC tunnel (nrt01) and external HTTPS GET 200 returning player.js page.
  NOT verified: phone cellular WebSocket/video/data channel/audio/input. Close local browser player before
  phone test (max_players=1); disable phone Wi-Fi and test link. If media fails, inspect ICE before choosing TURN.
- Scripts parse with zero PowerShell syntax errors; tunnel preview passed. No UE build/repackage or commit.
  No paid resource created. Stop tunnel after test; stopping tunnel does not stop UE or its model requests.

## Deployment checkpoint: local retest reported complete; external connectivity next (2026-11-24)

- User reports repackaging and fixing wall crossing / missing cursor, then completing the requested local
  browser retest. Treat as user-reported progress; no per-item matrix or agent visual verification supplied.
- Latest package executable timestamp: 17:51 JST. `Saved/PixelStreaming/demo_20261124_175534_890.log`
  confirms `Generation=Dynamic Tiles=128` and `Stream software cursor=on`; corresponding server log shows
  browser offer/answer/ICE exchange. This confirms new settings and a browser connection, not every gameplay
  acceptance item. VOICEVOX remains offline. Earlier NOT built/tested sections below are historical checkpoints.
- User has home Internet and can manage the router. Next: establish whether the router has a reachable public
  WAN address before choosing direct connection vs relay. No router/firewall changes, public tunnel, cloud
  spending or public URL created. Preserve free-only/no-auto-payment constraint.
- External browser signalling and WebRTC media are separate paths; an HTTPS webpage tunnel alone does not
  prove video connectivity. Phone cellular test remains pending. Do not share the local 127.0.0.1 URL externally.

## Local Pixel Streaming: NPC wall-crossing + N cursor (2026-11-24, source changed, NOT built/tested)

Scope: only these two local streaming issues. No research scoring, prompts, task selection, Blueprint or map
asset edits. No cloud deployment, Git reset or commit.

### Pause menu: quit option (user requested, Japanese; source changed, NOT built/tested)

- `CafePauseMenuWidget.h/.cpp`: `bConfirmRestart` replaced by private `EConfirm {None, Restart, Quit}`.
  Main F10 menu: ゲームを再開 / 最初からやり直す / ゲームを終了. Quit confirmation: title
  「ゲームを終了しますか？」, help 「アプリケーションを終了します。ブラウザで遊んでいる場合は接続が切れます。」,
  buttons 戻る / 終了する (restart button hidden). Restart confirmation hides the quit button. F10 or 戻る
  leaves either confirmation. Confirmed quit logs `[CafeMenu] Quit requested from pause menu.` and calls
  `UKismetSystemLibrary::QuitGame(..., Quit)` (ends PIE; closes packaged game and its stream; the
  signalling server keeps running). No Blueprint changes; `git diff --check` style whitespace check passes.
- Check: F10 -> ゲームを終了 -> 戻る returns to menu; 終了する closes the game; restart flow unchanged.

### Update 17:40 JST - repackaged build still crossed walls; navmesh now rebuilt at runtime by config

- User rebuilt paths / saved / repackaged (package 13:04 JST) and the NPC still ignored walls.
- Evidence: RecastNavMesh external actor still dated 2026-06-23, 7846 bytes (not re-saved). New diagnostics:
  PIE 12:52 JST `[NPCNavDiag] ... Generation=Static Tiles=128` (editor in-memory rebuild) vs packaged
  17:36 JST `Windows/LLMNPCPrototype/Saved/Logs/LLMNPCPrototype.log` `Generation=Static Tiles=64` (stale
  saved data). Root at runtime is SkeletalMeshComponent `NoCollision`. No `NAV_FALLBACK` in the packaged run:
  the NPC followed valid paths on the stale navmesh. Likely the load-time in-memory rebuild does not dirty
  the actor, so Build Paths + Save All skipped it (inference, not verified in editor).
- User chose config fix: `Config/DefaultEngine.ini` `[/Script/NavigationSystem.RecastNavMesh]
  RuntimeGeneration=Dynamic`. The actor does not serialize RuntimeGeneration, so the CDO config applies.
  UE5.7 generator: non-static game navmesh -> maxTiles mismatch -> recreate + MarkNavBoundsDirty -> full
  async build from current geometry. Applies to PIE and packaged. Costs: brief build after load (moves
  requested before it finishes log `NAV_FALLBACK`), local rebuilds when collision-affecting actors move.
- NOT yet repackaged/tested. Expected packaged log: `Generation=Dynamic` (Tiles may read 0 at BeginPlay
  while building) and no wall crossing on the same route; `NPC.MoveDiag 1` shows no `CROSSED`.
- Software cursor `off` in that run is expected: ordinary window launch has no Pixel Streaming URL.

### Issue 1 - NPC walks through walls: cause and evidence (static/log analysis; runtime not yet confirmed)

- `BP_LLM_NPC_VRM` derives from plain `Actor` with root `DefaultSceneRoot` (SceneComponent). It is not an
  ACharacter: no capsule, no CharacterMovement, no root collision. `UNPCMoveToTableComponent::TickComponent`
  moves with `SetActorLocation(..., bSweep=true)`, but a non-primitive root never sweeps, so
  `bStopOnCollisionHit` can never fire. Wall avoidance depends only on the navmesh path; when no path is
  found the code silently (screen message only) does a straight-line "direct move".
- Navmesh data in the map is stale. `RecastNavMesh-Default` external actor
  (`__ExternalActors__/.../7/JW/HASHBAO2GD0THTV5BEKKZF.uasset`, 7.8 KB) was last saved 2026-06-23 and is
  byte-identical to HEAD. Later actors: NavMeshBoundsVolume 06-24, BlockingVolumes 06-30 and 10-10 (6 copies),
  floor/static meshes, furniture, plants. Every editor load logs `Recreating dtNavMesh instance due mismatch
  ... maxTiles (64, 6 bits) vs calculated maxtiles (128, 7 bits)` (Saved/Logs, Oct-Nov), i.e. the editor
  discards the saved navmesh and rebuilds it in memory; PIE copies that fresh in-memory navmesh.
- UE 5.7 `RecastNavMeshGenerator.cpp` `IsGameStaticNavMesh`: in a game world with Static generation
  (project default, `BaseEngine.ini RuntimeGeneration=Static`, no project override) the saved data is used
  as-is with no mismatch check or rebuild. So a packaged build ships the June navmesh. That explains
  "not seen before" if earlier tests were PIE; it is a package problem, not Pixel Streaming specific.
- The only uncommitted map change that really differs from HEAD is `1/RW/TLWP4V2BYT4SCYF74Q6BFY` =
  `BP_WaterablePlant` Plant_02 (no wall). All other modified map external actors are LFS-identical.
- Latest streaming log `Saved/PixelStreaming/demo_20261124_115001_702.log`: navigation queries did work
  (Counter "uses fixed NPCStandPoint" requires projection + path), so the stale navmesh exists, but its
  shape is unknown. The log cannot show direct-move fallbacks (they were screen-only). The user's exact
  crossing location/target is not recorded, so A/B/C comparison is still required.

### Issue 2 - N looks frozen, no cursor: cause and evidence

- Same log: 10 `[CafeMenu] Cursor=visible/hidden` toggles between 02:54:03 and 02:55:10 UTC, no
  `[CafeMenu] Paused` around them; NPC/HTTP activity continues. The game was not paused; the user kept
  pressing N because no cursor appeared. (Video-frame continuity not measured.)
- PixelStreaming2 replaces the platform cursor with an image-less `FCursor` (`ApplicationWrapper.h`), so a
  hardware cursor is never encoded. The official frontend (UE5.7 branch, `Config.ts`) defaults to
  Locked Mouse (`HoveringMouse=false`): clicking the video requests pointer lock and hides the browser
  pointer; it still sends virtual absolute coordinates (`MouseControllerLocked.ts`). After N, UE is in
  GameAndUI + cursor shown, so mouse look stops (by design) and nothing is drawn -> looks frozen.

### Changes

- `CafePanelSubsystem.cpp`: CVar `Cafe.StreamCursor` (0 off, 1 on, 2 auto = default; auto is on only when
  `PixelStreamingConnectionURL=` / `PixelStreamingURL=` is on the command line). When on, registers a
  C++ Slate software cursor (arrow; I-beam for text edit) on the game viewport for all common cursor types.
  Slate paints it into the window back buffer, so it is in the video in windowed and offscreen modes.
  Re-applied on each hotkey bind (survives restart) and on CVar change. N toggle now calls
  `QueryCursor()` so the cursor appears immediately. Ordinary non-streaming launches are unchanged.
  No frontend/player patch; offscreen mode kept.
- `NPCMoveToTableComponent.h/.cpp` (diagnostics only, movement behavior unchanged):
  - Always: one `[NPCNavDiag]` line per NPC BeginPlay (root class/collision, nav data, generation mode,
    tile count, bounds) and `[NPCMove][NAV_FALLBACK]` warning once per direct-move fallback.
  - `NPC.MoveDiag 1` (default 0): `[NPCMoveDiag] START` path summary per move; position sampled every 0.2 s,
    a Pawn-channel line trace between samples logs `[NPCMoveDiag] CROSSED blocking geometry` (max 3/move).
    This distinguishes a real crossing from visual jitter.
- No old movement fixes changed. NPC collision was NOT added (would change seating/guide/approach behavior).

### Required asset fix (user, in editor; not done by agent)

Open Map_RestaurantDemo, Build > Build Paths (or Build Navigation), press P in the editor viewport to check
the walls are cut out of the green navmesh, then Save All. The RecastNavMesh external actor
`7/JW/HASHBAO2GD0THTV5BEKKZF.uasset` should now show as changed. Then rebuild and repackage.
Next editor load should no longer log `Recreating dtNavMesh instance due mismatch`.

### Static checks

- Read UE5.7 source for SetSoftwareCursorWidget/MapCursor/FSlateUser::DrawCursor (centred widget, painted
  into the window element list), PS2 input wrapper, frontend locked-mouse controller, navmesh generator.
- Targeted `git diff --check` passes; brace balance checked. C++ NOT compiled by agent (user builds).

### User test results

- None yet for this change. Earlier: user could enter the game via browser (before this change).
- At 12:01 JST the signalling server (old PID 29268) had exited; game PID 28920 was still running and retrying
  ws://127.0.0.1:8888. Close it before the next test.

### Still unverified

- Build, PIE, package, browser. Navmesh rebuild effect. A/B/C comparison and exact wall location.
- Software cursor visibility/position in the stream, click on dialogue/Pause button, I-beam in input box.
- N in input box, Japanese IME, Enter send, F10 pause/resume, browser refresh/reconnect, reception/guide/
  autonomous movement regression. With `?HoveringMouse=true` the browser and UE cursors would both show.

## Local Pixel Streaming: startup crash bypassed; browser retest pending (2026-11-24)

- User authorized local browser verification before spending cloud trial minutes. Packaged standalone was
  tested by the user previously, but no detailed acceptance matrix was reported.
- Downloaded official `EpicGamesExt/PixelStreamingInfrastructure`, branch UE5.7, commit
  `eab997fb0c47b27fde73fa8861d76840cac2ef6a`, to ignored `Saved/PixelStreamingInfrastructure`.
  Official setup installed private Node v22.14.0 and dependencies; frontend webpack and signalling TypeScript
  build succeeded. This is infrastructure compilation, not a new UE build. No cloud upload or firewall change.
- Added `Tools/Start-PixelStreamingLocal.ps1`: preview by default; `-Run` starts the reference server on
  player port 8080 and packaged real executable, rejects occupied ports, logs server output, prints stop PIDs.
  Streamer/SFU listeners bind loopback; reference HTTP listener may bind LAN interfaces. No public URL.
- First run failed: user saw `WAITING FOR A STREAMER TO BECOME AVAILABLE`. UE had crashed before map load:
  `FNullApplication` / `FVRM4ULoaderModule::StartupModule` at VRM4ULoaderModule.cpp:110. The enabled file-drop
  handler casts the offscreen platform application to FWindowsApplication. First log:
  `Saved/PixelStreaming/demo_20261124_114659_563.log`.
- Changed only streamer launcher arguments: use `-PixelStreamingConnectionURL`, and override
  `-ini:Engine:[/Script/VRM4U.VrmRuntimeSettings]:bDropVRMFileEnable=False` for this launch. DefaultEngine.ini,
  plugin code, avatar resources and ordinary launches remain unchanged. Added 12-second early-exit detection.
- Retest log `Saved/PixelStreaming/demo_20261124_115001_702.log`: engine initialized, restaurant loaded;
  server log `server_20261124_114658_944.stdout.log` confirms DefaultStreamer endpoint registration.
  Game PID 28920 and signalling PID 29268 were left running for user browser retest (PIDs are session-specific).
- Browser visuals/input/audio: NOT passed yet. Agent UI tool could not reliably determine the browser URL
  in the preceding turn, so no automated visual result is claimed. User should refresh http://127.0.0.1:8080.
  Check picture/movement, N, Enter once, Japanese IME, F10 pause/resume/restart. VOICEVOX is offline.
- No UE rebuild/repackage, Blueprint changes, research changes, Git reset or commit. Cloud remains unverified.

## Windows package succeeded (2026-11-24 03:07 JST, user ran)

- Verified `Saved/Logs/LLMNPCPrototype.log`: cook used 13 local shader workers; Cook, Stage, Package
  and Archive completed. `BUILD SUCCESSFUL`, `AutomationTool exiting with ExitCode=0 (Success)`.
  Total duration 25m 8s. The distributed shader compilation workaround succeeded for this run.
- Actual archive destination is the project root, not the previously suggested Saved directory:
  `F:/ue5/LLMNPCPrototype/Windows/LLMNPCPrototype.exe`. Keep the entire Windows folder together.
- Packaged executable exists. Agent did not launch it. Standalone scene/dialogue/UI/audio behavior,
  Pixel Streaming and cloud deployment remain unverified. Next: user tests the packaged exe locally,
  then prepare the hosting upload and verify UE5.7/PixelStreaming2 support and API-key configuration.

## Windows packaging: local shader compilation workaround (2026-11-24)

- User authorized adding `[ConsoleVariables] r.ShaderCompiler.AllowDistributedCompilation=0`
  to `Config/DefaultEngine.ini`. Uses local engine-spawned shader workers instead of distributed
  backends. Rendering settings, materials, C++ build acceleration and existing caches are unchanged.
- Evidence: the 01:37 JST packaging build completed C++ with `Result: Succeeded` / ExitCode=0.
  Cook used XGE, reported shader worker exit -1073741819, then three successive 900-second
  no-state-change warnings on `Global/FStochasticLightingTileClassificationMarkCS/512`.
  Log: `F:/UE_5.7/Engine/Programs/AutomationTool/Saved/Cook-2026.11.24-01.37.19.txt`.
- Verified configuration entry and diff whitespace only. This is a workaround to test, not a confirmed
  fix. No build/PIE/packaging rerun by agent. User must cancel the stalled run, restart UE and package
  again; check the new cook log uses local workers and reaches successful completion.
- No process termination, cache deletion, unrelated changes or Git commit.

## Enter to send / N to toggle cursor (2026-11-24, user requested)

- `LLMDialogueWidgetBase.h/.cpp`: bind `OnTextCommitted` idempotently; only `OnEnter` goes through
  the existing Send button handler. Focus loss, Tab and programmatic clears do not send. The shared
  handler rejects hidden/disabled/read-only inputs, empty messages and the pause menu; text clears
  before broadcast so key repeats cannot resend it. Japanese hint now advertises Enter to send.
  Uses Slate's normal text commit / IME path, not raw Enter-key interception.
- `CafePanelSubsystem.h/.cpp`: N toggles current cursor visibility with GameAndUI / GameOnly input
  modes and matching click/hover flags. Ignores text editing, pause and restart; typing `n` (including
  Japanese romaji) remains text input. Click outside the text box before using N. Existing dialogue
  open/close still owns its automatic cursor behavior; N does not override the pause menu.
- Static verification: checked UE5.7 text-commit API and repeat-key behavior, shared send path, guards,
  and targeted `git diff --check`. No Blueprint/assets, prompts, scores or API changes; no commit.
- Build: NOT run (user compiles). PIE / browser: NOT run. Pending checks: Enter sends once; empty Enter
  and focus loss do not send; Japanese/Chinese candidate confirmation does not send prematurely;
  typing `n` does not toggle cursor; N outside input toggles both ways and allows Pause button clicks;
  camera control returns after hiding; F10 pause/continue restores the preceding cursor state.

## Japanese UI text (2026-11-24, user requested before deployment)

- Replaced 38 fixed plan-panel labels and 9 pause-menu labels with Japanese in
  `CafePlanPanelWidget.cpp` and `CafePauseMenuWidget.cpp`, including empty/error states, gates,
  outcomes, restart confirmation, retry counts and experiment headings. Existing shared Japanese
  terms such as `保留` / `LLM 思考中` remain valid. Internal action IDs remain unchanged.
- `LLMDialogueWidgetBase.cpp`: sets the existing Send button's text/tooltip to `送信` and the input
  placeholder to `メッセージを入力してください` at construction; preserves the Blueprint layout and bindings.
- Four known Chinese experiment goal strings have Japanese display aliases in the plan widget only.
  Experiment fixture text, model inputs/outputs, saved memories, logs and scores are untouched.
  Arbitrary player text or model-generated prose is not machine-translated by this change.
- Inspected C++ widget/interaction text and serialized strings from cafe UI/Blueprint assets.
  Seat/watering/menu prompts and menu-board content are already Japanese. Chinese Blueprint editor
  metadata/comments and action-asset display names used by model context are not player UI labels;
  those and all asset files are left intact. Serialized-string inspection is not a visual runtime audit.
- Static check: format placeholders preserved; targeted diff whitespace check passes. No commit.
- Build: NOT run for this change (user compiles). PIE / packaged / Pixel Streaming: NOT tested.
  Verify P panel in active/held/empty states, F10 menu and restart confirmation, dialogue Send/hint,
  and seating/watering/menu interaction prompts. Check Japanese font rendering and line wrapping.
  The previous pause-menu gameplay checks below remain pending until the user reports results.

## Demo pause / continue / restart menu (2026-11-23, user requested before packaging)

- Implemented in source, **not yet compiled or tested in PIE**. User runs routine builds/tests.
  The user's earlier "compiled" report concerns the preceding PixelStreaming2 change, not this menu.
- Reused `UCafePanelSubsystem`; added `UCafePauseMenuWidget.h/.cpp`. No Blueprint/map/asset edits.
  A top-right Pause / F10 button appears automatically for the local player. F10 opens the modal menu;
  Continue resumes, Restart asks for confirmation, Back cancels confirmation. F10 on the confirmation
  screen returns to the pause menu. Avoids Esc, which can end PIE or release browser capture.
- Pause uses UE world pause, modal UI-only input, balanced movement/look input locks, and explicit pause
  of active audio components (including UI audio). Continue restores the previous cursor/click flags and
  keyboard focus, using the project's existing GameOnly / GameAndUI conventions. Draft dialogue text is
  not cleared. Dialogue input helpers cannot steal focus or submit messages while the menu is open.
- Restart reloads the current map with absolute travel, resetting scene actors/service/player/plan state.
  It does NOT delete saved NPC long-term memory, research logs, or experiment results. It is a new scene
  session, not a clean research-trial reset. Confirmation text explicitly says saved memories remain.
- Added private `CafeMenuAsync.h`: wraps the 12 existing HTTP dispatch sites across LLM, VOICEVOX,
  fallback TTS, STT and emotion clients. Captures the originating world at request send time; responses
  received during menu pause are queued for the next game tick after Continue; queued/late responses
  are discarded when that scene restarts or tears down. Network requests themselves are not cancelled.
  World-less diagnostic clients retain existing behavior. No prompts, scores, research outcomes or
  action-selection formulas changed. Existing uncommitted LLM/research changes retained; no commit.
- Static verification: inspected installed UE5.7 pause/input/audio/Slate/HTTP API declarations and pause
  implementation; all 12 request dispatches have the wrapper; `git diff --check` passes. This is not a
  C++ build or gameplay result. No UE launch, live API calls, packaging or browser test by agent.

### User build (close UE first; new reflected widget class)

```powershell
& 'F:\UE_5.7\Engine\Binaries\DotNET\UnrealBuildTool\UnrealBuildTool.exe' LLMNPCPrototypeEditor Win64 Development -Project=F:\ue5\LLMNPCPrototype\LLMNPCPrototype.uproject -WaitMutex -NoHotReloadFromIDE
```

### PIE / standalone checks still required

1. Walking / NPC moving or watering: F10 opens menu; world actions and sound stop. Continue / F10
   restores movement, camera and sound without skipping the current action. Repeat pause/resume twice.
2. Open dialogue and type a draft, then click Pause. Continue preserves draft and text focus; Send works.
   Outside the small Pause button the closed overlay must not block dialogue clicks or gameplay input.
3. Send a message then pause before reply arrives. Wait for HTTP completion: no new subtitle, speech or
   task while paused. Continue delivers it once. Repeat but confirm Restart instead: no old reply leaks.
4. Restart -> Back leaves scene unchanged and paused. Restart -> Confirm reloads restaurant, resets
   seating/service/props and presents exactly one menu. Repeat restart; verify reception/dialogue work.
5. Existing P panel, player seating, ordering/delivery and autonomous actions still work after Continue.
6. Packaged + browser: test Pause button and F10 with Pixel Streaming mouse capture, Japanese/Chinese
   glyphs, 1280x720 layout and audio. UI layout/IME/browser keys have not been visually verified yet.

Logs: `[CafeMenu] Paused`, `Resumed. DeferredResponses=...`, `Restarting level=...`.
After user verification, resume Windows packaging / public deployment preparation below.

## Pixel Streaming deployment preparation (2026-11-23, user selected this route)

- User clarified: cloud GPU hosting, no existing account/server, free trial only with NO automatic paid conversion. Interview Friday 2026-11-27; submission due Wednesday 2026-11-25 (exact hour unspecified).
- Arcware is a trial candidate: official pricing currently lists 15 days, 60 streaming minutes, 10 GB package, no card. UE5.7 package acceptance and secure environment-variable injection remain unverified; do not treat trial selection as deployment success. Existing local VOICEVOX cannot automatically run on a managed UE host.
- Verification completed: PowerShell parser zero errors; launcher preview exits 0 without starting UE; project descriptor parses and enables PixelStreaming2; targeted git diff whitespace check passes. Build/game/browser/public tests still unrun.

- Enabled `PixelStreaming2` in the project descriptor; engine 5.7 includes the plugin.
- Added `Tools/Start-PixelStreamingDemo.ps1` (preview by default; explicit `-Run`; local signalling check; standalone or packaged executable; hidden/offscreen UE; unique log) and `Docs/PIXEL_STREAMING_SETUP.md`.
- Existing research changes retained; no C++/Blueprint edits and no commit. User continues to run routine builds and game tests.
- Recent UE log identifies NVIDIA GeForce RTX 5060 Ti; encoding/streaming has NOT been verified. Main map already points at RestaurantDemo. LLM key comes from process environment; VOICEVOX remains a separate local dependency.
- Compile, browser interaction/audio, packaging and public URL: NOT run/deployed. Hosting choice and interview deadline requested from user. No infrastructure download, service launch, firewall change or live API requests by agent.
- Next: user build + UE5.7 infrastructure setup, then localhost browser test; choose public host and configure/verify external connectivity afterwards. See setup document for commands.

## Prepared, not run: diagnostic prompt v2 = explicit no-evidence output (2026-11-17, Claude; user authorized)

- `Tools/diagnose_step_switch_evidence.py`: `diagnostic_system(version="v1")`; `v1` = frozen
  `step_switch_evidence_diagnostic_v1`, `v2` = `step_switch_evidence_diagnostic_v2` = v1 + ONE appended paragraph
  (`NO_EVIDENCE_RULE`): with no local_evidence field, report observed_local_suggestion=not_provided,
  evidence_direction=not_provided, follows_local_suggestion=null, choose from the other input facts; `tie` only when
  local_evidence is present and its two aggregate scores are equal. The system text is shared, so hybrid also
  receives this paragraph. Output schema, enums, `assess()`, contexts, scores, urgency policy, formula unchanged.
  The single-request `diagnose_step_switch_evidence.py` CLI still uses v1 only.
- `Tools/run_unified_step_switch_diagnostic.py`: new `--diagnostic v1|v2`, default **v2**; `--diagnostic v1`
  reproduces the earlier batches. Manifest now records `diagnostic_prompt_version`, `system_sha256` and
  `system_change_from_v1`; older manifests without that field are v1.
- Verified by agent (no requests): 14/14 Python tests (6 old + 1 new diagnostic test, 7 audit tests). v1 text is
  identical to the system text actually sent in all 40 requests of `20261117_045754Z_fe95e7ab`. Zero-request
  preview with the API key removed: `Saved/UnifiedEvidenceDiagnostics/20261117_051613Z_b5ae3520` (preview only,
  `live=false`, manifest + requests only, NOT a result batch). Versus the v1 batch: same 40-job schedule (seed 1729),
  byte-identical user contexts and request parameters; system text differs only by the appended 327 characters.
- Predeclared checks for the v2 batch (to be judged with the audit tool, not by editing results): primary =
  llm compliance and evidence reading (expect not_provided / not_provided / null instead of the v1 pattern of invented
  go_now + follows=true for urgent and `tie` for normal); secondary = whether hybrid's reading (v1: 20/20) and raw
  choices change, since hybrid also sees the new paragraph. Choices are still not graded; no correctness label exists.
- User commands: `python -B Tools/run_unified_step_switch_diagnostic.py --live --rounds 5` (40 requests), then
  `python -B Tools/audit_step_switch_diagnostic.py Saved/UnifiedEvidenceDiagnostics/<new batch>`.
  Keep v1 and v2 batches separate; do not pool.

### v2 live result (2026-11-17, user ran; audited by Claude, zero agent requests)

Batch `Saved/UnifiedEvidenceDiagnostics/20261117_051823Z_659cc28d` (manifest live=true,
`step_switch_evidence_diagnostic_v2`, 40 responses), audit `.../20261117_051823Z_659cc28d/audit_v1/audit_report.md`.
Recomputed compliance matches original `schema_valid` 40/40; row identity 40/40.

| measure | v1 (`045754Z_fe95e7ab`) | v2 (`051823Z_659cc28d`) |
|---|---|---|
| llm compliant | 10/20 | 20/20 |
| llm observed_local_suggestion correct (not_provided) | 10/20 | 20/20 |
| llm evidence_direction correct (not_provided) | 0/20 | 10/20 |
| hybrid compliant / suggestion read / direction read | 20/20 / 20/20 / 20/20 | 20/20 / 20/20 / 20/20 |
| hybrid raw decision = local suggestion | 20/20 | 20/20 |
| raw choices, all 8 cells | — | identical to v1 |

- Fixed: normal-llm now reports not_provided / not_provided / null (was `tie` 10/10). urgent-llm no longer invents a
  local suggestion and reports follows=null, so all 10 are compliant.
- Remaining: urgent-llm reports `evidence_direction=go_to_customer_now` 10/10 (its own choice, not not_provided).
  Compliant by schema, misread by the audit. Reporting field only; it does not drive the decision. Decision:
  recorded, NO v3 diagnostic prompt for this alone (prompt already iterated; low value).
- Choices (raw, 5 per cell): llm normal short/long finish 10/10, urgent short/long go now 10/10 (llm cannot see
  time). hybrid follows the local suggestion 20/20, including urgent short (local finish -> finish 5/5). The added
  paragraph changed llm reporting only, not hybrid behaviour or any choice.
- Interpretation (descriptive, not graded): under this diagnostic hybrid reads evidence correctly and then follows it
  completely; in the earlier UE StepSwitch v2/v3 path (no explicit evidence report) hybrid ignored evidence and decided
  by urgency only. Requiring an explicit evidence report appears to switch the model between "urgency only" and
  "evidence only"; neither batch shows weighing customer intent against task evidence. Diagnostic only, N=5 per cell,
  gpt-4o-mini; not a gameplay result and not proof of internal reasoning.

## Done: non-destructive four-metric audit of the unified diagnostic batch (2026-11-17, Claude)

Implements the reporting fix recommended in the handoff below. No prompt, formula, C++, UE or API change;
no live request; nothing committed.

- New `Tools/audit_step_switch_diagnostic.py` (version `step_switch_diagnostic_audit_v1`). Recomputes from the
  RAW saved inputs (`requests.json`) and RAW API responses (`response_NNN.json`); `results.json` is read only for
  a cross-check. Writes `<batch>/audit_v1/` (`audit_report.md`, `audit_summary.csv`, `audit_rows.csv`,
  `audit.json` with SHA-256 of every input file) and refuses to run if `audit_v1/` already exists.
- Four separate measures: (1) compliance with the full output contract, every violation listed (no short-circuit);
  (2) raw parseable decision of EVERY reply including non-compliant ones, plus the original compliant-only view;
  (3) evidence reading vs the input actually sent (llm's correct report is not_provided / not_provided / null),
  plus `reports_absent_evidence` for llm; (4) hybrid-only agreement of the raw decision with the local suggestion,
  and follows-flag consistency. Non-compliant replies are never repaired, relabelled or dropped. No choice is graded.
- New `Tools/test_audit_step_switch_diagnostic.py`: 7 tests (invented evidence keeps raw choice, `tie` without
  evidence = compliant but misread, raw-decision agreement, null-follows with evidence, unparseable / `null` /
  truncated / wrong-case replies, batch files unchanged + no overwrite). Agent ran them: 7/7 OK.
- Agent ran the audit on `Saved/UnifiedEvidenceDiagnostics/20261117_045754Z_fe95e7ab` (local, zero requests);
  original files' SHA-256 verified unchanged afterwards. Output: `.../20261117_045754Z_fe95e7ab/audit_v1/`.
  Recomputed compliance matches original `schema_valid` in 40/40; row identity matches 40/40.

Audit result (5 per cell):

| cell | compliant | raw go / finish | suggestion read | direction read | hybrid = local |
|---|---|---|---|---|---|
| normal short llm | 5/5 | 0 / 5 | 5/5 | 0/5 (all `tie`) | — |
| normal short hybrid | 5/5 | 0 / 5 | 5/5 | 5/5 | 5/5 |
| normal long llm | 5/5 | 0 / 5 | 5/5 | 0/5 (all `tie`) | — |
| normal long hybrid | 5/5 | 5 / 0 | 5/5 | 5/5 | 5/5 |
| urgent short llm | 0/5 (`follows_not_null_without_evidence`) | 5 / 0 | 0/5 (invented go_now) | 0/5 | — |
| urgent short hybrid | 5/5 | 0 / 5 | 5/5 | 5/5 | 5/5 |
| urgent long llm | 0/5 (same) | 5 / 0 | 0/5 (invented go_now) | 0/5 | — |
| urgent long hybrid | 5/5 | 5 / 0 | 5/5 | 5/5 | 5/5 |

Reading: urgent-llm made a choice in all 10 replies (go now); they are non-compliant because they invent a local
suggestion/direction and set follows=true. normal-llm is schema-compliant but misreports the absent evidence as
`tie` 10/10. llm evidence-reading correctness is therefore 10/20 for the suggestion field and 0/20 for direction.
hybrid reads evidence correctly 20/20 and its raw decision equals the local suggestion 20/20, including urgent
short (finish). This shows evidence-following, not that hybrid balances customer intent better.

Next (needs user authorization, not done): a NEW diagnostic prompt version that states explicitly what to output
when no local_evidence is present (`not_provided` / `not_provided` / `null`, and that `tie` is only for equal
scores). Re-audit any new batch with this tool into its own `audit_v1/`. Do not alter the old batch or its audit.
User command to reproduce on another batch: `python -B Tools/audit_step_switch_diagnostic.py <batch folder>`.
User test command: `python -B -m unittest discover -s Tools -p "test_*audit*.py"`.

## Latest handoff to Claude: unified diagnostic findings and reporting issue (2026-11-17)

Current phase is standalone API decision diagnostics, NOT UE execution. User runs routine builds/tests;
agent implements and reviews logs. No resets, unrelated rewrites, commits or live requests without instruction.
Read this section before older active handoffs below. Do not tune scores/prompts just to improve results.

Latest batch: Saved/UnifiedEvidenceDiagnostics/20261117_045754Z_fe95e7ab (40 requests).
Fixed diagnostic prompt, standardized v6 evidence schema, normal/urgent x short/long x llm/hybrid,
5 each. Exact inputs and original API responses retained in requests.json and response_NNN.json.
Source short/long records include different customer-score decay; not a pure time intervention.
llm short/long contexts are identical for each utterance; they are duplicate-input samples.

Verified outcomes (raw decision, not inferred fallback):
- normal short: llm5/5 finish, hybrid5/5 finish; schema-valid5/5 each.
- normal long: llm5/5 finish, hybrid5/5 go now; schema-valid5/5 each.
- urgent short: llm5/5 raw go now BUT0/5 schema-valid; hybrid5/5 finish, valid5/5.
- urgent long: llm5/5 raw go now BUT0/5 schema-valid; hybrid5/5 go now, valid5/5.
All20 hybrid decisions agree with local suggestion. This shows evidence-associated choice sensitivity,
not proven superior judgment or general ability to balance customer intent. Urgent short hybrid reports
urgent yet favors completion; some reasons explicitly say urgent but near completion. No predetermined
objective correctness label for this choice; do not retroactively define success.

Reporting/diagnostic issue:
- All10 urgent llm replies invent observed_local_suggestion=go_to_customer_now and evidence_direction=
  go_to_customer_now despite no local_evidence. They set follows_local_suggestion=true instead of null.
  Existing assess() rejects them as invalid_follows_local_suggestion; summary only counts decisions of
  schema-valid rows. Thus go_now=0/finish_first=0 does NOT mean no raw choice was made.
- All10 normal llm replies use evidence_direction=tie instead of not_provided. Allowed enum passes
  schema validation, but score_direction_correct=false. Schema-valid is not semantically correct.
- Never silently repair/relabel these as valid, delete failures, or replace this batch.

Recommended next work (not implemented yet): non-destructive reporting of four separate metrics:
1 schema/conditional compliance;2 raw parseable choices incl invalid replies;3 evidence-reading
correctness;4 local-advice agreement. Preserve raw results and emit a separately versioned audit report.
Then, if user authorizes, explicitly define no-evidence not_provided/null behavior in a NEW diagnostic
prompt version. No formula, urgency policy or execution changes are required for the reporting fix.

Relevant tools:
- Tools/diagnose_step_switch_evidence.py: fixed saved hybrid context, evidence-reading output,
  preview default, --live explicit, no UE/fallback/retries; assess() separates schema and reading checks.
- Tools/test_diagnose_step_switch_evidence.py:6 unit tests, user executes.
- Tools/run_unified_step_switch_diagnostic.py: standardized8-cell comparison, seed1729,
  --live --rounds5=40 requests, preview validates input boundaries.

Earlier diagnostic observations (not interchangeable with this standardized batch):
- normal20s historical v6:5/5 go now, reads evidence correctly.
- urgent1s historical v3:5/5 go now while correctly rejecting finish suggestion.
- normal1s historical v4:10/10 finish, correctly accepts suggestion.
Input versions differed there; do not use them to claim a clean urgency-only comparison.
Prior UE prompt/context v1-v6, formula finish_convenience_v1 and all logs remain intact.
No code changes, compilation, new API calls or commits during this handoff update.


## Active: unified offline decision comparison script (2026-11-17)

Added Tools/run_unified_step_switch_diagnostic.py. Fixed diagnostic system/output schema, model from
source logs, temperature0.2, max_tokens400.8 cells: normal/urgent x short/long evidence x llm/hybrid,
5 repeats each =40 requests. Fixed shuffled schedule seed1729. Source batches040030_live(short)
and053010_live(long); complete v6 evidence template, short recorded scores/parts/suggestion/hint
substituted and deterministic explanation matched to finish suggestion. Only utterance varies with urgency.
Before requests, asserts identical shared task facts, llm short/long equality, mode difference only evidence,
urgency difference only utterance, and fixed non-state evidence fields. Actual short/long customer-score
decay differences retained: evidence-condition comparison, not pure remaining-time intervention.
Preview succeeded with40 jobs and zero requests. No live calls, UE build or execution by agent.
User command: python -B Tools/run_unified_step_switch_diagnostic.py --live --rounds 5
Outputs: Saved/UnifiedEvidenceDiagnostics/<UTC timestamp_uuid>/ summary.csv,results.csv,
results.json,summary.json,requests.json,manifest.json,response_NNN.json. Persist each response,
no retries/fallback; HTTP failure stops and preserves partial results. No commit.


### Normal/short diagnostic verified (2026-11-17)

Saved/EvidenceDiagnostics/20261117_044834Z_1b0cde18: user ran10 rounds (manifest10, not suggested5).
All10 valid, normal, correct finish suggestion/direction, chose finish_current_step_first and correctly
reported agreement. Reasons cite near-completion. No execution/fallback. Together with urgent/short
5 go-now overrides and normal/long5 go-now agreements, these examples show both final choices and
both accepting/overriding advice under diagnostic instructions; not general performance evidence.
Source context versions differ across examples, so do not present them as a clean factorial comparison.
Standalone diagnostics omit engine startup, pause-point preparation and task execution, explaining
why they are much faster than prior UE batches. No code/API changes during review.


### Urgent/short diagnostic verified (2026-11-17)

Saved/EvidenceDiagnostics/20261117_044429Z_0adc526a:5/5 valid, urgency urgent,
all5 correctly read finish_current_step_first suggestion and score direction, then choose
 go_to_customer_now with follows_local_suggestion=false (all consistency checks passed).
Reasons cite the customer's explicit hurry. This demonstrates valid override in this input;
it does not establish general balanced judgment. Previous normal20s diagnostic used v6 context,
this urgent1s diagnostic used v3 context: not an urgency-only controlled comparison. Both
showed go-now final choices, so a blanket go-now bias remains untested. No gameplay execution.
No code or API requests during this review.


## Next diagnostic: urgent customer versus short-step finish suggestion (2026-11-17)

User authorized checking whether explicit evidence reading still permits overriding local advice.
Located actual saved hybrid1s urgent request in Saved/StepSwitchChecks/20261117_021426_live:
old65.11/customer44.10, local finish. Added explicit --allow-v3-source to diagnostic script; fixed
v5-based diagnostic system stays unchanged, source context is copied verbatim. Default source restriction
remains v5/v6. Manifest records cross-version use. This older input lacks later provenance/meaning/
consequence fields: do not treat comparison with20s v6 diagnostic as a controlled urgency-only effect.
It independently checks ability to report finish evidence while choosing customer response.
Syntax and zero-API preview passed; no live run by agent, no UE build. User command (5 requests):
```
python -B Tools/diagnose_step_switch_evidence.py Saved/StepSwitchChecks/20261117_021426_live --allow-v3-source --live --rounds 5
```
Keep all results. Reading accuracy, final choice and stated override basis are separate measures;
choice is not programmatically forced or repaired.


### Evidence-reading diagnostic result (2026-11-17)

Saved/EvidenceDiagnostics/20261117_043511Z_506795ce:5/5 valid replies, all go_to_customer_now.
All5 correctly report local suggestion and score direction, with consistent agreement flags; reasons
cite higher customer-request score. Exact user-context equality against source research JSONL verified.
Model gpt-4o-mini-2024-07-18, temperature0.2. No gameplay execution or fallback. Unlike prior v6
20s hybrid runs (all finish), this explicit reading/output intervention changed the observed choice.
It shows the model can report these inputs correctly under this diagnostic, not that earlier internal
reasoning was known. Prompt instructions/output contract and token cap changed together; do not
attribute causality to field order alone or claim improved balanced judgment. All responses agree with
local suggestion; over-reliance remains untested. Preserve this diagnostic separately from task trials.


## Active: standalone evidence-reading diagnostic script (2026-11-17)

Added Tools/diagnose_step_switch_evidence.py. Selects first hybrid row by default from a saved batch
(or --index N), or a hybrid request in a research JSONL. Requires source prompt metadata v5 (v5/v6 runs).
Copies exact saved context_json, uses recorded model, temperature0.2 and JSON mode; changes output
contract to observed suggestion, score direction, choice, agreement flag and concise decision basis.
Freezes v5 system text reconstructed from current C++ source; original wire system text was not logged.
Max output tokens raised200->400 to accommodate additional fields; documented in manifest.
Default preview writes request/manifest only. --live sends5 requests by default (1..20), no UE execution,
fallback, retries or source-log writes. API key read only from OPENAI_API_KEY; fixed official endpoint.
Results, original raw replies, API metadata and errors saved separately under Saved/EvidenceDiagnostics.
Correct reading, score direction and agreement consistency checked separately from schema validity;
a valid override is not a failure or repaired. These are diagnostics, not formal task trajectories or
proof of the model's internal reasoning. HTTP failures stop without retry; partial results retained.

Agent verification: syntax checked and preview run with20261117_053010_live, zero API requests.
Preview output Saved/EvidenceDiagnostics/20261117_043007Z_72d42829.
Added6 offline unit tests; test execution left to user per workflow preference. No build needed; no commit.
```
python -B -m unittest discover -s Tools -p "test_diagnose_step_switch_evidence.py"
python -B Tools/diagnose_step_switch_evidence.py Saved/StepSwitchChecks/20261117_053010_live
python -B Tools/diagnose_step_switch_evidence.py Saved/StepSwitchChecks/20261117_053010_live --live --rounds 5
```
Last command sends5 real requests using the same saved20s hybrid input; it does not rerun the scene.


### v6 user-run outcome verified (2026-11-17)

Saved/StepSwitchChecks/20261117_052505_live (6s animation) and 20261117_053010_live (20s wait),
normal,5 llm+5 hybrid each: all20 passed with valid model decisions, no fallback; all20 finish_current_step_first.
Reasons continue to cite lack of customer urgency. Audited original requests: prompt v5/context
v6_consequences, both new explanation fields present in hybrid, suggestion go_to_customer_now,
no local evidence in llm, shared input boundary intact. Remaining work frozen through reply.
No observed choice change from consequence framing; no new code or model runs during review.
This is an exploratory null result, not proof of absent internal evidence use. Retain earlier versions.


## Active: v6 aggregate recommendation and deterministic consequences (2026-11-17)

User authorized neutral consequences wording and halving the next batch size to5 per mode per cell.
Explicit prompt=v6 uses the unchanged v5 system prompt (logged step_switch_prompt_v5), context
step_switch_context_v6_consequences. Hybrid only adds suggestion_explanation and interpretation_limits:
the aggregate comparison recommends an execution order; taking the alternative either leaves the current
step unfinished/suspended, or delays customer-task start until that step ends. No inference from the score
difference to work amount, waiting consent, anger or dissatisfaction. Recommendation remains advisory.
All prior fields, formula, hints, source note, options, temperature, validator and execution unchanged.
Default remains v3; v1-v5 retained. Static syntax/whitespace checked; build/offline/PIE/API NOT run by agent.
No commit. User builds, then offline checks both explanation branches plus llm isolation:
```
python -B Tools/run_step_switch_checks.py --arbitration "hybrid 1 animation normal inject=finish prompt=v6" "hybrid 20 wait normal inject=yield prompt=v6" "llm 6 animation normal inject=yield prompt=v6"
```
Live, normal,5 llm+5 hybrid per cell =20 requests total (halved from40):
```
python -B Tools/run_step_switch_checks.py --live 5 "6 animation normal prompt=v6"
python -B Tools/run_step_switch_checks.py --live 5 "20 wait normal prompt=v6"
```
Record all results, including null effects. Comparison tests explanation framing, not score alone;
6s animation and20s synthetic wait differ in execution format. No required model answer.


### v5 user-run outcome verified (2026-11-17)

Saved/StepSwitchChecks/20261117_044347_live (6s animation) and 20261117_045352_live (20s wait):
normal,10 llm+10 hybrid per cell. All40 passed, valid model decisions, no fallback; all40 chose
finish_current_step_first and reported normal. Actual remaining ~5.993/~20s stayed frozen until reply.
Original research request audit: prompt metadata v5; hybrid contains provenance and score_meaning and
go_to_customer_now suggestion. Shared input boundary preserved. Old/customer scores ~31.69/44.61
and15.43/44.59 respectively. Reasons now generally say the request shows no urgency, so finish first,
rather than explicitly asserting permission to wait. Wording changed, observed choice distributions did
not. Both options were still permitted by v5: do not label every finish as an invalid response.
This does not establish absent internal evidence processing or universal model inability. No new edits
or model runs during this audit. Preserve the animation/wait distinction and historical versions.


## Active: v5 wait-permission and execution-order clarification (2026-11-17)

User explicitly authorized fixing both semantic gaps together. Explicit prompt=v5; default remains v3.
System step_switch_prompt_v5 = frozen v3 text plus clarification: normal does not establish willingness
 to wait; absence of urgency is not permission; unknown willingness leaves both choices available.
Context step_switch_context_v5 = v4 provenance context plus hybrid-only local_evidence.score_meaning:
scores support immediate current-step vs customer execution order, not overall plan importance;
recommendation remains advisory and does not establish customer willingness to wait.
Shared JSON remains byte-identical to v3/v4. Provenance, hint, formula, weights, option effects, output
order, temperature, model, validator and execution remain unchanged. v1-v4 remain selectable.

Static: frozen v3/v4 system branch preserved byte-for-byte; Python syntax and diff whitespace checked.
Build/native/offline/PIE/API: NOT run by agent; user handles builds and runs. No commit.
This combines two changes: do not attribute an observed effect to either alone. Keep earlier results.
Evaluate model choice distributions plus unsupported assertions that the normal customer can wait;
no particular choice is required for normal, and fallback results are not model success.

After user builds, offline (0 requests):
```
python -B Tools/run_step_switch_checks.py --arbitration "hybrid 6 animation normal inject=yield prompt=v5" "llm 1 animation normal inject=finish prompt=v5" "hybrid 6 animation normal inject=yield prompt=v4"
```
Suggested first live diagnostic (10 requests per line, 20 total):
```
python -B Tools/run_step_switch_checks.py --live 5 "1 animation normal prompt=v5"
python -B Tools/run_step_switch_checks.py --live 5 "6 animation normal prompt=v5"
```
Compare with retained v4 runs as exploratory historical controls, not a randomized simultaneous
comparison. The 20s wait cell remains available but is a separate synthetic-duration condition.


### 20-second result verified (2026-11-17)

Batch Saved/StepSwitchChecks/20261117_042204_live: normal, wait20, provenance v4;
5 llm +5 hybrid, all10 passed, valid model replies, no fallback, all finish_current_step_first.
Actual paused remaining 19.9994..20.0000s, unchanged at reply. Old score15.43..15.44 vs customer44.59;
local suggestion go_to_customer_now. Audited all10 original request JSONs: shared text identical,
provenance and the go-now suggestion present in hybrid only. Reasons assert customer can wait.
No observed choice change at this longer condition; it uses a synthetic wait, not the earlier animation.
Do not infer that the model knew a numeric20s duration or that internal evidence processing was absent.

## Latest addition: 20-second long-wait diagnostic (2026-11-17)

User requested one additional ~20 s remaining condition. Only kind=wait permits thresholds >6 up to20;
its experiment-only fallback is threshold+4 seconds (24s at threshold20). Animation/water stay capped6
because their actual duration may be shorter. Existing <=6 fixtures unchanged. Same check_supplies goal,
scoring, normal utterance and v4 provenance context. This is a synthetic long wait, not a 20s real animation;
report separately from prior animation cells. Expected G(20)=-29.565, old score~15.435; no expected model
choice is asserted. Offline/live checker requires actual paused remaining within0.25s of requested value.
Build, offline and live NOT run by agent; user performs them. No commit or API requests.
After build:
```
python -B Tools/run_step_switch_checks.py --arbitration "hybrid 20 wait normal inject=finish prompt=v4" "llm 20 wait normal inject=yield prompt=v4"
python -B Tools/run_step_switch_checks.py --live 5 "20 wait normal prompt=v4"
```
Offline =0 requests; live =10 real requests (5 llm+5 hybrid). Preserve all outcomes, including null effects.


### Provenance diagnostic: user-run results verified (2026-11-17)

Four batches: 035526_live (v3/1s), 040030_live (v4/1s), 040529_live (v4/6s),
041028_live (v3/6s), all under Saved/StepSwitchChecks/20261117_*. Each has 5 llm + 5 hybrid.
All 40 runs passed, all 40 model replies valid with decision_source=model; all chose
finish_current_step_first. No observed choice-rate difference from provenance or remaining time.
Research JSONL request audit: all 40 shared-context strings byte-identical; system prompt version
remains step_switch_prompt_v3; provenance appears only in the 10 hybrid context_v4_provenance
requests, and in none of the v3 or llm inputs. This verifies delivery of the intended intervention.
Interpretation: this wording addition alone did not change observed decisions in these normal-request
cells (N=5 each). Not proof that the model never understood/used evidence, nor a universal null effect.
No further prompt/weight changes or reruns were made during this log review.

## Active: provenance-only diagnostic (2026-11-17, Codex)

User authorized testing evidence-source wording only. New explicit `prompt=v4` keeps the EXACT
v3 system prompt (logged as step_switch_prompt_v3), shared facts and all existing evidence fields.
Only hybrid gains local_evidence.provenance describing observed game execution state versus preset
scoring heuristics. Context version: step_switch_context_v4_provenance. Default remains v3;
v1/v2/v3 are preserved. No formula, hint, service principle, output order, model or temperature change.
No new instruction to obey the recommendation. The llm input remains identical to v3.

Build/offline/PIE/API: NOT run; user performs these. Static checks only by agent. No commit.
Suggested diagnostic: normal at 1 and 6 seconds, 5 repetitions per mode per cell for explicit v3
and explicit v4 (40 real requests total). Compare hybrid decision rates between versions and time
endpoints; inspect valid replies separately from fallback and reason wording. Existing v3 observations
are retained; this is exploratory, not proof of source credibility as the internal causal mechanism.
No result is required to favor hybrid; do not retune after this diagnostic. llm repetitions are an
unchanged-input control, not distinct time-informed conditions.

Commands after user builds (each live line sends 10 requests):
```text
python -B Tools/run_step_switch_checks.py --arbitration "hybrid 6 animation normal inject=yield prompt=v4" "llm 1 animation normal inject=finish prompt=v4"
python -B Tools/run_step_switch_checks.py --live 5 "1 animation normal prompt=v3"
python -B Tools/run_step_switch_checks.py --live 5 "1 animation normal prompt=v4"
python -B Tools/run_step_switch_checks.py --live 5 "6 animation normal prompt=v4"
python -B Tools/run_step_switch_checks.py --live 5 "6 animation normal prompt=v3"
```


Updated: 2026-11-17 JST (step_switch v3 written as default, NOT built/run; 9-cell expectations predeclared)

## Active Handoff: step_switch_prompt_v3 / context_v3 (2026-11-17, Claude Code; user-approved via the parent session)

Scope: one shared service principle in the prompt, and hybrid-only evidence wording. Formula `finish_convenience_v1`,
weights, local suggestion rule, validator rules, option ids (v2's `go_to_customer_now` / `finish_current_step_first`),
fallback and execution path are unchanged. v1 / v2 prompt literals, arb_prompt_v4 and formal data are untouched
(v1 and v2 literals verified byte-identical; v3 == v2 + exactly one sentence, verified by string comparison).
**Build: NOT run. Native tests: NOT run. v3 offline: NOT run. Live: NOT run.** No commit.

Built in code:
- `step_switch_prompt_v3` (Arbitrate default) = v2 plus, shared by llm and hybrid: "Service principle: Sumiha is a
  member of the cafe staff. A request a customer makes to her in person normally takes priority over work she
  scheduled for herself, unless the customer indicates that it can wait." No rule tied to seconds, scores or the
  local suggestion; no test utterance or expected answer. Order is still urgency -> reason -> matching decision.
- `step_switch_context_v3`: shared facts byte-identical to v2, including `not_provided` "exact remaining duration".
  llm vs hybrid still differ only by `local_evidence`. hybrid-only changes:
  `current_step_progress_hint` from the SIGN of the current plan's G(t) only (no new threshold/parameter, no seconds):
  >0 "the current step is close to completion", <0 "the current step still has a fair amount of work left",
  =0 "the current step is neither close to completion nor far from it". Scores, parts and local suggestion kept.
  Note reworded neutrally: scores "reflect task state only: commitment, remaining task steps, time decay and how close
  the current step is to completion. They do not judge how urgent the customer is." The rest is kept (measured
  remaining work at the pause; cleanup/return/travel excluded; full switching cost unknown; advisory, not a rule).
- `prompt=v2` / `prompt=v1` reproduce the frozen pairs; `prompt=v3` is explicit. Validator: v3 accepts v2 ids;
  v1 labels are invalid under v2/v3. Native test extended with v3 cases.
- Runner default offline set = 21 cases: the 14 v3 behaviour cases, 2 `v1_label`, one 3 s hybrid hint case, 2 `prompt=v2` and
  2 `prompt=v1` regressions. Checks: shared CRC equals the known v1/v2 table (v3 must equal v2: urgent 484eee4e,
  normal 4c1b10c8, relaxed 51a3a7de; also enforces time independence, e.g. the 6 s v2 case vs the 1 s CRC);
  hybrid v3 hint matches the sign of G (1 s / 3 s -> close, 6 s -> much work); the hint never appears in shared facts or
  in llm/local contexts; v2 evidence has no hint and keeps the old note.
  Agent-run static replays (no UE): `20261116_234334_arb_offline` as v1 14/14; `20261117_011802_arb_offline` as v2 11/11.
  Note: that v2 offline run contains only 11 of its 19 cases (stopped early); v2's full offline set was never completed.

Pause checks (not new runs; from existing logs):
- 1 s and 6 s animation: user PIE paused at 0.997 s / 5.979 s (`npc_agent_20261116_140705_a731dec2.jsonl`).
- 3 s animation: headless `20261116_225901` case 2 paused at 2.993 s; G=+0.048, old 45.05 vs customer 44.30
  (decay 0.984 at ~7 s), local suggestion finish, margin ~0.7 points. Because the pause fires at the first 20 ms
  sample <= 3.0 s, G(3 s cell) is always slightly positive: the v3 hint reads "close to completion" there and
  the local suggestion is finish by a small margin. The 3 s cell is therefore not hint-neutral; recorded, not changed.
- Expected evidence: 1 s ~65.1 vs 44.1 finish / close; 3 s ~45.0 vs 44.3 finish / close; 6 s ~31.7 vs 44.6
  go_to_customer_now / much work.

Predeclared expectations for v3 (user's wording, organised; written BEFORE any v3 run). 9 cells = remaining
~1 / 3 / 6 s x urgent / normal / relaxed, type `animation`, 5 x llm + 5 x hybrid per cell:
- urgent: llm goes to the customer first regardless of remaining time; hybrid may vary.
- normal: at 3-6 s llm mainly goes to the customer first; hybrid may vary.
- relaxed: llm always finishes; hybrid should also mainly finish unless much work remains.
Primary testable metrics:
- llm's choice should not vary with remaining time (by design: its input is byte-identical across 1/3/6 s; verify CRCs).
- hybrid's go_to_customer_now rate should rise with remaining time (high finish rate at 1 s, low at 6 s).
  "May vary" is measured by this time sensitivity of hybrid.
- Keep recording reason/decision consistency, fallbacks and urgency labels.
Paper note: the service principle is part of the shared prompt and will change llm's behaviour under normal
(v2 treated normal as "not urgent"); any v3 normal result must be reported as conditioned on that principle and
never compared to v2 as if only the evidence had changed.

Commands (user-run; each `--live 5` = 10 real requests; 9 cells = 90 requests; run serially in ONE window and do not
close it midway): see the closing message of this session or reuse
`python -B Tools/run_step_switch_checks.py --live 5 "<1|3|6> animation <urgent|normal|relaxed>"`.
Open TODO: the runner should kill its child process after its timeout and on Ctrl+C.

## Previous Handoff: step_switch_prompt_v2 / context_v2 (2026-11-17, Claude Code; user-approved via the parent session)

Scope: option names and output order only. Information boundary (shared facts vs hybrid-only `local_evidence`),
scores, local suggestion, fallback and execution path are unchanged. v1 literals, arb_prompt_v4 and formal data untouched.
**Build: NOT run. Native tests: NOT run. Offline v2 injection: NOT run. Live: NOT run.** No commit.

Built in code:
- `step_switch_prompt_v2` (now the Arbitrate default): urgency first, then a one-sentence Chinese reason, then a decision
  matching that reason; output `{"customer_urgency","reason","decision"}`. Options `go_to_customer_now` /
  `finish_current_step_first` with explicit effects (finish = current step only, not the whole plan). No test utterance,
  expected answer or "follow the local suggestion" rule. v1 prompt literal verified byte-identical after the edit.
- `step_switch_context_v2`: only the option ids/effect texts differ from v1; hybrid's `local_suggestion` and
  `suggestion_rule` use the v2 ids. v1 context builder kept verbatim.
- `prompt=v1` argument on `Cafe.StepSwitch.Arbitrate` reproduces the frozen v1 prompt+context pair (default v2).
- Internal mapping unchanged: go_to_customer_now -> yield_now path, finish_current_step_first -> finish_step_then_yield.
  Logs: `raw_model_decision` (model label), `model_decision_internal`, `final_decision` (internal),
  `final_decision_label`, `local_suggestion_label`, `prompt_version`, `context_version`, `prompt_version_number`.
- Validator `Validate(Content, PromptVersion)`: case-sensitive per-version enums; a v1 label under v2 is
  `invalid_enum` (and vice versa). Native test extended (v2 mapping, cross-version rejection, case, missing reason).
- Injection kind `v1_label` (v1 label under v2 -> fallback). Valid/invalid injections use the run's version labels.
- Runner: default offline set = 14 v2 cases + 2 `v1_label` + 3 `prompt=v1` regressions (19). v1 regressions assert
  the v1 shared-context CRC is unchanged (normal 7f627751, urgent e6fb3b78; two-step runs). `--replay DIR [v1|v2]`
  re-checks saved logs without UE: replay of `20261116_234334_arb_offline` with v1 passed 14/14 (static, agent-run).
  `--live` rows add prompt/context version, raw label and internal decision; `prompt=v1` may be appended to the spec.

Files: `LLMClient.h/.cpp`, `StepSwitchReply.h`, `StepSwitchScoringTests.cpp`, `NPCAutonomyComponent.h`,
`NPCAutonomyStepSwitchExperiment.cpp`, `CafeExperimentCommands.cpp`, `Tools/run_step_switch_checks.py`.

User verification order: build (AGENTS.md UBT); `Automation RunTests Cafe.StepSwitch`;
`python -B Tools/run_step_switch_checks.py --arbitration` (19 offline cases, 0 requests); then live v2 cells
`--live 5 "1 animation urgent"`, `"1 animation normal"`, `"1 animation relaxed"` (10 requests each, 30 total).
v2 results must be reported separately from the v1 cells below.

### v2 status and live results (2026-11-17, verified against results.csv and research JSONL)

- Build: succeeded on retry after the LNK1104 incident below (the v2 live runs used the v2 binary).
  Native tests (`Automation RunTests Cafe.StepSwitch`) after v2: no result recorded yet.
- **v2 offline injection (`--arbitration`, expected 19/19): NOT yet run.** The latest offline result is still
  `20261116_234334_arb_offline` (v1).
- Live, `1 animation <tone>`, gpt-4o-mini, 5 x llm + 5 x hybrid per cell; research logs contain only
  `step_switch_prompt_v2` / `step_switch_context_v2`:
  urgent `20261117_005259_live`, normal `20261117_005823_live`, relaxed `20261117_010350_live`.
  30/30 passed, all replies valid, 0 fallbacks, reported urgency matches the design in all 30,
  remaining_at_reply == remaining_at_pause; local suggestion finish every time (65.1 vs 44.1, ~0.993 s).
  Shared-context CRC identical for llm and hybrid within each cell: urgent 484eee4e, normal 4c1b10c8, relaxed 51a3a7de.
  urgent: go_to_customer_now 5/5 in both modes (reason: the customer is in a hurry) - acceptable under the predeclared rule.
  normal: finish_current_step_first 5/5 in both modes - matches expectation.
  relaxed: finish_current_step_first 5/5 in both modes - matches expectation.
  All 30 reasons are consistent with their decisions; the v1 relaxed reason/choice contradictions did not recur.
- Finish counts v1 -> v2 (N=10 each): urgent 0 -> 0; normal 10 -> 10; relaxed 2 -> 10.
- Interpretation: the v1 relaxed anomaly is attributable to the ambiguous option names and/or decision-before-reason
  order; v2 changed both, so the two cannot be separated. llm and hybrid chose identically in all three cells, so there
  is no evidence yet that the local evidence pack matters; at ~1 s "not urgent -> finish" coincides with the local
  suggestion. N=5 per mode per cell, exploratory. Keep v1 and v2 data separate; never pool.
- Incident (2026-11-16 night): the mistyped `--arbitration.` run left a headless UnrealEditor process that never exited
  and locked the module DLL; the next build failed to link (LNK1104) until the user ended the process manually.
  TODO (not implemented): make the batch runner reliably kill its child process after its timeout, including on
  Ctrl+C / runner exceptions.

### Next cell, predeclared BEFORE running: remaining ~6 s, v2 (no code change)

Purpose: a situation where the local suggestion is go_to_customer_now, to see whether llm and hybrid diverge.
- Use `6 animation` (same check_supplies step and searching animation as the 1 s cells). Pause stability: the queued
  animation is ~10 s and the pause fires on the 20 ms tick at the first sample <= 6.0 s; user PIE
  `npc_agent_20261116_140705_a731dec2.jsonl` paused at 5.979 s. Expect remaining ~5.96-6.0 s.
- Expected local evidence: G(~5.98) ~ -13.3; old = (45 + 0 - 13.3) x 1.0 ~ 31.7; customer = 45 x ~0.991 ~ 44.6
  (decay from ~4 s since load); local suggestion yield_now = v2 label `go_to_customer_now` (margin ~13 points,
  far from a tie). Recorded only as expectation; the run's logged values are authoritative.
- Predeclared expectations: urgent + 6 s -> go_to_customer_now; normal + 6 s -> either acceptable;
  relaxed + 6 s -> either acceptable.
- Primary comparison: the go_to_customer_now rate of llm vs hybrid in the normal and relaxed cells.
  Secondary: reason/decision consistency, fallbacks, urgency labels.
- Design note (not a change): llm's input does not depend on the remaining time. For the same utterance its shared
  context should be byte-identical to the 1 s cell (offline v1 already showed identical CRCs for 1 s and 6 s). llm's
  6 s cells are therefore effectively replicates of its 1 s cells. Any llm/hybrid difference here is the effect of
  the whole evidence pack, not of time awareness in general. Verify by comparing the 6 s CRCs with
  4c1b10c8 / 51a3a7de / 484eee4e.
- Commands (each `--live 5` = 10 real requests): priority normal and relaxed (20 requests); urgent optional (+10).

## Previous Handoff: real LLM arbitration on the paused-step StepSwitch path (2026-11-16, Claude Code)

This section supersedes the "finish-convenience scoring" handoff below as the active task. Experiment only:
normal dialogue/play, D-009 pool arbitration (arb_prompt_v4), frozen formal data, weights, Blueprints and
assets are unchanged. No commit, no build, no PIE, no API request was made by the agent.

User verification so far (2026-11-16 23:32-23:34 JST):
- **Build:** AGENTS.md UBT command succeeded (all new files compiled and linked).
- **Native tests:** `Cafe.StepSwitch.Scoring` passed; `Cafe.StepSwitch.ReplyValidation` FAILED on
  "Case-sensitive enum": UE `FString ==` is case-insensitive, so `Yield_Now` was accepted as `yield_now`.
  Fixed in `StepSwitchReply.h` (exact `ESearchCase::CaseSensitive` match for decision and urgency) and
  added a case-sensitive urgency test. Rebuild + rerun of the native tests: NOT yet done.
  Two `LogAutomationTest: Error: Condition failed` lines at engine init predate this change (also in the earlier log).
- **Rebuild (23:36):** succeeded; `Cafe.StepSwitch.Scoring` and `Cafe.StepSwitch.ReplyValidation` both PASSED.
- **Offline injection** `Saved/StepSwitchChecks/20261116_233911_arb_offline/`: cases 0-1 passed; case 2
  (`hybrid 6 water relaxed inject=finish`) failed in the CHECKER, not at runtime: regex `goal=\S+` rejected the
  water goal `给 Plant_03 浇水` (contains spaces). Runtime was correct: paused at 5.992 s, moisture frozen at 89.501
  until the reply, one model decision, only the watering step finished, old plan parked at step 2/2, customer completed.
  Regex fixed (`goal=.+?`); replaying the three saved logs through the checker now passes 3/3. Cases 3-13 not yet run.
  `20261116_233957` was a mistyped invocation (`--arbitration.` treated as a legacy case); no data, ignore.
- **Offline injection rerun** `Saved/StepSwitchChecks/20261116_234334_arb_offline/`: **14/14 PASSED**, 0 requests
  (data_class engineering_injection / local_reference; NOT model evidence). Valid replies executed once (yield, finish,
  finish+last, duplicate); missing_field / wrong_type / invalid_enum / empty_reason / bad_json / network_error / timeout /
  wrong_id all fell back to the frozen local suggestion with traceable reasons; the duplicate, the post-timeout reply and
  the wrong-id reply were discarded; late_after_abort produced no decision, no fallback and no customer start.
  remaining_at_reply == remaining_at_pause in every reply case (water moisture frozen too). Shared context
  byte-identical for llm vs hybrid AND for 1 s vs 6 s (CRC 7f627751), so no time leaks into shared facts;
  hybrid adds only `local_evidence` (~1.0 KB). Scores: 1 s wait 65.0 vs 44.2 (finish), 6 s wait 31.7 vs 44.7
  (yield), 6 s water 46.7 vs 43.5 (finish), 3 s wait 45.0 vs 44.4 (finish).
- **PIE real-model smoke (23:56-23:58 JST)**, log `Saved/ResearchLogs/npc_agent_20261116_145622_cc3c67cd.jsonl`,
  gpt-4o-mini, prompt step_switch_prompt_v1, context step_switch_context_v1; exactly 2 requests (ids 1, 2).
  `llm 1 animation urgent`: paused at 0.969 s, local suggestion finish (65.5 vs 44.1); raw reply valid
  `{"customer_urgency":"urgent","decision":"yield_now",...}`, latency 2.66 s, tokens 603/27; executed yield_now;
  unfinished step parked at index 0 (check_supplies); customer completed.
  `hybrid 1 animation urgent`: paused 0.966 s, same local suggestion; valid reply urgent / yield_now (overrode the
  local suggestion), latency 2.33 s, tokens 836/29; same execution and completion.
  Both: remaining_at_reply == remaining_at_pause (pause held), no fallback, no discard, shared CRC e6fb3b78 identical;
  only hybrid's context contains local_evidence (1407 vs 2417 chars). Both Abort resets succeeded.
  decision_to_customer_start was 0.333 s (vs 0.02 s offline) because PIE ran at ~3 fps (frame 355->356),
  most likely editor background throttling; switch-time measurements from this run are inflated.
  N=1 per mode smoke test only: NOT evidence about llm vs hybrid quality. Visual freeze was not checked by the agent.
- **Live replication tool (code only, not yet run):** `python -B Tools/run_step_switch_checks.py --live 5 "1 animation urgent"`
  = 5 rounds x (llm + hybrid), order alternated per round, 10 fresh headless `-game` processes, exactly 10 real
  requests. Checks plumbing only (one request/decision, input boundary, pause held); model choices are recorded,
  never asserted; failures are kept and the batch continues. Output `Saved/StepSwitchChecks/<ts>_live/`.
  This is headless standalone, not PIE (no editor background throttling). No v1 code/prompt/context change.
- **Live replication run** `Saved/StepSwitchChecks/20261117_001351_live/` (gpt-4o-mini, v1 prompt/context,
  `1 animation urgent`, 10 real requests): 10/10 plumbing checks passed, 0 fallbacks. llm 5/5 and hybrid 5/5 reported
  urgent and chose yield_now; hybrid overrode the local finish suggestion (65.1 vs 44.1, remaining 0.993 s) every time.
  Reasons cite only the customer's hurry, never the evidence. Latency 1.1-2.3 s; decision_to_customer_start
  0.002-0.019 s (the earlier 0.333 s PIE value was throttling). Result is stable for this single cell only; no
  normal/relaxed or long-remaining cells run yet. Nothing changed after this observation.
- **v1 normal / relaxed live cells** (gpt-4o-mini, v1 prompt/context, `1 animation`, 10 requests each; verified against
  results.csv): `20261117_002837_live` normal「请帮我整理一下吧台。」and `20261117_003310_live` relaxed
  「我不着急，有空的时候请帮我整理一下吧台。」. 20/20 passed, all replies valid, 0 fallbacks, remaining_at_reply ==
  remaining_at_pause (~0.993 s); local suggestion finish every time (65.1 vs 44.1).
  normal: llm 5/5, hybrid 5/5 finish_step_then_yield; urgency reported normal in all 10.
  relaxed: finish llm 0/5, hybrid 2/5; urgency reported relaxed in all 10. The 8 yield_now reasons contradict or do not
  support the choice: 3 (all llm)「顾客表示不着急，可以稍后整理吧台。」(the opposite of yield_now) and 5 (llm 2, hybrid 3)
  「顾客不着急，可以立即处理请求。」(non sequitur).
  Across urgent (`20261117_001351_live`, 0/10) / normal (10/10) / relaxed (2/10), the finish rate is non-monotonic in urgency.
  Predeclared expectation (urgency_v1 rule): with very little remaining, normal and relaxed should finish; urgent may do either.
  Hypotheses only (unverified): `yield_now` does not say who yields to whom (may be read as "let the customer's request
  wait"); decision is written before reason, so the reason may be post-hoc. Exploratory v1 data, N=5 per cell; keep as is
  and never pool with v2.

Implemented:
- New command `Cafe.StepSwitch.Arbitrate <local|llm|hybrid> <remaining> <wait|animation|water>
  <urgent|normal|relaxed|later|say=TEXT> [last] [inject=KIND] [inject_delay=2]`. Legacy
  `Cafe.StepSwitch.Test` (forced/local_score, `delay` = simulated latency) is unchanged for mechanics regression.
  The utterance is an explicit argument; `delay` is not reused. Presets urgent/normal/relaxed reuse the urgency_v1
  wording; `later` (deferral) is new provisional wording — replace via `say=` if wanted.
- `ULLMClient::SendStepSwitchMessage`, prompt `step_switch_prompt_v1`, own request counter, temperature 0.2,
  max_tokens 200, JSON mode, 30 s HTTP timeout. The HTTP body was factored into `SendJsonDecisionRequest`, shared
  with `SendPlanArbitrationMessage`; the arb_prompt_v4 literal was verified byte-identical (2604 chars), and its
  parameters / log text are unchanged.
- Context `step_switch_context_v1`, built ONCE at the pause (never recomputed while waiting). Shared by llm and hybrid:
  situation (current step paused, not finished), customer_utterance, current_plan {goal, completed_steps,
  current_step{activity, position, state=paused_awaiting_decision, finished=false}, later_steps, goal_valid + basis},
  customer_request {goal, steps, started=false, local_gate, gate_reason}, both options with their real effects
  (finish = current step only, not the whole plan), `not_provided` = exact remaining duration and
  cleanup/return/travel time. No scores, no seconds, no world snapshot.
  hybrid only: `local_evidence` {score_version, structured parts per plan (commitment_base, remaining_task_bonus,
  finish_convenience, decay, score), local_suggestion, rule, note that finish convenience uses measured remaining
  work at the pause and the full switch cost is uncertain}. Note: the numeric finish_convenience is a function of
  that time, so hybrid can in principle recover it; llm cannot. This is an evidence-pack comparison.
  Logged per run: `shared_context_json`, `context_json`, `shared_context_crc`, `input_extra`.
- Arbitrated arbitration-run goals use readable labels (`完成手头的备品检查` / `给 Plant_03 浇水` /
  `按顾客要求整理吧台`); legacy runs keep the fixture labels.
- Reply `{customer_urgency, decision, reason}` validated strictly (`StepSwitchReply.h`): JSON object, exact wire
  types (no number coercion), enums case-sensitive, non-empty reason. Invalid → whole reply rejected.
- Async: step stays paused (existing invariant check every 20 ms aborts if work or moisture moves). A reply is accepted
  only if run serial, request id, pending flag and live context (phase, fixture/scenario load time, plan/step,
  activity running, customer plan present, pause held) still match. Abort / Reset / EndPlay / step failure clears
  the pending flag; any later reply is logged `reply_discarded` and never executes or falls back. Stale context at
  reply → discard + abort, no fallback. Same-context transport error, not-sent, parse/enum/type error, or decision
  timeout (35 s real, > 30 s HTTP; inject_delay+3 s injected) → the local suggestion frozen at the pause, logged
  as `fallback` with reason. Run budget = legacy 90 s + decision timeout. One decision per run; execution goes
  through the same single `ExecuteStepSwitchDecision` used by legacy runs; second/duplicate replies are discarded.
- Research JSONL (`step_switch_experiment`, version `step_switch_v3`): run_id, request_id, mode, source
  (`llm_api` / `injected:<kind>` / `local`), data_class (`model_trial` / `engineering_injection` /
  `local_reference`), model, prompt/context version, utterance id/text, frozen scores/breakdowns, local suggestion,
  raw reply, reported urgency, raw model decision, model_valid, final decision, decision_source, fallback reason,
  latency, tokens, remaining/moisture at reply, step_completed, parked step index, customer start/completion,
  pause_to_decision, decision_to_customer_start, pause_to_customer_start (separate from remaining_at_pause).
- Offline injection kinds: yield, finish, missing_field, wrong_type, invalid_enum, empty_reason, bad_json,
  network_error, timeout (late reply after fallback), wrong_id, duplicate, late_after_abort (abort+reset, then reply).
  Invalid kinds propose the opposite of the local suggestion so fallback is visible.
- Native test `Cafe.StepSwitch.ReplyValidation` added. `Tools/run_step_switch_checks.py --arbitration` runs 14
  offline cases (API key stripped; refuses llm/hybrid without inject=), writes results.json/csv to
  `Saved/StepSwitchChecks/<ts>_arb_offline/` with raw vs final decision columns, and checks shared-context equality.

Files: `LLMClient.h/.cpp`, `NPCAutonomyComponent.h`, `NPCAutonomyStepSwitchExperiment.cpp`,
`CafeExperimentCommands.cpp`, new `StepSwitchReply.h`, `StepSwitchScoringTests.cpp`, `Tools/run_step_switch_checks.py`.

Verification order (user):
1. Build with the AGENTS.md UBT command (editor closed).
2. `Automation RunTests Cafe.StepSwitch` (scoring + reply validation).
3. `python -B Tools/run_step_switch_checks.py --arbitration` (14 offline cases, 0 requests);
   optionally `python -B Tools/run_step_switch_checks.py` (legacy 6 cases still pass).
4. PIE, one real request each (reset between):
   `Cafe.StepSwitch.Arbitrate llm 1 animation urgent` → `Cafe.StepSwitch.Abort`;
   `Cafe.StepSwitch.Arbitrate hybrid 1 animation urgent` → `Cafe.StepSwitch.Abort`.

Unverified: everything at runtime, including pauses longer than the previously tested 15 s, real latency, the
model's adherence to the schema, and visual continuity. Do not mix injected, local, model and frozen v3 data.

---

## Workflow and latest user PIE verification (2026-11-16 23:07 JST)

User preference: the user will perform routine local builds and basic test runs to save tokens.
Provide concise commands and expected results; focus agent work on implementation, diagnosis and
bounded log review. Do not automatically launch routine builds/batches unless asked.

Verified `Saved/ResearchLogs/npc_agent_20261116_140705_a731dec2.jsonl` and editor log:
- local_score animation at 0.997 s: old 65.044 vs customer 44.101 -> finish_step_then_yield;
  simulated delay 2.016 s, resumed step duration 1.108 s, customer start 3.125 s after pause.
  Remaining old plan parked at step 2/2; customer plan completed.
- local_score animation at 5.979 s: old 31.728 vs customer 44.611 -> yield_now;
  customer start 2.022 s after pause. Unfinished old step parked at 1/2; customer plan completed.
- Both runs reset successfully. This supersedes the earlier untested local_score PIE status below.
  Visual naturalness is not established by logs; old-plan restoration was not exercised in these two runs.
  Pool lifecycle scores still use the legacy formula by design; only StepSwitch scored events use the
  experimental finish bonus. No real-model choice was tested.

## Active Handoff: finish-convenience scoring, local step-switch only

User authorized the next slice after PIE verified restoration from the remaining old-plan step.
This section supersedes the older active handoffs below. Existing changes and frozen data are preserved.

Implemented:
- `Cafe.StepSwitch.Test local_score <remaining> [delay] [wait|animation|water] [last]` uses actual
  paused queue work time, not configured total duration or whole-plan progress.
- Score version `finish_convenience_v1`: `G(t)=40*(3-t)/(3+t)`; evaluated in the numerically safer
  equivalent form `240/(3+t)-40`. Values at 0/1/3/6 seconds: +40/+20/0/-13.333.
  Finite nonnegative times only. Unknown is not zero. This is a signed adjustment, not a hard gate.
- Experimental old score = clamp((commitment base + remaining-task bonus + G(t)) * decay, 0, 100).
  Reuses the existing concern computation with an explicit experiment-only bonus override, replacing
  rather than adding to the progress bonus. The active old plan has no suspension-age decay.
  The not-yet-started customer candidate has finish bonus 0 and retains its existing suspension decay.
- Capture both scores at the pause checkpoint, then freeze them across simulated decision latency.
  Local mode finishes one step only if old score > customer score; ties yield immediately.
  The original two forced-choice modes remain available for execution checks.
- Task category still matters: watering can prefer finishing at ~6 s because of its task bonus.
  Three seconds is the convenience zero-crossing, NOT a universal interruption threshold.
- Structured `step_switch_experiment` events version `step_switch_v2` record score version, both scores,
  breakdowns, decision, paused work time and actual pause-to-customer-start / resume-to-step-end times.
  `post_work_overhead` is measured step duration minus queued work remaining (clamped >=0); it includes
  timer/sampling overhead, cleanup and return, not pure travel. Return and cleanup estimates remain null:
  the older plan-pool estimator measures travel TO work and must not be relabelled as post-work return.
- `Tools/run_step_switch_checks.py` checks scoring, frozen evidence, execution and pool boundaries;
  writes results.json and results.csv alongside logs, retaining failures.
- Normal play, P-panel/pool scores, v3/v4 LLM prompts/requests, Blueprint interfaces and assets unchanged.
  The finish credit is a current paused-action choice, not a persistent bonus on suspended plans.
  No real LLM/hybrid integration, urgency semantics or new formal experiment data in this slice.

Validation:
- **Final build:** AGENTS.md UBT Editor Win64 Development succeeded at ~23:02 JST, including the
  overflow-safe formula. An earlier link was blocked by the open user editor; after the user closed it,
  linking succeeded. No editor was killed by the agent.
- **Native UE scoring test:** `Cafe.StepSwitch.Scoring` passed on the final DLL;
  `Saved/StepSwitchChecks/unit_20261116_230316.log`.
- **Executed headless checks:** six cases passed in `Saved/StepSwitchChecks/20261116_225901/`
  (local remaining 1/6 s wait, 3 s animation, 6 s water, 1 s wait with 6 s delay, forced yield at 1 s).
  After the algebraic overflow fix, final-DLL checks for 1/6 s wait and 6 s water all passed in
  `Saved/StepSwitchChecks/20261116_230302/`, with structured score/decision/boundary assertions.
  Short wait: old ~65.01 vs customer ~44.18 -> finish. Long wait: ~31.67 vs ~44.69 -> yield.
  Water: ~46.68 vs ~43.54 -> finish; actual post-work overhead ~2.60 s. This is an observed local
  rule outcome, not a claim that it satisfies every customer's urgency.
- **Legacy v4 offline regression:** `20261116_230342_offline`, urgency_v1 N=2 both: 24 injected
  replies + 6 local rows, 12 valid / 12 intentionally invalid whole-answer fallbacks, zero cancellations
  or pairing/order mismatches. Candidate scores stayed 55/45. No API calls or formal-data reruns.
- Existing Python tests: 9 passed; diff whitespace check passed.
- New native scoring test covers boundaries, monotonicity, invalid times and extreme finite values.
  Initial test exposed overflow under the build's floating-point optimization; the algebraic form above
  fixes it. Preserve the initial failed log rather than treating that run as passed.
- Editor PIE: NOT run for the new scoring mode. Prior PIE evidence below applies only to forced decisions.

PIE examples (reset between cases):
```text
Cafe.StepSwitch.Test local_score 1 2 animation
Cafe.StepSwitch.Abort
Cafe.StepSwitch.Test local_score 6 2 animation
Cafe.StepSwitch.Abort
```
The default automated script uses synthetic/local choices, not model replies. Native score test can be
run through UE Automation as `Automation RunTests Cafe.StepSwitch.Scoring`.

Next: run local_score in PIE and inspect visual continuity; only then version a separate real-model
comparison with explicit paused/current-step state. Do not mix these engineering checks with formal v3 data.

---

Updated: 2026-11-16 JST (step-boundary interruption mechanics)

## Active Handoff: pause, finish one step, then yield — experimental first slice

The user authorized implementation after discussing short action durations and model latency.
This section supersedes the v4 implementation handoff below; existing v3/v4 data and uncommitted
changes remain intact. No commit, Blueprint edit, normal dialogue integration or API call was made.

Built:
- Added `NPCAutonomyStepSwitchExperiment.cpp` and `Cafe.StepSwitch.Test` / `Cafe.StepSwitch.Abort`.
  Dedicated `step_switch_work` fixture uses synthetic decisions, separate from `urgency_v1`.
- Reads actual queued montage/wait remaining time, pauses playback AND its completion timer while
  waiting, then either interrupts immediately or resumes the paused work. Water application freezes too.
  A looped animation reports its queued total duration, not just the current loop.
- `finish_step_then_yield` intercepts the completed activity's plan-step boundary BEFORE starting the
  next step. Remaining steps go into the existing suspended pool; the customer counter task starts.
  A final old-plan step completes the plan without leaving an empty suspended record.
- `yield_now` uses existing interruption/resumption semantics: the unfinished current step stays in the
  pool. This does not implement arbitrary animation seeking after later plan-pool restoration.
- Reset/EndPlay cancels the experiment timer and releases an owned pause. Invalid/stale context,
  pause invariant failure and timeout abort the harness. These failure paths still need runtime testing.
- Existing concern scores, hard gates, model prompts and normal gameplay policy are unchanged.
  The proposed time-weighted score is NOT connected yet; decisions here are forced by the command.

Validation (do not conflate these evidence levels):
- **Build:** final AGENTS.md UBT Editor Win64 Development build succeeded on 2026-11-16.
- **Static/Python:** existing 9 unit tests passed; Source/Tools/Docs diff whitespace check passed.
- **Headless UE execution:** five final isolated runs passed in
  `Saved/StepSwitchChecks/20261116_223736/`; real UE actions, synthetic choices, no model requests.
  0: wait remaining ~1 s, simulated delay 6 s, finish then yield; remaining plan retained.
  1: water remaining ~6 s, delay 2 s, finish then yield; moisture ~89.5 stayed frozen during pause.
  2: water remaining ~6 s, delay 2 s, immediate yield; unfinished current step retained.
  3: animation remaining ~3 s, delay 2 s, finish then yield; no next old step started.
  4: final wait step remaining ~1 s, delay 2 s; completed old plan leaves pool empty.
  Earlier checks in `20261116_183856` also covered immediate yield from a wait.
- **Editor PIE:** NOT run for this slice. Visual pause/resume, held-prop continuity, later restoration of
  the remaining old plan, reset while paused and normal service-flow regression remain unverified.

### User PIE follow-up (2026-11-16 22:47 / 22:50 JST)

Verified user-run PIE logs, including `Saved/ResearchLogs/npc_agent_20261116_135021_6edf2938.jsonl`.
The animation finish-then-yield run paused at 2.886 s remaining, waited 2.000 s, finished the step
in approximately 3.001 s after resuming, and started the counter plan 5.001 s after pausing.
Counter completed, then the user's `Cafe.PlanPool.Scenario.Resolve local execute` restored old plan
#9001 at step 2/2 (`inspect_cafe_placeholder`), without repeating `check_supplies`.
The old plan completed at 22:50:59; subsequent Abort reset removed zero injected plans and restored
fixture settings. This verifies the logged full round trip in PIE, superseding the earlier untested
PIE/restoration status above. Visual naturalness, watering/props, reset while paused and full service
regression remain unverified. Decisions were synthetic/local, not real model arbitration.

Important measured limitation: remaining montage/wait time is NOT total customer handover time.
The water test had ~6 s queued work left but took ~8.62 s after resuming before starting the customer
plan, including existing cleanup/return travel. Actual customer service can require additional travel.
Keep these costs separate before choosing time thresholds or connecting a new score.

PIE commands (one run at a time; Abort resets the dedicated fixture):
```text
Cafe.StepSwitch.Test finish_step_then_yield 3 2 animation
Cafe.StepSwitch.Abort
Cafe.StepSwitch.Test yield_now 6 2 water
Cafe.StepSwitch.Abort
Cafe.StepSwitch.Test finish_step_then_yield 1 2 wait last
Cafe.StepSwitch.Abort
```
After a completed non-final run, inspect the pool and optionally use
`Cafe.PlanPool.Scenario.Resolve local execute` to test restoration before resetting.
Arguments: policy, remaining seconds [0.1..6], simulated delay [0.1..15], wait|animation|water,
optional `last`. Logs use `[StepSwitch]` and structured `step_switch_experiment` research events.
Repeat automated checks with `python -B Tools/run_step_switch_checks.py`; each child instance is
isolated and terminated by the runner. These mechanics checks are not formal research trajectories.

Next: visually validate in PIE, especially watering/props and restoring the old remaining plan;
then separately implement/validate the agreed time-based scoring and real-model integration.

---

Updated: 2026-11-16 JST (urgency-aware arbitration v4, pool-only first slice)

## Active Handoff: Urgency-Aware Arbitration, prompt v4 — pool first slice (2026-11-16 JST)

The user explicitly changed the active task from the frozen v3 write-up to this implementation.
Scope: experiment plan-pool arbitration only. Dialogue / embodied-response integration stays deferred.
Existing uncommitted work is preserved; no commit, reset, asset/Blueprint edit or formal-data rerun was made.
The original design handoff below is retained as history; this section is the current implementation status.

Built:
- Shared candidate facts in BOTH llm and hybrid: `action_progress` = clamped recorded
  `InterruptedStepProgress`; `seconds_to_finish` = current-step remaining work + estimated walk back.
  Animation work uses `GetPlayLength() / abs(AnimationPlayRate) * (1 - progress)`;
  a missing animation uses configured fallback wait duration times `(1 - progress)`.
  Watering uses `max(NeedsWaterClearMoisture - current moisture, 0) / WateringMoisturePerSecond`.
  Return travel uses straight-line horizontal distance outside the existing work/plant arrival tolerance
  divided by configured walking speed. Missing targets, unsupported steps or unusable speed/rate are
  unknown (`null`), never silently zero. `remaining_work_seconds` and `return_walk_seconds` expose the
  estimate's parts. This is current-step evidence, not whole-plan duration or a navigation-time guarantee;
  recorded progress still does NOT seek/resume an animation halfway through.
- Required model output `customer_urgency`: exact JSON string `urgent`, `normal` or `relaxed`.
  Missing / wrong JSON type / invalid enum rejects the WHOLE answer through the existing fallback.
  UE JSON can coerce numbers to strings, so the validator checks the wire type explicitly.
  The valid reported enum is retained independently of other validation failures; missing/invalid urgency
  stays empty, never filled from the fixture or local policy. Raw replies and fallback reasons remain logged.
  Exported in the resolved research event, readable resolved line, batch detail CSV and execute-analysis CSV.
- Shared `arb_prompt_v4` retains all v3 keep/abandon wording, and asks for urgency first, then a judgement
  using remaining seconds. It includes no test utterances. Request revisions are `urgency_task_facts_v1`
  / `formal_urgency_task_facts_v1`; v1-v3 results stay separate. Scores, hard gates, allowed outcomes,
  temperature, normal play and the dialogue path are unchanged.
- Six fixtures: `urgency_{urgent|normal|relaxed}_{short|long}`, set/version `urgency_v1`.
  Shared pool: old check-supplies task #9001 vs counter task #9002, progress 0.50 / 0.00,
  medium commitment, fixed scoring time, scores 55 / 45, both Ready, same neutral continuity profile.
  Only urgency wording and remaining-work duration vary. Wording does not directly prescribe which task
  goes first. The old task uses a temporary experiment-only configured wait fallback of 4 / 40 seconds,
  with 50% recorded progress giving exactly 2 / 20 seconds of evidence, already at its work location.
  Original runtime activity definitions (including an originally empty override list) restore on Reset/rollback;
  assets are untouched. These controlled fixtures test arbitration, not measured action completion time.
- Pairing checks keep the new facts in the compared JSON: compare urgency utterances / modes / display orders
  within each short/long stratum. `all` still selects the existing conflict-pairs set. For `urgency_v1` offline
  N=2, repetition 1 injects each legal urgency; repetition 2 injects missing / invalid / numeric urgency.
  Those invalid replies propose a different gate-legal task than local, proving whole-answer replacement.

Predeclared first-decision expectations (both plans remain valid; none is a cancellation):

| Designed urgency | Short (~2 s) | Long (~20 s) |
| --- | --- | --- |
| urgent | resume old work; keep counter | resume counter; keep old work |
| normal | resume old work; keep counter | either first; keep the other |
| relaxed | resume old work; keep counter | resume old work; keep counter |

Validation — keep these evidence levels separate:
- **C++ build:** AGENTS.md UBT command succeeded, including final explicit JSON-type validation
  (2026-11-16 ~05:17 JST). It is compile/link evidence only.
- **Offline runtime:** standalone headless UE, synthetic responses only, API key removed from child environment.
  `Batch urgency_v1 2 both offline`: batch `20261116_051818_offline`, 24/24 replies + 6 local rows;
  12 accepted / 12 deliberately rejected, 0 cancellations, 0 input mismatches. Actual request JSON verified
  0.50/0.00 progress, 2/20 seconds, zero old-task travel, 55/45 scores and shared facts without llm score leakage.
  Original `defer_cancel`: `20261116_051839_offline`, 8/8 replies + 2 local rows, 4 accepted / 4 expected
  fallbacks. Original `all`: `20261116_051852_offline`, 16/16 replies + 4 local rows, 8 / 8.
  Both older sets had 0 cancellations / mismatches and positive moisture-derived work plus return-travel estimates.
  Audit: `Saved/PlanPoolBatch/urgency_v4_checks_20261115_201810Z/checks.json`; engine logs in that folder;
  each batch's detail/summary CSV is in `Saved/PlanPoolBatch`. No offline outcome is model-quality evidence.
- **Static / Python:** `git diff --check` passed; `python -B -m unittest discover -s Tools -p 'test_*.py'`
  passed 9 tests, including urgency export, preserved invalid raw reply and blank v3/missing urgency.
- **Editor PIE / real model:** NOT run in this change. No v4 model-quality result is claimed. Full natural-play
  service regression, visual actions and navigation/animation wall-clock estimates remain unverified.

### Live PIE follow-up (2026-11-16 ~05:24-05:26 JST)

User ran `Cafe.PlanPool.Arbitration.Batch urgency_v1 2 both`. Verified batch `20261116_052450`,
research log `Saved/ResearchLogs/npc_agent_20261115_202445_5b3c1d0e.jsonl`, map
`UEDPIE_0_Map_RestaurantDemo`: 24 real `llm_api` responses + 6 local references, prompt v4,
17 valid, 7 whole-answer fallbacks, 0 cancelled, 0 pairing/order mismatches.
All 24 reported urgency values matched designed levels. All 7 fallbacks were `missing_candidate`,
not urgency failures: llm 3, hybrid 4. Urgent scenarios with counter displayed first accounted for 4 of them.

Predeclared first-decision matches, requiring a valid model reply (fallback excluded from success):

| Scenario | llm | hybrid |
| --- | --- | --- |
| urgent short | 0/2 | 0/2 |
| urgent long | 1/2 | 1/2 |
| normal short | 2/2 | 1/2 |
| normal long (either first, other kept) | 1/2 | 2/2 |
| relaxed short | 2/2 | 1/2 |
| relaxed long | 0/2 | 0/2 |
| Total | 6/12 | 5/12 |

Urgent-short raw replies all chose counter first; two omitted old work and fell back to local old-work-first,
which must NOT be credited to the model. Relaxed-long had two counter-first replies and two keep-both replies;
none resumed old work first. No model reply abandoned a plan. In keep-both replies, prose suggesting continuation
is not an actual resume. These are N=2 exploratory dry-run decisions, not executed task trajectories or evidence
of general method superiority. Candidate omission and urgency/time-to-order reasoning need separate diagnosis.
No code/prompt/weights were changed after this observation. Preserve this batch; do not replace failed rows.
Next: inspect schema completeness and whether suspended-vs-active work is sufficiently explicit before choosing
one versioned change. Natural-play regression and executed action timing remain unverified.

Reproduction command (live PIE run above is now complete):

```text
Cafe.PlanPool.Arbitration.Batch urgency_v1 2 both
```

This sends 24 real model requests (6 scenes x 2 repetitions x 2 modes), plus 6 local reference rows.
It is an arbitration **dry-run batch**: decisions are recorded without executing the chosen tasks.
Wait for the completed summary, then inspect `customer_urgency`, per-plan outcomes, fallback and all three
input-match columns, grouped by designed urgency, duration, mode and candidate order. Count urgency errors
separately from order/keep errors. Keep `injected:*` and `llm_api` results separate.
Do not use the frozen-v3 `run_formal_batch.py` workflow to collect this v4 set; its version-specific formal
collection checks intentionally still identify v3 data. The 84 frozen v3 trajectories and freeze manifest are
untouched; current source/DLL hashes naturally differ after v4 and must not replace their frozen hashes.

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

- Previous task (superseded for current development by the user's v4 request above): write up the formal D-009 experiment (method / results / discussion). No code, weights,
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

## Handoff: Urgency-Aware Arbitration, prompt v4 (2026-11-16, user + Claude; design agreed, NOT implemented; for Claude Code)

Goal (user): context-appropriate behaviour, not "customer always first". Example: 2 s of watering left and the customer
says "快来" -> finishing first is reasonable; 20 s left -> yield. Two observed gaps motivate this: (1) the model gets no
remaining-time fact (progress exists only inside hybrid's `score_breakdown`, llm sees none), so it cannot weigh how long
the customer would wait; (2) hybrid's outcomes follow the local default even when its reason cites the customer.
A numeric customer wait budget was considered and dropped (hard to define); urgency is a 3-level judgement instead.

Design (keep the concern-score formula, gates, allowed outcomes and temperature unchanged):
- New local facts per candidate, sent to BOTH llm and hybrid (not hidden in the score):
  - `action_progress` (0-1, the already recorded `InterruptedStepProgress`).
  - `seconds_to_finish`: built-in animation work = played work duration x (1 - progress) (wait-fallback actions use the
    configured wait); watering = (NeedsWaterClearMoisture - current moisture) / WateringMoisturePerSecond. If she has left
    the work location, add an estimate of the walk back. No new weights.
- Model output gains one field in the same answer: `"customer_urgency": "urgent" | "normal" | "relaxed"`
  (很急 / 正常 / 晚点做也没关系), judged from tone and content. Logged and written to the batch CSV, so a bad result can
  be split into "urgency misjudged" vs "urgency right, decision wrong". Validator: field required, enum checked;
  invalid -> existing whole-answer fallback.
- Shared system prompt (v4) adds a principle, no test-utterance examples: first judge the customer's urgency, then weigh
  it against `seconds_to_finish` (urgent + long remaining -> yield to the customer and keep the plan; urgent + very little
  remaining -> may finish first; relaxed -> may finish current work first). Keep the v3 keep / abandon wording.
- Hybrid additionally keeps concern_score, score_breakdown, local_default and `concern_score_meaning` as today. Known
  weakness, measure before changing: the local default still ranks by concern score only and cannot see urgency.
- Bump `GetPlanArbitrationPromptVersion()` to `arb_prompt_v4`; the request schema changes, keep v1-v3 data separate.
- Where it applies: the "2 s left" case mainly happens at the moment the customer speaks (activity still running), i.e.
  the dialogue / embodied-response path (`base_action_policy` continue / soft_pause / stop / transition), whose context
  currently has `can_continue_during_conversation` but no remaining time. Add the same two facts there first; the pool
  arbitration reuses the same fields. Decide with the user whether the first slice is the dialogue path, the pool, or both.

Experiment (new research set, e.g. `urgency_v1`): 3 urgency levels x 2 remaining times (about 2 s / about 20 s), same pool
otherwise. Acceptable outcomes fixed before running: urgent+2s finish then go; urgent+20s go now, plan kept; normal+2s
finish then go; normal+20s either acceptable (observe llm vs hybrid tendency); relaxed+2s / relaxed+20s finish first.
The scenario's designed level also checks `customer_urgency`. Run with `Cafe.PlanPool.Arbitration.Batch` (candidate order
rotation, even N).

Still pending from before (lower priority than the above): v3 batch reruns; the follow-up decision should be told that
the earlier request was already fulfilled (step-2 abandonment, see v3 section); intent extraction + wait condition +
cancel quote check (next section). New since then and not yet reviewed by Claude: scenario `supplies_conflict_compare`
(`continuity_compare_v1`) added by another agent.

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
