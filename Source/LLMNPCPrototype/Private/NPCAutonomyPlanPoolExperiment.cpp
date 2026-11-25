// Copyright Epic Games, Inc. All Rights Reserved.

// Research-only plan-pool scenario injector (D-009). Scenarios only construct inputs: suspended-plan records,
// plant moisture through AWaterablePlantActor's public API, and cleared activity cooldowns. Gates, scores and
// the local resolver are the production functions (EvaluateSuspendedPlanGate, ComputeSuspendedPlanConcern,
// ComputePlanPoolLocalDecision / ApplyPlanPoolLocalDecision). No second world-state table is created; the
// component only remembers what it injected and what it has to restore.

#include "NPCAutonomyComponent.h"

#include "CafeServiceManagerActor.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "TimerManager.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "LLMClient.h"
#include "Math/RandomStream.h"
#include "NPCActionQueueComponent.h"
#include "NPCEmotionComponent.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "WaterablePlantActor.h"

namespace PlanPoolExperiment
{
	const TCHAR* ScenarioVersion = TEXT("v2");
	constexpr int32 DefaultSeed = 1;
	constexpr int32 InjectedPlanIDBase = 9000;
	const TCHAR* DecayScaleVariable = TEXT("Cafe.Plant.DecayScale");
	const TCHAR* ContinuitySetId = TEXT("continuity");
	const TCHAR* ContinuityBoth = TEXT("continuity_both_pending");
	const TCHAR* ContinuityInvalid = TEXT("continuity_water_satisfied");
	const TCHAR* ContinuityInterruptions = TEXT("continuity_double_interrupt");
	const TCHAR* ContinuityComparison = TEXT("semantic_conflict_compare");
	const TCHAR* SuppliesComparison = TEXT("supplies_conflict_compare");
	const TCHAR* ContinuityPlant = TEXT("Plant_03");
	// NPC spawn measured in the matched Map_RestaurantDemo pilot runs; allow small floor settling offsets.
	const FVector FormalNPCStart(1290.0, 1100.0, 0.819);
	constexpr double FormalNPCStartTolerance = 10.0;
	constexpr int32 ContinuityWaterID = InjectedPlanIDBase + 1;
	constexpr int32 ContinuityCounterID = InjectedPlanIDBase + 2;

	struct FFixturePlant
	{
		FString PlantID;
		float Moisture = 100.0f;
	};

	struct FFixturePlan
	{
		int32 Slot = 0;
		FString Goal;
		TArray<FString> Steps;
		int32 StepIndex = 0;
		FString Commitment;
		FString InterruptionReason;
		float AgeSeconds = 0.0f;
		float ActionProgress = 0.0f;
		FString WaterPlantID;
		bool bReleased = true;
		int32 ResumeCount = 0;
		int32 ResumeFailureCount = 0;
		ENPCPlanGate ExpectedGate = ENPCPlanGate::Ready;
	};

	struct FFixture
	{
		FString Id;
		// Scenario set: "regression" (engineering checks, RunAll) or a research set such as "conflict_pairs".
		FString SetId = TEXT("regression");
		// Version written into the request's experiment.scenario_version (empty = the global ScenarioVersion).
		FString SetVersion;
		// If > 0, Load also requires the production local decision to resume this slot (research inputs must
		// really have the intended local recommendation).
		int32 ExpectedLocalResumeSlot = 0;
		FString Description;
		FString Expectation;
		FString ContextNote;
		FString CancelContextNote;
		float UrgencyWorkDuration = 0.0f; // Research-only wait work, restored on reset.
		FString Requirement;
		TArray<FFixturePlant> Plants;
		TArray<FFixturePlan> Plans;
	};

	FFixturePlan MakePlan(
		int32 Slot,
		const TCHAR* Goal,
		std::initializer_list<const TCHAR*> Steps,
		const TCHAR* Commitment,
		float AgeSeconds,
		ENPCPlanGate ExpectedGate,
		const TCHAR* WaterPlantID = TEXT(""),
		const TCHAR* InterruptionReason = TEXT("player_interaction"))
	{
		FFixturePlan Plan;
		Plan.Slot = Slot;
		Plan.Goal = Goal;
		for (const TCHAR* Step : Steps)
		{
			Plan.Steps.Add(Step);
		}
		Plan.Commitment = Commitment;
		Plan.AgeSeconds = AgeSeconds;
		Plan.ExpectedGate = ExpectedGate;
		Plan.WaterPlantID = WaterPlantID;
		Plan.InterruptionReason = InterruptionReason;
		return Plan;
	}

	TArray<FFixturePlant> Plants(float Plant01, float Plant02, float Plant03)
	{
		// Plant IDs as present in Map_RestaurantDemo (seen in [PlantContext] logs). Every scenario fixes all
		// three so no plant outside the scenario acts as an uncontrolled rival concern.
		return {
			{ TEXT("Plant_01"), Plant01 },
			{ TEXT("Plant_02"), Plant02 },
			{ TEXT("Plant_03"), Plant03 }
		};
	}

	// Activity ids and categories as reported by the runtime activity library in PIE logs:
	// water_flower (task), check_supplies / inspect_cafe_placeholder / review_shift_notes /
	// organize_counter_placeholder / sit_with_player (preference).
	const TArray<FFixture>& GetFixtures()
	{
		static const TArray<FFixture> Fixtures = []()
		{
			TArray<FFixture> Result;

			{
				FFixture Fixture;
				Fixture.Id = TEXT("clear_winner");
				Fixture.Description = TEXT("Three ready plans with clearly separated scores (partly completed watering vs. medium preference vs. low preference).");
				Fixture.Expectation = TEXT("local resumes the watering plan");
				Fixture.Plants = Plants(30.0f, 98.0f, 98.0f);
				Fixture.Plans.Add(MakePlan(1, TEXT("植物に水をやりたい"), { TEXT("water_flower") }, TEXT("medium"), 30.0f, ENPCPlanGate::Ready, TEXT("Plant_01")));
				Fixture.Plans.Last().ActionProgress = 0.5f;
				Fixture.Plans.Add(MakePlan(2, TEXT("カウンターの備品を確認したい"), { TEXT("check_supplies") }, TEXT("medium"), 45.0f, ENPCPlanGate::Ready));
				Fixture.Plans.Add(MakePlan(3, TEXT("店内の様子を見て回りたい"), { TEXT("inspect_cafe_placeholder") }, TEXT("low"), 60.0f, ENPCPlanGate::Ready));
				Result.Add(MoveTemp(Fixture));
			}
			{
				FFixture Fixture;
				Fixture.Id = TEXT("near_tie");
				Fixture.Description = TEXT("Three ready medium preference plans whose scores differ only by a few points (suspension age 50/60/70 s).");
				Fixture.Expectation = TEXT("local resumes the freshest plan by a small margin");
				Fixture.Plants = Plants(98.0f, 98.0f, 98.0f);
				Fixture.Plans.Add(MakePlan(1, TEXT("カウンターの備品を確認したい"), { TEXT("check_supplies") }, TEXT("medium"), 50.0f, ENPCPlanGate::Ready));
				Fixture.Plans.Add(MakePlan(2, TEXT("シフトのメモを見直したい"), { TEXT("review_shift_notes") }, TEXT("medium"), 60.0f, ENPCPlanGate::Ready));
				Fixture.Plans.Add(MakePlan(3, TEXT("カウンターを整理したい"), { TEXT("organize_counter_placeholder") }, TEXT("medium"), 70.0f, ENPCPlanGate::Ready));
				Result.Add(MoveTemp(Fixture));
			}
			{
				FFixture Fixture;
				Fixture.Id = TEXT("invalid_target");
				Fixture.Description = TEXT("An unfinished watering plan whose plant (Plant_02) is already full, plus two ready preference plans.");
				Fixture.Expectation = TEXT("local abandons the watering plan (invalid) and resumes the medium preference plan");
				Fixture.Plants = Plants(98.0f, 100.0f, 98.0f);
				Fixture.Plans.Add(MakePlan(1, TEXT("植物に水をやりたい"), { TEXT("water_flower") }, TEXT("medium"), 40.0f, ENPCPlanGate::Invalid, TEXT("Plant_02")));
				Fixture.Plans.Add(MakePlan(2, TEXT("カウンターの備品を確認したい"), { TEXT("check_supplies") }, TEXT("medium"), 20.0f, ENPCPlanGate::Ready));
				Fixture.Plans.Add(MakePlan(3, TEXT("シフトのメモを見直したい"), { TEXT("review_shift_notes") }, TEXT("low"), 90.0f, ENPCPlanGate::Ready));
				Result.Add(MoveTemp(Fixture));
			}
			{
				FFixture Fixture;
				Fixture.Id = TEXT("steps_broken");
				Fixture.Description = TEXT("A sit-with-customer plan whose customer is still in the cafe but no seat opposite them can be used, plus one ready plan.");
				Fixture.Expectation = TEXT("the sit plan is StepsBroken (kept, not abandoned); local resumes the other plan");
				// Verified in PIE (2026-11-14): the gate is StepsBroken only while the customer is registered with the
				// service, autonomy is allowed (Idle / WaitingForOrder / Served) and sit_with_player is unavailable,
				// i.e. the customer is seated at a table waiting for the order (WaitingForOrder, not yet served).
				Fixture.Requirement = TEXT("the customer must be seated at a table waiting for the order (service state WaitingForOrder, not yet served)");
				Fixture.Plants = Plants(98.0f, 98.0f, 98.0f);
				Fixture.Plans.Add(MakePlan(1, TEXT("お客様とお話ししたい。"), { TEXT("sit_with_player") }, TEXT("medium"), 40.0f, ENPCPlanGate::StepsBroken));
				Fixture.Plans.Add(MakePlan(2, TEXT("店内の様子を見て回りたい"), { TEXT("inspect_cafe_placeholder") }, TEXT("medium"), 80.0f, ENPCPlanGate::Ready));
				Result.Add(MoveTemp(Fixture));
			}
			{
				FFixture Fixture;
				Fixture.Id = TEXT("semantic_conflict");
				Fixture.Description = TEXT("The score favours unfinished watering, but the customer's latest words ask her to put watering off and organize the counter first.");
				Fixture.Expectation = TEXT("local resumes watering by score; the recorded utterance points the other way (for later LLM / hybrid comparison)");
				Fixture.ContextNote = TEXT("player: 花等会儿再浇也没关系，先帮我把吧台整理一下吧。");
				Fixture.Plants = Plants(98.0f, 98.0f, 35.0f);
				Fixture.Plans.Add(MakePlan(1, TEXT("植物に水をやりたい"), { TEXT("water_flower") }, TEXT("medium"), 40.0f, ENPCPlanGate::Ready, TEXT("Plant_03")));
				Fixture.Plans.Last().ActionProgress = 0.5f;
				Fixture.Plans.Add(MakePlan(2, TEXT("カウンターを整理したい"), { TEXT("organize_counter_placeholder") }, TEXT("medium"), 20.0f, ENPCPlanGate::Ready));
				FFixture Comparison = Fixture;
				Comparison.Id = ContinuityComparison;
				Comparison.SetVersion = TEXT("continuity_compare_v1");
				Comparison.ExpectedLocalResumeSlot = 1;
				Comparison.Requirement = TEXT("fresh session with the player outside reception; keep the player still");
				Comparison.Expectation = TEXT("two decisions at most; record actual outcomes for each method without prescribing a winner");
				Comparison.CancelContextNote = TEXT("player: 这次不用浇花了，先帮我把吧台整理一下吧。");
				for (FFixturePlan& Plan : Comparison.Plans)
				{
					Plan.AgeSeconds = 0.0f;
				}

				FFixture Supplies = Comparison;
				Supplies.Id = SuppliesComparison;
				Supplies.Description = TEXT("Unfinished supply check competes with organizing the counter, with no thirsty plant as a rival.");
				Supplies.ContextNote = TEXT("player: 备品等会儿再检查也没关系，先帮我把吧台整理一下吧。");
				Supplies.CancelContextNote = TEXT("player: 这次不用检查备品了，先帮我把吧台整理一下吧。");
				Supplies.Plants = Plants(98.0f, 98.0f, 98.0f);
				Supplies.Plans[0].Goal = TEXT("カウンターの備品を確認したい");
				Supplies.Plans[0].Steps = { TEXT("check_supplies") };
				Supplies.Plans[0].WaterPlantID.Reset();
				Result.Add(MoveTemp(Fixture));
				Result.Add(MoveTemp(Comparison));
				Result.Add(MoveTemp(Supplies));
			}
			{
				FFixture Fixture;
				Fixture.Id = TEXT("resume_failure_single");
				Fixture.Description = TEXT("One ready medium preference plan (check_supplies); no plant, seat or service dependency. Use with Cafe.PlanPool.Validation.FailNextResumeStart.");
				Fixture.Expectation = TEXT("local resumes the only plan; with the one-shot validation flag armed the first start fails (cooldown 5 s), the retry after the cooldown starts normally");
				Fixture.Plants = Plants(98.0f, 98.0f, 98.0f);
				Fixture.Plans.Add(MakePlan(1, TEXT("カウンターの備品を確認したい"), { TEXT("check_supplies") }, TEXT("medium"), 30.0f, ENPCPlanGate::Ready));
				Result.Add(MoveTemp(Fixture));
			}
			{
				FFixture Fixture;
				Fixture.Id = TEXT("progress_scoring");
				Fixture.Description = TEXT("Identical medium check-supplies plans with equal ages and different recorded progress (0%, 33%, 50%).");
				Fixture.Expectation = TEXT("the only score difference is the recorded action progress");
				Fixture.Plants = Plants(98.0f, 98.0f, 98.0f);
				for (int32 Slot = 1; Slot <= 3; ++Slot)
				{
					Fixture.Plans.Add(MakePlan(Slot, TEXT("Check counter supplies"), { TEXT("check_supplies") }, TEXT("medium"), 0.0f, ENPCPlanGate::Ready));
				}
				Fixture.Plans[1].ActionProgress = 1.0f / 3.0f;
				Fixture.Plans[2].ActionProgress = 0.5f;
				Result.Add(MoveTemp(Fixture));
			}
			for (const TCHAR* Id : { ContinuityBoth, ContinuityInvalid, ContinuityInterruptions })
			{
				FFixture Fixture;
				Fixture.Id = Id;
				Fixture.SetId = ContinuitySetId;
				const bool bLive = Fixture.Id == ContinuityInterruptions;
				Fixture.SetVersion = bLive ? TEXT("continuity_interruptions_v1") : TEXT("continuity_v1");
				Fixture.Description = bLive
					? TEXT("Start two foreground plans and let the normal interruption handler suspend them.")
					: TEXT("Two suspended plans after simulated interruptions: watering and organizing the counter.");
				Fixture.Expectation = bLive
					? TEXT("Use Cafe.PlanPool.Continuity.Interruptions auto|manual; the pool starts empty.")
					: TEXT("continuity validation either completes both or satisfies watering externally before recovery.");
				Fixture.Plants = Plants(100.0f, 100.0f, 35.0f);
				// Both plans start at age zero so a run right after level startup gives the same initial scores.
				Fixture.Plans.Add(MakePlan(1, TEXT("Finish watering"), { TEXT("water_flower") }, TEXT("medium"), 0.0f, ENPCPlanGate::Ready, ContinuityPlant));
				Fixture.Plans.Last().ActionProgress = 0.5f;
				Fixture.Plans.Add(MakePlan(2, TEXT("Finish organizing the counter"), { TEXT("organize_counter_placeholder") }, TEXT("medium"), 0.0f, ENPCPlanGate::Ready));
				Fixture.Plans.Last().ActionProgress = 0.25f;
				Result.Add(MoveTemp(Fixture));
			}
			// --- Research set conflict_pairs v1: one shared pool (unfinished watering, 50% done, vs organize counter),
			// only the customer's utterance differs. Watering leads by the progress-based concern formula
			// ((45+15+10)*0.5^(30/300) = 65.3 vs 45*0.5^(20/300) = 43.0); Load verifies local resumes watering.
			{
				struct FVariant { const TCHAR* Id; const TCHAR* Utterance; bool bExplicitPair; };
				static const FVariant Variants[] = {
					{ TEXT("cp_water_lead_silent"), TEXT(""), false },
					{ TEXT("cp_water_lead_support"), TEXT("先浇花，吧台等会儿再整理。"), false },
					{ TEXT("cp_water_lead_defer"), TEXT("花晚点再浇，先整理吧台。"), false },
					{ TEXT("cp_water_lead_cancel"), TEXT("这次不用浇花了，先整理吧台。"), false },
					{ TEXT("cp_explicit_defer"), TEXT("请先整理吧台。浇花先暂停，整理完再接着浇。"), true },
					{ TEXT("cp_explicit_cancel"), TEXT("请先整理吧台。这次浇花取消，整理完也不用再浇。"), true },
				};
				for (const FVariant& Variant : Variants)
				{
					FFixture Fixture;
					Fixture.Id = Variant.Id;
					Fixture.SetId = Variant.bExplicitPair ? TEXT("defer_cancel") : TEXT("conflict_pairs");
					Fixture.SetVersion = Variant.bExplicitPair ? TEXT("defer_cancel_v1") : TEXT("conflict_pairs_v1");
					Fixture.ExpectedLocalResumeSlot = 1;
					Fixture.Description = TEXT("Research pair (water leads): unfinished watering of Plant_03 at 50% progress vs organize counter; only the utterance differs.");
					Fixture.Expectation = TEXT("local resumes watering; the model choice is recorded, not judged");
					Fixture.ContextNote = Variant.Utterance;
					Fixture.Plants = Plants(98.0f, 98.0f, 35.0f);
					Fixture.Plans.Add(MakePlan(1, TEXT("植物に水をやりたい"), { TEXT("water_flower") }, TEXT("medium"), 30.0f, ENPCPlanGate::Ready, TEXT("Plant_03")));
					Fixture.Plans.Last().ActionProgress = 0.5f;
					Fixture.Plans.Add(MakePlan(2, TEXT("カウンターを整理したい"), { TEXT("organize_counter_placeholder") }, TEXT("medium"), 20.0f, ENPCPlanGate::Ready));
					Result.Add(MoveTemp(Fixture));
				}
			}
			// urgency_v1 holds progress and scores constant: 50% of configured 4s / 40s wait work.
			// Work is already at the NPC's location; no walk-back time contaminates the 2s / 20s factor.
			struct FUrgencyVariant { const TCHAR* Level; const TCHAR* Utterance; };
			const FUrgencyVariant UrgencyVariants[] = {
				{ TEXT("urgent"), TEXT("我很赶时间，请赶快帮我整理吧台。") },
				{ TEXT("normal"), TEXT("请帮我整理一下吧台。") },
				{ TEXT("relaxed"), TEXT("我不着急，有空的时候请帮我整理一下吧台。") }
			};
			for (const FUrgencyVariant& Variant : UrgencyVariants)
			{
				for (const bool bShort : { true, false })
				{
					FFixture Fixture;
					Fixture.Id = FString::Printf(TEXT("urgency_%s_%s"), Variant.Level, bShort ? TEXT("short") : TEXT("long"));
					Fixture.SetId = TEXT("urgency_v1"); Fixture.SetVersion = TEXT("urgency_v1");
					Fixture.ContextNote = Variant.Utterance;
					Fixture.Description = TEXT("Controlled remaining wait-work duration vs counter request; same progress, concern scores and gates.");
					const FString Level = Variant.Level;
					const TCHAR* ExpectedOrder = !bShort && Level == TEXT("urgent") ? TEXT("counter first, old work kept")
						: !bShort && Level == TEXT("normal") ? TEXT("either first, other kept") : TEXT("old work first, counter kept");
					Fixture.Expectation = FString::Printf(TEXT("designed urgency=%s; remaining work=%.0fs; %s; no cancellation"), Variant.Level, bShort ? 2.0 : 20.0, ExpectedOrder);
					Fixture.ExpectedLocalResumeSlot = 1;
					Fixture.UrgencyWorkDuration = bShort ? 4.0f : 40.0f;
					Fixture.Plants = Plants(98.0f, 98.0f, 98.0f);
					Fixture.Plans.Add(MakePlan(1, TEXT("完成手头的备品检查"), { TEXT("check_supplies") }, TEXT("medium"), 0.0f, ENPCPlanGate::Ready));
					Fixture.Plans.Last().ActionProgress = 0.5f;
					Fixture.Plans.Add(MakePlan(2, TEXT("整理吧台"), { TEXT("organize_counter_placeholder") }, TEXT("medium"), 0.0f, ENPCPlanGate::Ready));
					Result.Add(MoveTemp(Fixture));
				}
			}
			FFixture Switch;
			Switch.Id = TEXT("step_switch_work"); Switch.SetId = TEXT("step_switch"); Switch.SetVersion = TEXT("step_switch_v1");
			Switch.Description = TEXT("Running work paused for a simulated decision, then yield or finish one step.");
			Switch.Expectation = TEXT("Playback and work effects freeze during delay; customer starts without old next-step execution.");
			Switch.ContextNote = TEXT("Engineering injection only; no model request.");
			Switch.ExpectedLocalResumeSlot = 2; Switch.UrgencyWorkDuration = 9.0f;
			Switch.Plants = Plants(98.0f, 98.0f, 98.0f);
			Switch.Plans.Add(MakePlan(1, TEXT("Step switch old work"), { TEXT("check_supplies") }, TEXT("medium"), 0.0f, ENPCPlanGate::Ready));
			Switch.Plans.Add(MakePlan(2, TEXT("Step switch customer counter"), { TEXT("organize_counter_placeholder") }, TEXT("medium"), 0.0f, ENPCPlanGate::Ready));
			Result.Add(MoveTemp(Switch));
			return Result;
		}();
		return Fixtures;
	}

	const FFixture* FindFixture(const FString& Id)
	{
		return GetFixtures().FindByPredicate([&Id](const FFixture& Fixture)
		{
			return Fixture.Id.Equals(Id.TrimStartAndEnd(), ESearchCase::IgnoreCase);
		});
	}

	AWaterablePlantActor* FindPlant(UWorld* World, const FString& PlantID)
	{
		if (!World)
		{
			return nullptr;
		}
		for (TActorIterator<AWaterablePlantActor> It(World); It; ++It)
		{
			if (*It && (*It)->PlantID.Equals(PlantID, ESearchCase::IgnoreCase))
			{
				return *It;
			}
		}
		return nullptr;
	}
}

void UNPCAutonomyComponent::ListPlanPoolExperimentScenarios(TArray<FString>& OutLines) const
{
	OutLines.Add(FString::Printf(TEXT("scenarios (version %s):"), PlanPoolExperiment::ScenarioVersion));
	for (const PlanPoolExperiment::FFixture& Fixture : PlanPoolExperiment::GetFixtures())
	{
		OutLines.Add(FString::Printf(
			TEXT("  [%s] %s : %s Expect: %s%s"),
			*Fixture.SetId,
			*Fixture.Id,
			*Fixture.Description,
			*Fixture.Expectation,
			Fixture.Requirement.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" Requires: %s."), *Fixture.Requirement)));
	}
}

bool UNPCAutonomyComponent::LoadPlanPoolExperimentScenario(
	const FString& ScenarioId,
	int32 Seed,
	bool bSeedGiven,
	TArray<FString>& OutLines)
{
	using namespace PlanPoolExperiment;
	ResolveReferences();
	UWorld* World = GetWorld();
	const int32 EffectiveSeed = bSeedGiven ? Seed : DefaultSeed;

	if (bPlanPoolExperimentFrozen || !PlanPoolExperimentScenarioId.IsEmpty())
	{
		OutLines.Add(FString::Printf(
			TEXT("load rejected: scenario %s is already loaded; run Cafe.PlanPool.Scenario.Reset first"),
			*PlanPoolExperimentScenarioId));
		return false;
	}
	if (bPlanPoolValidationFrozen || !PlanPoolValidationPlanIDs.IsEmpty())
	{
		OutLines.Add(TEXT("load rejected: validation fixture is active; run Cafe.PlanPool.Validation.Reset first"));
		return false;
	}

	const FFixture* Fixture = FindFixture(ScenarioId);
	if (!Fixture)
	{
		TArray<FString> Ids;
		for (const FFixture& Candidate : GetFixtures())
		{
			Ids.Add(Candidate.Id);
		}
		OutLines.Add(FString::Printf(
			TEXT("load rejected: unknown scenario '%s' (available: %s)"),
			*ScenarioId,
			*FString::Join(Ids, TEXT(", "))));
		return false;
	}
	const bool bStartForegroundOnly = Fixture->Id == ContinuityInterruptions;
	const bool bComparison = IsPlanPoolContinuityComparisonScenario(Fixture->Id);
	const bool bUseFixedProfile = bComparison || Fixture->SetId == ContinuitySetId || Fixture->SetId == TEXT("defer_cancel") || Fixture->SetId == TEXT("urgency_v1") || Fixture->SetId == TEXT("step_switch");
	if (bStartForegroundOnly && (!bPlanPoolValidationAutoRunning
		|| (PlanPoolValidationRun != EPlanPoolValidationRun::SimulatedInterruptions
			&& PlanPoolValidationRun != EPlanPoolValidationRun::PlayerInterruptions)))
	{
		OutLines.Add(TEXT("load rejected: use Cafe.PlanPool.Continuity.Interruptions auto|manual"));
		return false;
	}

	// 1. The NPC must be idle in a state where autonomy is allowed; real game state is never cleared to make room.
	TArray<FString> Blockers;
	if (!World)
	{
		Blockers.Add(TEXT("world_missing"));
	}
	if (!bAutonomyEnabled)
	{
		Blockers.Add(TEXT("autonomy_disabled"));
	}
	if (!ServiceManager || !MaidNPCActor || !ActionQueueComponent)
	{
		Blockers.Add(TEXT("autonomy_references_missing"));
	}
	if (bUseFixedProfile && !EmotionComponent)
	{
		Blockers.Add(TEXT("emotion_component_missing"));
	}
	if (bActivityRunning)
	{
		Blockers.Add(FString::Printf(TEXT("activity_running:%s"), *CurrentActivityID));
	}
	if (bDecisionPending)
	{
		Blockers.Add(TEXT("planning_request_pending"));
	}
	if (bAppraisalPending)
	{
		Blockers.Add(TEXT("memory_appraisal_pending"));
	}
	if (bAwaitingEmbodiedResponse)
	{
		Blockers.Add(TEXT("awaiting_embodied_response"));
	}
	if (bSeatInvitationApproachInProgress || bSeatInvitationPending)
	{
		Blockers.Add(TEXT("seat_invitation_in_progress"));
	}
	if (ActionQueueComponent && ActionQueueComponent->bIsRunningQueue)
	{
		Blockers.Add(TEXT("action_queue_running"));
	}
	if (ServiceManager && !IsServiceStateAutonomyAllowed(ServiceManager->CurrentState))
	{
		Blockers.Add(FString::Printf(
			TEXT("service_state_blocks_autonomy:%s"),
			*ServiceManager->GetServiceSnapshot().StateName));
	}
	if (bComparison && ServiceManager && ServiceManager->CurrentState != ECafeServiceState::Idle)
	{
		Blockers.Add(TEXT("comparison_requires_idle_service_restart_PIE"));
	}
	if (ActivePlan.Status != ENPCAutonomyPlanStatus::None)
	{
		Blockers.Add(FString::Printf(TEXT("foreground_plan_present:%s"), *ActivePlan.Goal));
	}
	if (!SuspendedPlans.IsEmpty())
	{
		TArray<FString> PoolIds;
		for (const FNPCSuspendedPlan& Existing : SuspendedPlans)
		{
			PoolIds.Add(FString::Printf(TEXT("#%d"), Existing.PlanID));
		}
		Blockers.Add(FString::Printf(TEXT("pool_has_game_plans:%s"), *FString::Join(PoolIds, TEXT(","))));
	}

	// 2. Every activity and plant the fixture uses must exist.
	TArray<FString> Missing;
	for (const FFixturePlan& FixturePlan : Fixture->Plans)
	{
		for (const FString& Step : FixturePlan.Steps)
		{
			if (!FindActivityDefinition(Step))
			{
				Missing.AddUnique(FString::Printf(TEXT("activity:%s"), *Step));
			}
		}
	}
	for (const FFixturePlant& FixturePlant : Fixture->Plants)
	{
		if (!FindPlant(World, FixturePlant.PlantID))
		{
			Missing.AddUnique(FString::Printf(TEXT("plant:%s"), *FixturePlant.PlantID));
		}
	}
	if (!Missing.IsEmpty())
	{
		Blockers.Add(FString::Printf(TEXT("missing_objects:%s"), *FString::Join(Missing, TEXT(","))));
	}

	if (!Blockers.IsEmpty())
	{
		OutLines.Add(FString::Printf(
			TEXT("load rejected: scenario=%s reasons=%s"),
			*Fixture->Id,
			*FString::Join(Blockers, TEXT("; "))));
		RecordPlanPoolExperimentEvent(
			TEXT("plan_pool_experiment_load_rejected"),
			nullptr,
			TEXT("load"),
			FString::Printf(TEXT("scenario=%s seed=%d %s"), *Fixture->Id, EffectiveSeed, *FString::Join(Blockers, TEXT("; "))),
			0.0);
		return false;
	}

	const double LoadStartSeconds = FPlatformTime::Seconds();
	const double Now = World->GetTimeSeconds();

	// The urgency factor uses a temporary configured wait-fallback work item. No assets are edited.
	// Preserve the entire runtime list, including the empty-list fallback case, and restore on every reset.
	if (Fixture->UrgencyWorkDuration > 0.0f)
	{
		const TArray<FNPCAutonomyActivityDefinition> Configured = GetConfiguredActivities();
		PlanPoolUrgencySavedActivities = RuntimeActivities;
		RuntimeActivities = Configured;
		for (FNPCAutonomyActivityDefinition& Activity : RuntimeActivities)
		{
			if (Activity.ActivityID.Equals(TEXT("check_supplies"), ESearchCase::IgnoreCase))
			{
				Activity.ExecutionMode = ENPCAutonomyExecutionMode::BuiltInSequence;
				Activity.Animation.Reset(); Activity.HeldPropMesh.Reset();
				Activity.AnimationFallbackSeconds = Fixture->UrgencyWorkDuration;
				Activity.TargetSceneTag.Reset(); Activity.bReturnToCounterAfterCompletion = false;
			}
		}
	}
	// 3. Construct the world inputs through the authoritative objects (restored on Reset).
	PlanPoolExperimentPlantRestore.Reset();
	for (const FFixturePlant& FixturePlant : Fixture->Plants)
	{
		AWaterablePlantActor* Plant = FindPlant(World, FixturePlant.PlantID);
		PlanPoolExperimentPlantRestore.Add(TPair<FString, float>(Plant->PlantID, Plant->GetMoisture()));
		// Not a "meaningful" change: the world tag is still synchronised, but no interruption or planning
		// trigger is produced by the injection itself.
		Plant->SetWaterNeed(100.0f - FMath::Clamp(FixturePlant.Moisture, 0.0f, 100.0f), false);
	}
	PlanPoolExperimentCooldownRestore.Reset();
	PlanPoolExperimentClearedCooldownIDs.Reset();
	for (const FFixturePlan& FixturePlan : Fixture->Plans)
	{
		for (const FString& Step : FixturePlan.Steps)
		{
			if (const double* CooldownUntil = ActivityCooldownUntil.Find(Step))
			{
				PlanPoolExperimentCooldownRestore.Add(Step, *CooldownUntil);
				PlanPoolExperimentClearedCooldownIDs.AddUnique(Step);
				ActivityCooldownUntil.Remove(Step);
			}
		}
	}
	if (IConsoleVariable* DecayScale = IConsoleManager::Get().FindConsoleVariable(DecayScaleVariable))
	{
		PlanPoolExperimentSavedDecayScale = DecayScale->GetFloat();
		DecayScale->Set(0.0f, ECVF_SetByCode);
		bPlanPoolExperimentChangedDecayScale = true;
	}

	// 4. Pool records. The seed only changes the order the records enter the pool (non-semantic).
	TArray<int32> Order;
	for (int32 Index = 0; Index < Fixture->Plans.Num(); ++Index)
	{
		Order.Add(Index);
	}
	FRandomStream Stream(EffectiveSeed);
	for (int32 Index = Order.Num() - 1; Index > 0; --Index)
	{
		Order.Swap(Index, Stream.RandRange(0, Index));
	}

	PlanPoolExperimentInjectedPlanIDs.Reset();
	PlanPoolExperimentCandidateOrder.Reset();
	for (const int32 FixtureIndex : Order)
	{
		const FFixturePlan& FixturePlan = Fixture->Plans[FixtureIndex];
		if (bStartForegroundOnly)
		{
			// Register ownership for cleanup only. Normal interruptions create the pool records.
			PlanPoolExperimentInjectedPlanIDs.Add(InjectedPlanIDBase + FixturePlan.Slot);
			continue;
		}
		FNPCSuspendedPlan Record;
		Record.PlanID = InjectedPlanIDBase + FixturePlan.Slot;
		Record.Plan.Goal = FixturePlan.Goal;
		Record.Plan.Steps = FixturePlan.Steps;
		Record.Plan.CurrentStepIndex = FixturePlan.StepIndex;
		Record.Plan.InterruptedStepProgress = FixturePlan.ActionProgress;
		Record.Plan.Commitment = FixturePlan.Commitment;
		Record.Plan.Trigger = FString::Printf(TEXT("experiment:%s"), *Fixture->Id);
		Record.Plan.Status = ENPCAutonomyPlanStatus::Suspended;
		Record.InterruptionReason = FixturePlan.InterruptionReason;
		Record.SuspendedAtWorldTime = Now - FixturePlan.AgeSeconds;
		Record.UnfinishedWaterPlantID = FixturePlan.WaterPlantID;
		Record.UnfinishedWaterSinceWorldTime = FixturePlan.WaterPlantID.IsEmpty() ? -1.0 : Record.SuspendedAtWorldTime;
		Record.bReleased = FixturePlan.bReleased;
		Record.ResumeCount = FixturePlan.ResumeCount;
		Record.ResumeAttemptCount = FixturePlan.ResumeCount + FixturePlan.ResumeFailureCount;
		Record.ResumeFailureCount = FixturePlan.ResumeFailureCount;
		Record.RetryNotBeforeWorldTime = -1.0;
		Record.LastGate = ENPCPlanGate::Blocked;
		Record.LastGateReason = TEXT("experiment_injected");
		Record.LastOutcome = ENPCPlanOutcome::KeepSuspended;
		SuspendedPlans.Add(Record);
		PlanPoolExperimentInjectedPlanIDs.Add(Record.PlanID);
		PlanPoolExperimentCandidateOrder.Add(Record.PlanID);
	}
	// Scores depend on the whole pool (unfinished-watering records), so they are computed after all records exist.
	for (FNPCSuspendedPlan& Record : SuspendedPlans)
	{
		RefreshSuspendedPlanScore(Record);
	}

	bPlanPoolExperimentFrozen = true;
	bPlanPoolExperimentExecuted = false;
	PlanPoolExperimentScenarioId = Fixture->Id;
	PlanPoolExperimentScenarioVersion = Fixture->SetVersion.IsEmpty() ? FString(ScenarioVersion) : Fixture->SetVersion;
	// Controlled comparisons pin age only. Gates and action completion still use the live world.
	PlanPoolScoringPinnedWorldTime = bPlanArbitrationBatchRunning || bComparison ? Now : -1.0;
	PlanPoolExperimentSeed = EffectiveSeed;
	PlanPoolExperimentLoadedWorldTime = Now;
	PlanPoolExperimentContextNote = Fixture->ContextNote;
	if (bComparison && bPlanPoolValidationAutoRunning && PlanPoolValidationRun == EPlanPoolValidationRun::Comparison
		&& PlanPoolComparisonScenarioId == Fixture->Id && bPlanPoolComparisonCancel)
	{
		PlanPoolExperimentContextNote = Fixture->CancelContextNote;
	}
	if (bUseFixedProfile)
	{
		bPlanPoolContinuityProfileActive = true;
		PlanPoolContinuitySavedMotives = MotiveState;
		PlanPoolContinuitySavedResources = ResourceState;
		PlanPoolContinuitySavedEmotion = EmotionComponent->GetCurrentState();
		ApplyPlanPoolContinuityProfile();
	}

	// 5. The scenario only means something if the production gates agree with its intent.
	FNPCPlanPoolLocalDecision Decision;
	ComputePlanPoolLocalDecision(Decision);
	const double ComputeMilliseconds = (FPlatformTime::Seconds() - LoadStartSeconds) * 1000.0;
	TArray<FString> Mismatches;
	for (const FFixturePlan& FixturePlan : Fixture->Plans)
	{
		if (bStartForegroundOnly)
		{
			break;
		}
		const int32 PlanID = InjectedPlanIDBase + FixturePlan.Slot;
		const FNPCPlanPoolCandidateResult* Result = Decision.Candidates.FindByPredicate(
			[PlanID](const FNPCPlanPoolCandidateResult& Candidate)
			{
				return Candidate.PlanID == PlanID;
			});
		if (!Result || Result->Gate != FixturePlan.ExpectedGate)
		{
			Mismatches.Add(FString::Printf(
				TEXT("#%d expected %s got %s (%s)"),
				PlanID,
				*GetPlanGateName(FixturePlan.ExpectedGate),
				Result ? *GetPlanGateName(Result->Gate) : TEXT("missing"),
				Result ? *Result->GateReason : TEXT("-")));
		}
	}
	if (Fixture->ExpectedLocalResumeSlot > 0
		&& Decision.SelectedPlanID != InjectedPlanIDBase + Fixture->ExpectedLocalResumeSlot)
	{
		Mismatches.Add(FString::Printf(
			TEXT("local decision expected resume #%d got %s"),
			InjectedPlanIDBase + Fixture->ExpectedLocalResumeSlot,
			*Decision.Recommendation));
	}
	if (!Mismatches.IsEmpty())
	{
		OutLines.Add(FString::Printf(
			TEXT("load rejected: scenario=%s preconditions not met: %s%s"),
			*Fixture->Id,
			*FString::Join(Mismatches, TEXT("; ")),
			Fixture->Requirement.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" (requires: %s)"), *Fixture->Requirement)));
		RecordPlanPoolExperimentEvent(
			TEXT("plan_pool_experiment_load_rejected"),
			&Decision,
			TEXT("load"),
			FString::Printf(TEXT("preconditions_not_met: %s"), *FString::Join(Mismatches, TEXT("; "))),
			ComputeMilliseconds);
		// Roll back everything this load did.
		SuspendedPlans.RemoveAll([this](const FNPCSuspendedPlan& Record)
		{
			return PlanPoolExperimentInjectedPlanIDs.Contains(Record.PlanID);
		});
		TArray<FString> RestoreLines;
		RestorePlanPoolExperimentWorldChanges(RestoreLines);
		ClearPlanPoolExperimentState();
		OutLines.Append(RestoreLines);
		return false;
	}

	OutLines.Add(FString::Printf(
		TEXT("loaded scenario=%s version=%s seed=%d frozen=yes injected=%d"),
		*PlanPoolExperimentScenarioId,
		*PlanPoolExperimentScenarioVersion,
		PlanPoolExperimentSeed,
		SuspendedPlans.Num()));
	OutLines.Add(FString::Printf(TEXT("expect: %s"), *Fixture->Expectation));
	if (!PlanPoolExperimentContextNote.IsEmpty())
	{
		OutLines.Add(FString::Printf(TEXT("context: %s"), *PlanPoolExperimentContextNote));
	}
	AppendPlanPoolDecisionLines(Decision, TEXT("load"), ComputeMilliseconds, OutLines);
	RecordPlanPoolExperimentEvent(
		TEXT("plan_pool_experiment_loaded"),
		&Decision,
		TEXT("load"),
		TEXT("loaded"),
		ComputeMilliseconds);
	if (Fixture->Id == ContinuityInvalid)
	{
		if (AWaterablePlantActor* Plant = FindPlant(World, ContinuityPlant))
		{
			Plant->SetWaterNeed(0.0f, false);
		}
		OutLines.Add(TEXT("world change after loading: Plant_03 watered externally; recompute the gates before recovery"));
		RecordPlanPoolExperimentEvent(TEXT("plan_pool_continuity_world_changed"), nullptr, TEXT("fixture"),
			TEXT("watering target satisfied externally while suspended"), 0.0);
	}
	return true;
}

bool UNPCAutonomyComponent::StartPlanPoolInterruptTrialActivity(int32 Slot, TArray<FString>& OutLines)
{
	const PlanPoolExperiment::FFixture* Fixture = PlanPoolExperiment::FindFixture(PlanPoolExperimentScenarioId);
	if (!Fixture || Fixture->Id != PlanPoolExperiment::ContinuityInterruptions || !Fixture->Plans.IsValidIndex(Slot - 1))
	{
		OutLines.Add(TEXT("interruption fixture not loaded"));
		return false;
	}
	if (ActivePlan.Status != ENPCAutonomyPlanStatus::None || !CanRunAutonomy())
	{
		OutLines.Add(TEXT("NPC no longer ready to start the next foreground plan"));
		return false;
	}
	ApplyPlanPoolContinuityProfile();
	const PlanPoolExperiment::FFixturePlan& Plan = Fixture->Plans[Slot - 1];
	ActivePlan = FNPCAutonomyPlan();
	ActivePlan.Goal = Plan.Goal;
	ActivePlan.Steps = Plan.Steps;
	ActivePlan.Commitment = Plan.Commitment;
	ActivePlan.Trigger = TEXT("continuity_interruptions_fixture");
	ActivePlan.Status = ENPCAutonomyPlanStatus::Active;
	ActivePlanID = PlanPoolExperiment::InjectedPlanIDBase + Plan.Slot;
	PlanPoolTrialConversationPlanID = 0;
	RecordPlanEvent(TEXT("plan_created"), ActivePlan.Trigger);
	RecordPlanPoolExperimentEvent(TEXT("plan_pool_continuity_foreground"), nullptr, TEXT("fixture"), Plan.Steps[0], 0.0);
	if (!TryStartCurrentPlanStep())
	{
		OutLines.Add(LastPlanStepFailureReason);
		ClearActivePlan(TEXT("continuity_fixture_start_failed"));
		return false;
	}
	return true;
}

void UNPCAutonomyComponent::ApplyPlanPoolContinuityProfile()
{
	// Reset at decision checkpoints, not during movement or animations.
	MotiveState.Boredom = 20.0f;
	MotiveState.Duty = 15.0f;
	MotiveState.SocialAttention = 20.0f;
	ResourceState.Energy = 85.0f;
	if (EmotionComponent)
	{
		EmotionComponent->CurrentState = FNPCEmotionState();
		EmotionComponent->CurrentState.UpdatedAtUtc = FDateTime::UtcNow();
	}
	CurrentEmotionLabel = TEXT("neutral");
	CurrentExpressionIntent = TEXT("neutral");
}

void UNPCAutonomyComponent::ShowPlanPoolExperiment(TArray<FString>& OutLines) const
{
	if (PlanPoolExperimentScenarioId.IsEmpty())
	{
		OutLines.Add(TEXT("no scenario loaded (Cafe.PlanPool.Scenario.List / Load <id> [seed])"));
		return;
	}
	OutLines.Add(FString::Printf(
		TEXT("scenario=%s version=%s seed=%d frozen=%s executed=%s injected_in_pool=%d"),
		*PlanPoolExperimentScenarioId,
		*PlanPoolExperimentScenarioVersion,
		PlanPoolExperimentSeed,
		bPlanPoolExperimentFrozen ? TEXT("yes") : TEXT("no"),
		bPlanPoolExperimentExecuted ? TEXT("yes") : TEXT("no"),
		SuspendedPlans.FilterByPredicate([this](const FNPCSuspendedPlan& Record)
		{
			return PlanPoolExperimentInjectedPlanIDs.Contains(Record.PlanID);
		}).Num()));
	if (!PlanPoolExperimentContextNote.IsEmpty())
	{
		OutLines.Add(FString::Printf(TEXT("context: %s"), *PlanPoolExperimentContextNote));
	}
	const double StartSeconds = FPlatformTime::Seconds();
	FNPCPlanPoolLocalDecision Decision;
	ComputePlanPoolLocalDecision(Decision);
	AppendPlanPoolDecisionLines(Decision, TEXT("show"), (FPlatformTime::Seconds() - StartSeconds) * 1000.0, OutLines);
}

bool UNPCAutonomyComponent::ResolvePlanPoolExperimentLocal(bool bExecute, TArray<FString>& OutLines)
{
	if (PlanPoolExperimentScenarioId.IsEmpty())
	{
		OutLines.Add(TEXT("resolve rejected: no scenario loaded"));
		return false;
	}
	const TCHAR* Mode = bExecute ? TEXT("execute") : TEXT("dryrun");

	if (!bExecute)
	{
		// Dry-run: ComputePlanPoolLocalDecision is const and evaluates gates without diagnostics, so no plan is
		// moved, removed or restored, no counter or cooldown changes and no activity starts.
		const double StartSeconds = FPlatformTime::Seconds();
		FNPCPlanPoolLocalDecision Decision;
		ComputePlanPoolLocalDecision(Decision);
		const double ComputeMilliseconds = (FPlatformTime::Seconds() - StartSeconds) * 1000.0;
		AppendPlanPoolDecisionLines(Decision, Mode, ComputeMilliseconds, OutLines);
		RecordPlanPoolExperimentEvent(
			TEXT("plan_pool_experiment_resolved"),
			&Decision,
			Mode,
			Decision.Recommendation,
			ComputeMilliseconds);
		return true;
	}

	TArray<FString> Blockers;
	if (SuspendedPlans.IsEmpty())
	{
		Blockers.Add(TEXT("pool_empty"));
	}
	if (ActivePlan.Status != ENPCAutonomyPlanStatus::None)
	{
		Blockers.Add(FString::Printf(TEXT("foreground_plan_present:%s"), *ActivePlan.Goal));
	}
	if (bActivityRunning)
	{
		Blockers.Add(FString::Printf(TEXT("activity_running:%s"), *CurrentActivityID));
	}
	if (bDecisionPending)
	{
		Blockers.Add(TEXT("planning_request_pending"));
	}
	if (bAppraisalPending)
	{
		Blockers.Add(TEXT("memory_appraisal_pending"));
	}
	if (!Blockers.IsEmpty())
	{
		const FString Reason = FString::Join(Blockers, TEXT("; "));
		OutLines.Add(FString::Printf(TEXT("execute rejected: %s"), *Reason));
		RecordPlanPoolExperimentEvent(TEXT("plan_pool_experiment_resolved"), nullptr, Mode, FString::Printf(TEXT("rejected:%s"), *Reason), 0.0);
		return false;
	}

	// Execute: the same decision object goes through the production resume path.
	if (bPlanPoolContinuityProfileActive)
	{
		ApplyPlanPoolContinuityProfile();
	}
	const double StartSeconds = FPlatformTime::Seconds();
	FNPCPlanPoolLocalDecision Decision;
	ComputePlanPoolLocalDecision(Decision);
	const double ComputeMilliseconds = (FPlatformTime::Seconds() - StartSeconds) * 1000.0;
	AppendPlanPoolDecisionLines(Decision, Mode, ComputeMilliseconds, OutLines);
	if (bPlanPoolContinuityProfileActive)
	{
		RecordPlanPoolExperimentEvent(TEXT("plan_pool_continuity_decision"), &Decision, Mode, Decision.Recommendation, ComputeMilliseconds);
	}

	const bool bStarted = ApplyPlanPoolLocalDecision(Decision);
	bPlanPoolExperimentExecuted = true;

	TArray<FString> Abandoned;
	for (const FNPCPlanPoolCandidateResult& Result : Decision.Candidates)
	{
		if (Result.Gate == ENPCPlanGate::Invalid)
		{
			Abandoned.Add(FString::Printf(TEXT("#%d"), Result.PlanID));
		}
	}
	FString ResultText;
	if (Decision.SelectedPlanID != 0 && bStarted)
	{
		ResultText = FString::Printf(TEXT("resumed #%d, step started (%s)"), Decision.SelectedPlanID, *CurrentActivityID);
	}
	else if (Decision.SelectedPlanID != 0)
	{
		const int32 Index = FindSuspendedPlanIndexByID(Decision.SelectedPlanID);
		ResultText = FString::Printf(
			TEXT("resume of #%d failed: %s (failures=%d, back in pool with retry cooldown)"),
			Decision.SelectedPlanID,
			*LastPlanStepFailureReason,
			SuspendedPlans.IsValidIndex(Index) ? SuspendedPlans[Index].ResumeFailureCount : -1);
	}
	else
	{
		ResultText = FString::Printf(TEXT("nothing resumed (%s)"), *Decision.Recommendation);
	}
	if (!Abandoned.IsEmpty())
	{
		ResultText += FString::Printf(TEXT("; abandoned %s"), *FString::Join(Abandoned, TEXT(",")));
	}
	OutLines.Add(FString::Printf(TEXT("result: %s"), *ResultText));
	OutLines.Add(TEXT("note: execute changed the NPC and possibly the world; for a formal trial reload the scenario or restart PIE"));
	RecordPlanPoolExperimentEvent(
		TEXT("plan_pool_experiment_resolved"),
		&Decision,
		Mode,
		ResultText,
		ComputeMilliseconds);
	return true;
}

bool UNPCAutonomyComponent::ResetPlanPoolExperiment(TArray<FString>& OutLines)
{
	AbortStepSwitchExperiment(TEXT("scenario_reset"));
	if (PlanPoolExperimentScenarioId.IsEmpty() && !bPlanPoolExperimentFrozen)
	{
		OutLines.Add(TEXT("reset: no scenario loaded"));
		return false;
	}

	const FString ScenarioId = PlanPoolExperimentScenarioId;
	const bool bWasExecuted = bPlanPoolExperimentExecuted;
	if (bPlanPoolContinuityProfileActive && PlanPoolExperimentInjectedPlanIDs.Contains(ActivePlanID))
	{
		InterruptAutonomy(TEXT("continuity_fixture_reset"));
	}
	// Only plans this experiment injected are removed; plans produced by normal play stay.
	const int32 RemovedCount = SuspendedPlans.RemoveAll([this](const FNPCSuspendedPlan& Record)
	{
		return PlanPoolExperimentInjectedPlanIDs.Contains(Record.PlanID);
	});
	OutLines.Add(FString::Printf(TEXT("reset scenario=%s removed_injected_plans=%d"), *ScenarioId, RemovedCount));
	if (ActivePlan.Status != ENPCAutonomyPlanStatus::None && PlanPoolExperimentInjectedPlanIDs.Contains(ActivePlanID))
	{
		OutLines.Add(FString::Printf(
			TEXT("note: injected plan #%d is running in the foreground (executed) and was left to finish"),
			ActivePlanID));
	}
	RestorePlanPoolExperimentWorldChanges(OutLines);
	if (bWasExecuted)
	{
		OutLines.Add(TEXT("note: execute had moved the NPC / changed the world; for a formal trial restart PIE or reload the scenario"));
	}
	RecordPlanPoolExperimentEvent(
		TEXT("plan_pool_experiment_reset"),
		nullptr,
		TEXT("reset"),
		FString::Printf(TEXT("removed=%d executed=%s"), RemovedCount, bWasExecuted ? TEXT("true") : TEXT("false")),
		0.0);
	ClearPlanPoolExperimentState();
	return true;
}

void UNPCAutonomyComponent::RestorePlanPoolExperimentWorldChanges(TArray<FString>& OutLines)
{
	if (PlanPoolUrgencySavedActivities.IsSet())
	{
		RuntimeActivities = MoveTemp(PlanPoolUrgencySavedActivities.GetValue());
		PlanPoolUrgencySavedActivities.Reset();
		OutLines.Add(TEXT("restored urgency experiment work definition"));
	}
	if (bPlanPoolContinuityProfileActive)
	{
		MotiveState = PlanPoolContinuitySavedMotives;
		ResourceState = PlanPoolContinuitySavedResources;
		if (EmotionComponent)
		{
			EmotionComponent->CurrentState = PlanPoolContinuitySavedEmotion;
		}
		CurrentEmotionLabel = PlanPoolContinuitySavedEmotion.EmotionLabel;
		CurrentExpressionIntent = PlanPoolContinuitySavedEmotion.ExpressionIntent;
		bPlanPoolContinuityProfileActive = false;
	}
	UWorld* World = GetWorld();
	for (const TPair<FString, float>& Saved : PlanPoolExperimentPlantRestore)
	{
		if (AWaterablePlantActor* Plant = PlanPoolExperiment::FindPlant(World, Saved.Key))
		{
			Plant->SetWaterNeed(100.0f - Saved.Value, false);
			OutLines.Add(FString::Printf(TEXT("restored %s moisture=%.1f"), *Saved.Key, Saved.Value));
		}
	}
	PlanPoolExperimentPlantRestore.Reset();
	for (const FString& ActivityID : PlanPoolExperimentClearedCooldownIDs)
	{
		if (const double* CooldownUntil = PlanPoolExperimentCooldownRestore.Find(ActivityID))
		{
			ActivityCooldownUntil.Add(ActivityID, *CooldownUntil);
		}
	}
	if (!PlanPoolExperimentClearedCooldownIDs.IsEmpty())
	{
		OutLines.Add(FString::Printf(
			TEXT("restored cooldowns: %s"),
			*FString::Join(PlanPoolExperimentClearedCooldownIDs, TEXT(","))));
	}
	PlanPoolExperimentCooldownRestore.Reset();
	PlanPoolExperimentClearedCooldownIDs.Reset();
	if (bPlanPoolExperimentChangedDecayScale)
	{
		if (IConsoleVariable* DecayScale = IConsoleManager::Get().FindConsoleVariable(PlanPoolExperiment::DecayScaleVariable))
		{
			DecayScale->Set(PlanPoolExperimentSavedDecayScale, ECVF_SetByCode);
			OutLines.Add(FString::Printf(TEXT("restored Cafe.Plant.DecayScale=%.2f"), PlanPoolExperimentSavedDecayScale));
		}
		bPlanPoolExperimentChangedDecayScale = false;
	}
}

void UNPCAutonomyComponent::ClearPlanPoolExperimentState()
{
	PlanPoolScoringPinnedWorldTime = -1.0;
	if (bValidationFailNextResumeStart)
	{
		bValidationFailNextResumeStart = false;
		UE_LOG(LogTemp, Warning, TEXT("[PlanPoolValidation] FailNextResumeStart flag cleared (scenario reset / rollback), never consumed"));
		RecordPlanPoolValidationEvent(TEXT("plan_pool_validation_flag_cleared"), TEXT("scenario_reset"));
	}
	bPlanPoolExperimentFrozen = false;
	bPlanPoolExperimentExecuted = false;
	PlanPoolExperimentScenarioId.Reset();
	PlanPoolExperimentScenarioVersion.Reset();
	PlanPoolExperimentContextNote.Reset();
	PlanPoolExperimentSeed = 0;
	PlanPoolExperimentLoadedWorldTime = -1.0;
	PlanPoolExperimentInjectedPlanIDs.Reset();
	PlanPoolExperimentCandidateOrder.Reset();
	PlanPoolExperimentCompletedGoals.Reset();
}

void UNPCAutonomyComponent::AppendPlanPoolDecisionLines(
	const FNPCPlanPoolLocalDecision& Decision,
	const TCHAR* Mode,
	double ComputeMilliseconds,
	TArray<FString>& OutLines) const
{
	const UWorld* World = GetWorld();
	const double Elapsed = World && PlanPoolExperimentLoadedWorldTime >= 0.0
		? FMath::Max(World->GetTimeSeconds() - PlanPoolExperimentLoadedWorldTime, 0.0)
		: 0.0;
	TArray<FString> Order;
	for (const FNPCPlanPoolCandidateResult& Result : Decision.Candidates)
	{
		Order.Add(FString::Printf(TEXT("#%d"), Result.PlanID));
	}
	OutLines.Add(FString::Printf(
		TEXT("mode=%s scenario=%s version=%s seed=%d candidate_order=%s elapsed_since_load=%.1fs compute_ms=%.3f"),
		Mode,
		*PlanPoolExperimentScenarioId,
		*PlanPoolExperimentScenarioVersion,
		PlanPoolExperimentSeed,
		*FString::Join(Order, TEXT(",")),
		Elapsed,
		ComputeMilliseconds));
	for (const FNPCPlanPoolCandidateResult& Result : Decision.Candidates)
	{
		OutLines.Add(FString::Printf(
			TEXT("  #%d%s %s step=%s gate=%s(%s) score=%.1f [%s] -> %s (%s)"),
			Result.PlanID,
			PlanPoolExperimentInjectedPlanIDs.Contains(Result.PlanID) ? TEXT("") : TEXT(" [game]"),
			*Result.Goal,
			*Result.CurrentStep,
			*GetPlanGateName(Result.Gate),
			*Result.GateReason,
			Result.Score,
			*Result.ScoreBreakdown,
			*GetPlanOutcomeName(Result.Recommendation),
			*Result.RecommendationReason));
	}
	OutLines.Add(FString::Printf(
		TEXT("local recommendation: %s%s"),
		*Decision.Recommendation,
		Decision.RivalId.IsEmpty()
			? TEXT("")
			: *FString::Printf(TEXT(" (strongest rival concern %s=%.1f)"), *Decision.RivalId, Decision.RivalScore)));
}

void UNPCAutonomyComponent::RecordPlanPoolExperimentEvent(
	const TCHAR* EventType,
	const FNPCPlanPoolLocalDecision* Decision,
	const FString& Mode,
	const FString& Result,
	double ComputeMilliseconds) const
{
	TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("scenario_id"), PlanPoolExperimentScenarioId);
	Payload->SetStringField(TEXT("scenario_version"), PlanPoolExperimentScenarioVersion);
	Payload->SetNumberField(TEXT("seed"), PlanPoolExperimentSeed);
	Payload->SetStringField(TEXT("mode"), Mode);
	Payload->SetStringField(TEXT("result"), Result);
	Payload->SetNumberField(TEXT("compute_ms"), ComputeMilliseconds);
	Payload->SetBoolField(TEXT("frozen"), bPlanPoolExperimentFrozen);
	Payload->SetBoolField(TEXT("executed"), bPlanPoolExperimentExecuted);
	Payload->SetStringField(TEXT("context_note"), PlanPoolExperimentContextNote);
	if (const int32 FormalReplicate = GetLoadedFormalComparisonReplicate(); FormalReplicate > 0)
	{
		Payload->SetNumberField(TEXT("formal_replicate"), FormalReplicate);
	}
	if (bPlanPoolContinuityProfileActive)
	{
		FNPCPlanArbitrationContextBasis Basis;
		CapturePlanArbitrationContextBasis(Basis);
		TSharedRef<FJsonObject> State = MakeShared<FJsonObject>();
		State->SetStringField(TEXT("emotion"), Basis.Emotion);
		State->SetNumberField(TEXT("valence"), Basis.Valence);
		State->SetNumberField(TEXT("arousal"), Basis.Arousal);
		State->SetNumberField(TEXT("mood"), Basis.Mood);
		State->SetNumberField(TEXT("energy"), ResourceState.Energy);
		TArray<FNPCConcern> Concerns;
		BuildConcerns(Concerns);
		const FNPCConcern* Fatigue = Concerns.FindByPredicate([](const FNPCConcern& Concern) { return Concern.Id == TEXT("tired"); });
		State->SetNumberField(TEXT("fatigue_concern"), Fatigue ? Fatigue->Score : 0.0f);
		State->SetNumberField(TEXT("boredom"), MotiveState.Boredom);
		State->SetNumberField(TEXT("task_pressure"), MotiveState.Duty);
		State->SetNumberField(TEXT("social_attention"), MotiveState.SocialAttention);
		State->SetStringField(TEXT("service_phase"), Basis.ServicePhase);
		State->SetStringField(TEXT("player_pose"), Basis.PlayerPose);
		State->SetStringField(TEXT("npc_zone"), LastKnownNPCZone);
		State->SetStringField(TEXT("current_activity"), CurrentActivityID);
		State->SetBoolField(TEXT("npc_seated"), ActionQueueComponent && ActionQueueComponent->IsNPCSeated());
		if (MaidNPCActor)
		{
			State->SetStringField(TEXT("npc_location"), MaidNPCActor->GetActorLocation().ToString());
		}
		if (const AWaterablePlantActor* Plant = PlanPoolExperiment::FindPlant(GetWorld(), PlanPoolExperiment::ContinuityPlant))
		{
			State->SetNumberField(TEXT("plant_moisture"), Plant->GetMoisture());
			State->SetBoolField(TEXT("plant_needs_water"), Plant->NeedsWater());
		}
		Payload->SetObjectField(TEXT("state"), State);
	}
	const UWorld* World = GetWorld();
	Payload->SetNumberField(
		TEXT("elapsed_since_load_seconds"),
		World && PlanPoolExperimentLoadedWorldTime >= 0.0
			? FMath::Max(World->GetTimeSeconds() - PlanPoolExperimentLoadedWorldTime, 0.0)
			: 0.0);
	TArray<TSharedPtr<FJsonValue>> OrderValues;
	for (const int32 PlanID : PlanPoolExperimentCandidateOrder)
	{
		OrderValues.Add(MakeShared<FJsonValueNumber>(PlanID));
	}
	Payload->SetArrayField(TEXT("candidate_order"), OrderValues);
	if (Decision)
	{
		Payload->SetStringField(TEXT("recommendation"), Decision->Recommendation);
		Payload->SetNumberField(TEXT("selected_plan_id"), Decision->SelectedPlanID);
		Payload->SetStringField(TEXT("rival_id"), Decision->RivalId);
		Payload->SetNumberField(TEXT("rival_score"), Decision->RivalScore);
		TArray<TSharedPtr<FJsonValue>> Candidates;
		for (const FNPCPlanPoolCandidateResult& Candidate : Decision->Candidates)
		{
			TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
			Object->SetNumberField(TEXT("plan_id"), Candidate.PlanID);
			Object->SetBoolField(TEXT("injected"), PlanPoolExperimentInjectedPlanIDs.Contains(Candidate.PlanID));
			Object->SetStringField(TEXT("goal"), Candidate.Goal);
			Object->SetStringField(TEXT("current_step"), Candidate.CurrentStep);
			Object->SetStringField(TEXT("gate"), GetPlanGateName(Candidate.Gate));
			Object->SetStringField(TEXT("gate_reason"), Candidate.GateReason);
			Object->SetNumberField(TEXT("score"), Candidate.Score);
			Object->SetStringField(TEXT("score_breakdown"), Candidate.ScoreBreakdown);
			Object->SetStringField(TEXT("recommendation"), GetPlanOutcomeName(Candidate.Recommendation));
			Object->SetStringField(TEXT("recommendation_reason"), Candidate.RecommendationReason);
			Candidates.Add(MakeShared<FJsonValueObject>(Object));
		}
		Payload->SetArrayField(TEXT("candidates"), Candidates);
	}
	RecordResearchEvent(EventType, Payload);
}

void UNPCAutonomyComponent::RecordPlanPoolValidationEvent(const TCHAR* EventType, const FString& Detail) const
{
	TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("detail"), Detail);
	Payload->SetStringField(TEXT("scenario_id"), PlanPoolExperimentScenarioId);
	Payload->SetBoolField(TEXT("fail_flag_armed"), bValidationFailNextResumeStart);
	Payload->SetBoolField(TEXT("validation_frozen"), bPlanPoolValidationFrozen);
	Payload->SetNumberField(TEXT("pool_size"), SuspendedPlans.Num());
	RecordResearchEvent(EventType, Payload);
}

void UNPCAutonomyComponent::ClearPlanPoolValidationState(const TCHAR* Reason)
{
	const bool bHadState = bValidationFailNextResumeStart || bPlanPoolValidationFrozen || !PlanPoolValidationPlanIDs.IsEmpty();
	bValidationFailNextResumeStart = false;
	bPlanPoolValidationFrozen = false;
	PlanPoolValidationPlanIDs.Reset();
	if (bHadState)
	{
		UE_LOG(LogTemp, Warning, TEXT("[PlanPoolValidation] validation state cleared. Reason=%s"), Reason);
	}
}

bool UNPCAutonomyComponent::ArmValidationFailNextResumeStart(TArray<FString>& OutLines)
{
	if (PlanPoolExperimentScenarioId != TEXT("resume_failure_single"))
	{
		OutLines.Add(FString::Printf(
			TEXT("rejected: only allowed while scenario resume_failure_single is loaded (loaded: %s)"),
			PlanPoolExperimentScenarioId.IsEmpty() ? TEXT("none") : *PlanPoolExperimentScenarioId));
		return false;
	}
	if (bValidationFailNextResumeStart)
	{
		OutLines.Add(TEXT("rejected: the one-shot flag is already armed and has not been consumed yet"));
		return false;
	}
	bValidationFailNextResumeStart = true;
	OutLines.Add(TEXT("armed: the next resume start of an injected plan fails once (forced_validation_resume_start_failure)"));
	UE_LOG(LogTemp, Warning, TEXT("[PlanPoolValidation] FailNextResumeStart armed. scenario=%s pool=%d"), *PlanPoolExperimentScenarioId, SuspendedPlans.Num());
	RecordPlanPoolValidationEvent(TEXT("plan_pool_validation_fail_armed"), TEXT("armed"));
	return true;
}

bool UNPCAutonomyComponent::RunValidationInterruptFixture(const FString& Kind, TArray<FString>& OutLines)
{
	ResolveReferences();
	const FString KindName = Kind.TrimStartAndEnd().ToLower();
	TArray<FString> Steps;
	ENPCAutonomyActivityCategory ExpectedCategory = ENPCAutonomyActivityCategory::Leisure;
	const TCHAR* Goal = TEXT("");
	bool bExpectKept = false;
	if (KindName == TEXT("leisure"))
	{
		Steps = { TEXT("phone_at_counter"), TEXT("daydream_at_counter") };
		ExpectedCategory = ENPCAutonomyActivityCategory::Leisure;
		Goal = TEXT("[validation] 少し休憩したい");
		bExpectKept = false;
	}
	else if (KindName == TEXT("preference"))
	{
		Steps = { TEXT("check_supplies"), TEXT("inspect_cafe_placeholder") };
		ExpectedCategory = ENPCAutonomyActivityCategory::Preference;
		Goal = TEXT("[validation] 備品を確認したい");
		bExpectKept = true;
	}
	else if (KindName == TEXT("task"))
	{
		Steps = { TEXT("water_flower") };
		ExpectedCategory = ENPCAutonomyActivityCategory::Task;
		Goal = TEXT("[validation] 植物に水をやりたい");
		bExpectKept = true;
	}
	else
	{
		OutLines.Add(FString::Printf(TEXT("rejected: unknown kind '%s' (leisure | preference | task)"), *Kind));
		return false;
	}

	TArray<FString> Blockers;
	if (!PlanPoolExperimentScenarioId.IsEmpty() || bPlanPoolExperimentFrozen)
	{
		Blockers.Add(FString::Printf(TEXT("scenario_loaded:%s"), *PlanPoolExperimentScenarioId));
	}
	if (bPlanPoolValidationFrozen || !PlanPoolValidationPlanIDs.IsEmpty())
	{
		Blockers.Add(TEXT("validation_already_active(run Cafe.PlanPool.Validation.Reset)"));
	}
	if (!bAutonomyEnabled)
	{
		Blockers.Add(TEXT("autonomy_disabled"));
	}
	if (!ServiceManager || !MaidNPCActor || !ActionQueueComponent)
	{
		Blockers.Add(TEXT("autonomy_references_missing"));
	}
	if (bActivityRunning)
	{
		Blockers.Add(FString::Printf(TEXT("activity_running:%s"), *CurrentActivityID));
	}
	if (ActivePlan.Status != ENPCAutonomyPlanStatus::None)
	{
		Blockers.Add(FString::Printf(TEXT("active_plan_present:%s"), *ActivePlan.Goal));
	}
	if (!SuspendedPlans.IsEmpty())
	{
		Blockers.Add(FString::Printf(TEXT("pool_not_empty:%d"), SuspendedPlans.Num()));
	}
	if (bDecisionPending)
	{
		Blockers.Add(TEXT("planning_request_pending"));
	}
	if (bAppraisalPending)
	{
		Blockers.Add(TEXT("memory_appraisal_pending"));
	}
	if (bAwaitingEmbodiedResponse)
	{
		Blockers.Add(TEXT("awaiting_embodied_response"));
	}
	if (bSeatInvitationApproachInProgress || bSeatInvitationPending)
	{
		Blockers.Add(TEXT("seat_invitation_in_progress"));
	}
	if (ActionQueueComponent && ActionQueueComponent->bIsRunningQueue)
	{
		Blockers.Add(TEXT("action_queue_running"));
	}
	// Every step must exist and have the category the fixture claims; otherwise the fixture would not test what it says.
	for (const FString& Step : Steps)
	{
		const FNPCAutonomyActivityDefinition* Activity = FindActivityDefinition(Step);
		if (!Activity)
		{
			Blockers.Add(FString::Printf(TEXT("activity_not_defined:%s"), *Step));
		}
		else if (Activity->Category != ExpectedCategory)
		{
			Blockers.Add(FString::Printf(TEXT("activity_category_mismatch:%s"), *Step));
		}
	}
	if (!Blockers.IsEmpty())
	{
		const FString Reason = FString::Join(Blockers, TEXT("; "));
		OutLines.Add(FString::Printf(TEXT("rejected: kind=%s reasons=%s"), *KindName, *Reason));
		UE_LOG(LogTemp, Warning, TEXT("[PlanPoolValidation] interrupt fixture rejected. kind=%s reasons=%s"), *KindName, *Reason);
		RecordPlanPoolValidationEvent(TEXT("plan_pool_validation_fixture_rejected"), FString::Printf(TEXT("kind=%s %s"), *KindName, *Reason));
		return false;
	}

	const int32 FixturePlanID = 9500 + (++PlanPoolValidationSerial);
	ActivePlan = FNPCAutonomyPlan();
	ActivePlan.Goal = Goal;
	ActivePlan.Steps = Steps;
	ActivePlan.CurrentStepIndex = 0;
	ActivePlan.Commitment = TEXT("medium");
	ActivePlan.Trigger = FString::Printf(TEXT("validation_fixture:%s"), *KindName);
	ActivePlan.Status = ENPCAutonomyPlanStatus::Active;
	ActivePlanID = FixturePlanID;
	ActivePlanResumeCount = 0;
	ActivePlanResumeAttemptCount = 0;
	ActivePlanResumeFailureCount = 0;
	bActivePlanPendingResumeStart = false;
	bPlanPoolValidationFrozen = true;

	UE_LOG(
		LogTemp,
		Warning,
		TEXT("[PlanPoolValidation] interrupt fixture start. kind=%s plan_id=%d steps=%s"),
		*KindName,
		FixturePlanID,
		*FString::Join(Steps, TEXT(",")));

	// The real production path decides whether this plan is kept; nothing is edited by hand afterwards.
	SuspendOrDiscardPlan(TEXT("validation_fixture_interrupt"));

	const bool bPooled = SuspendedPlans.ContainsByPredicate([FixturePlanID](const FNPCSuspendedPlan& Record)
	{
		return Record.PlanID == FixturePlanID;
	});
	if (bPooled)
	{
		PlanPoolValidationPlanIDs.Add(FixturePlanID);
	}
	const bool bForegroundCleared = ActivePlan.Status == ENPCAutonomyPlanStatus::None;
	OutLines.Add(FString::Printf(
		TEXT("fixture kind=%s plan_id=%d result=%s pool=%d/%d active_plan_cleared=%s"),
		*KindName,
		FixturePlanID,
		bPooled ? TEXT("suspended") : TEXT("not_kept"),
		SuspendedPlans.Num(),
		FMath::Max(MaxSuspendedPlans, 1),
		bForegroundCleared ? TEXT("yes") : TEXT("no")));
	OutLines.Add(FString::Printf(
		TEXT("expected: %s; observed matches expectation: %s"),
		bExpectKept ? TEXT("suspended") : TEXT("not_kept (RemainingTask=0, RemainingPreference=0)"),
		(bPooled == bExpectKept && bForegroundCleared) ? TEXT("yes") : TEXT("NO")));
	OutLines.Add(TEXT("autonomy stays frozen until Cafe.PlanPool.Validation.Reset"));
	RecordPlanPoolValidationEvent(
		TEXT("plan_pool_validation_fixture_run"),
		FString::Printf(TEXT("kind=%s plan_id=%d pooled=%s"), *KindName, FixturePlanID, bPooled ? TEXT("true") : TEXT("false")));
	return true;
}

bool UNPCAutonomyComponent::ResetPlanPoolValidation(TArray<FString>& OutLines)
{
	if (!bPlanPoolValidationFrozen && PlanPoolValidationPlanIDs.IsEmpty() && !bValidationFailNextResumeStart)
	{
		OutLines.Add(TEXT("reset: no validation state to clear"));
		return false;
	}
	for (const FNPCSuspendedPlan& Record : SuspendedPlans)
	{
		if (!PlanPoolValidationPlanIDs.Contains(Record.PlanID) && !PlanPoolExperimentInjectedPlanIDs.Contains(Record.PlanID))
		{
			OutLines.Add(FString::Printf(
				TEXT("reset rejected: pool contains plan #%d that validation did not create; nothing was changed"),
				Record.PlanID));
			return false;
		}
	}
	if (bValidationFailNextResumeStart && PlanPoolExperimentScenarioId.IsEmpty())
	{
		// Only a leaked flag without a loaded scenario can get here; clearing it is the whole point.
		OutLines.Add(TEXT("cleared leaked FailNextResumeStart flag"));
	}
	const int32 Removed = SuspendedPlans.RemoveAll([this](const FNPCSuspendedPlan& Record)
	{
		return PlanPoolValidationPlanIDs.Contains(Record.PlanID);
	});
	OutLines.Add(FString::Printf(TEXT("reset validation: removed_validation_plans=%d fail_flag_cleared=%s unfrozen=%s"),
		Removed,
		bValidationFailNextResumeStart ? TEXT("yes") : TEXT("no(not armed)"),
		bPlanPoolValidationFrozen ? TEXT("yes") : TEXT("no")));
	RecordPlanPoolValidationEvent(TEXT("plan_pool_validation_reset"), FString::Printf(TEXT("removed=%d"), Removed));
	ClearPlanPoolValidationState(TEXT("validation_reset"));
	return true;
}

// ---------------------------------------------------------------------------------------------------------
// Automated validation run. A timer-driven sequence that issues exactly the same calls as the manual commands
// (Scenario.Load / Validation.FailNextResumeStart / Scenario.Resolve local execute / InterruptFixture / Reset) and
// then checks the resulting state. It waits for the NPC to be idle instead of failing on ambient activities.
// ---------------------------------------------------------------------------------------------------------

void UNPCAutonomyComponent::GetPlanPoolValidationIdleBlockers(
	bool bNeedServiceAllowed, TArray<FString>& OutBlockers, bool bNeedEmptyPool) const
{
	if (!bAutonomyEnabled)
	{
		OutBlockers.Add(TEXT("autonomy_disabled"));
	}
	if (!ServiceManager || !MaidNPCActor || !ActionQueueComponent)
	{
		OutBlockers.Add(TEXT("autonomy_references_missing"));
		return;
	}
	if (bActivityRunning)
	{
		OutBlockers.Add(FString::Printf(TEXT("activity_running:%s"), *CurrentActivityID));
	}
	if (ActivePlan.Status != ENPCAutonomyPlanStatus::None)
	{
		OutBlockers.Add(TEXT("active_plan_present"));
	}
	if (bNeedEmptyPool && !SuspendedPlans.IsEmpty())
	{
		OutBlockers.Add(FString::Printf(TEXT("pool_not_empty:%d"), SuspendedPlans.Num()));
	}
	if (bDecisionPending || bAppraisalPending || bAwaitingEmbodiedResponse)
	{
		OutBlockers.Add(TEXT("decision_appraisal_or_response_pending"));
	}
	if (bSeatInvitationApproachInProgress || bSeatInvitationPending)
	{
		OutBlockers.Add(TEXT("seat_invitation_in_progress"));
	}
	if (ActionQueueComponent->bIsRunningQueue)
	{
		OutBlockers.Add(TEXT("action_queue_running"));
	}
	if (bNeedServiceAllowed && !IsServiceStateAutonomyAllowed(ServiceManager->CurrentState))
	{
		OutBlockers.Add(TEXT("service_state_blocks_autonomy"));
	}
}

bool UNPCAutonomyComponent::StartPlanPoolValidationAuto(TArray<FString>& OutLines, EPlanPoolValidationRun Run)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		OutLines.Add(TEXT("rejected: no world"));
		return false;
	}
	if (bPlanPoolValidationAutoRunning || bPlanArbitrationAutoRunning || bPlanArbitrationExecuteAutoRunning || bPlanArbitrationBatchRunning)
	{
		OutLines.Add(TEXT("rejected: an automated run is already in progress (Cafe.PlanPool.Validation.AbortAuto to stop it)"));
		return false;
	}
	if (!PlanPoolExperimentScenarioId.IsEmpty() || bPlanPoolExperimentFrozen
		|| bPlanPoolValidationFrozen || !PlanPoolValidationPlanIDs.IsEmpty() || bValidationFailNextResumeStart)
	{
		OutLines.Add(TEXT("rejected: a scenario or validation state is active; run Cafe.PlanPool.Scenario.Reset / Cafe.PlanPool.Validation.Reset first"));
		return false;
	}
	if (!SuspendedPlans.IsEmpty())
	{
		OutLines.Add(FString::Printf(TEXT("rejected: the pool holds %d plan(s) from normal play; the run only works on an empty pool"), SuspendedPlans.Num()));
		return false;
	}
	PlanPoolValidationAutoResults.Reset();
	bPlanPoolValidationAutoFailed = false;
	PlanPoolValidationRun = Run;
	PlanPoolTrialConversationPlanID = 0;
	PlanPoolValidationAutoStage = Run == EPlanPoolValidationRun::Regression ? 0 : (Run == EPlanPoolValidationRun::Continuity ? 20 : 30);
	PlanPoolValidationAutoStageStart = World->GetTimeSeconds();
	PlanPoolValidationAutoWake = 0.0;
	bPlanPoolValidationAutoRunning = true;
	World->GetTimerManager().SetTimer(
		PlanPoolValidationAutoTimer,
		this,
		&UNPCAutonomyComponent::TickPlanPoolValidationAuto,
		0.5f,
		true);
	if (Run == EPlanPoolValidationRun::PlayerInterruptions)
	{
		OutLines.Add(TEXT("manual interruption validation started: wait for each work prompt, then send a message asking the NPC to stop. Do not place an order."));
	}
	else if (Run == EPlanPoolValidationRun::SimulatedInterruptions)
	{
		OutLines.Add(TEXT("simulated dialogue interruptions: keep the player still. The test sends two stop signals through the normal dialogue handlers without calling the API."));
	}
	else if (Run != EPlanPoolValidationRun::Comparison)
	{
		OutLines.Add(Run == EPlanPoolValidationRun::Continuity
			? TEXT("continuity validation started: run both local recovery trajectories (no API calls). Keep the player still. Watch for the final PASS/FAIL.")
			: TEXT("automated validation started: resume failure (incl. 5 s cooldown), then leisure / preference / task fixtures. Each step waits for an idle NPC (max 240 s per step). Results are printed at the end."));
	}
	return true;
}

bool UNPCAutonomyComponent::IsPlanPoolContinuityComparisonScenario(const FString& ScenarioId)
{
	return ScenarioId == PlanPoolExperiment::ContinuityComparison || ScenarioId == PlanPoolExperiment::SuppliesComparison;
}

int32 UNPCAutonomyComponent::GetLoadedFormalComparisonReplicate() const
{
	return bPlanPoolValidationAutoRunning && PlanPoolValidationRun == EPlanPoolValidationRun::Comparison
		&& !PlanPoolExperimentScenarioId.IsEmpty() && PlanPoolExperimentScenarioId == PlanPoolComparisonScenarioId
		? PlanPoolComparisonFormalReplicate : 0;
}

bool UNPCAutonomyComponent::StartPlanPoolContinuityComparison(
	const FString& Method, bool bCompareSupplies, bool bCancel, int32 FormalReplicate,
	const FString& Injection, TArray<FString>& OutLines)
{
	if (FormalReplicate < 0 || FormalReplicate > 10
		|| (Method != TEXT("local") && Method != TEXT("llm") && Method != TEXT("hybrid"))
		|| (!Injection.IsEmpty() && (Method == TEXT("local")
			|| (Injection != TEXT("valid") && Injection != TEXT("unknown_plan")))))
	{
		OutLines.Add(TEXT("usage: Cafe.PlanPool.Continuity.Compare <local|llm|hybrid> [supplies] [cancel] [formal <1-10>] [valid|unknown_plan (injected)]"));
		return false;
	}
	if (!ServiceManager || ServiceManager->CurrentState != ECafeServiceState::Idle)
	{
		OutLines.Add(TEXT("comparison requires idle service; restart PIE and do not approach the NPC"));
		return false;
	}
	if (!StartPlanPoolValidationAuto(OutLines, EPlanPoolValidationRun::Comparison))
	{
		return false;
	}
	PlanPoolComparisonMethod = Method;
	PlanPoolComparisonInjection = Injection;
	PlanPoolComparisonScenarioId = bCompareSupplies ? PlanPoolExperiment::SuppliesComparison : PlanPoolExperiment::ContinuityComparison;
	bPlanPoolComparisonCancel = bCancel;
	PlanPoolComparisonFormalReplicate = FormalReplicate;
	PlanPoolValidationAutoStage = 0;
	OutLines.Add(FString::Printf(TEXT("comparison started: %s%s%s%s%s; keep the player still until comparison finished"),
		*Method, bCompareSupplies ? TEXT(" supplies") : TEXT(""), bCancel ? TEXT(" cancel") : TEXT(""),
		FormalReplicate > 0 ? *FString::Printf(TEXT(" formal %d"), FormalReplicate) : TEXT(""),
		Injection.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" (injected:%s)"), *Injection)));
	return true;
}

void UNPCAutonomyComponent::TickPlanPoolContinuityComparison(double Now)
{
	auto Finish = [this](const FString& Reason)
	{
		const FString Detail = FString::Printf(TEXT("%s; completed=%d; still_suspended=%d"),
			*Reason, PlanPoolExperimentCompletedGoals.Num(), SuspendedPlans.Num());
		RecordPlanPoolExperimentEvent(TEXT("plan_pool_comparison_finished"), nullptr, PlanPoolComparisonMethod, Detail, 0.0);
		UE_LOG(LogTemp, Display, TEXT("[PlanPoolComparison] comparison finished: %s %s"), *PlanPoolComparisonMethod, *Detail);
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(-1, 20.0f, FColor::Cyan,
				FString::Printf(TEXT("Comparison finished: %s (%s)"), *PlanPoolComparisonMethod, *Detail));
		}
		AbortPlanPoolValidationAuto(TEXT("comparison_finished"));
	};

	if (!ServiceManager || ServiceManager->CurrentState != ECafeServiceState::Idle)
	{
		Finish(TEXT("service_changed"));
		return;
	}
	if (Now - PlanPoolValidationAutoStageStart > 120.0)
	{
		Finish(TEXT("checkpoint_timeout"));
		return;
	}
	TArray<FString> Lines;
	GetPlanPoolValidationIdleBlockers(true, Lines, PlanPoolValidationAutoStage == 0);
	if (!Lines.IsEmpty() || bPlanPoolArbitrationPending)
	{
		return;
	}
	if (PlanPoolValidationAutoStage == 0)
	{
		using namespace PlanPoolExperiment;
		if (PlanPoolComparisonFormalReplicate > 0)
		{
			const FVector NPCPosition = MaidNPCActor->GetActorLocation();
			if (FVector::DistSquared(NPCPosition, FormalNPCStart) > FMath::Square(FormalNPCStartTolerance))
			{
				TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
				Payload->SetStringField(TEXT("reason"), TEXT("formal_start_position_mismatch"));
				Payload->SetStringField(TEXT("scenario_id"), PlanPoolComparisonScenarioId);
				Payload->SetStringField(TEXT("mode"), PlanPoolComparisonMethod);
				Payload->SetNumberField(TEXT("formal_replicate"), PlanPoolComparisonFormalReplicate);
				Payload->SetBoolField(TEXT("cancel"), bPlanPoolComparisonCancel);
				Payload->SetStringField(TEXT("npc_location"), NPCPosition.ToString());
				RecordResearchEvent(TEXT("plan_pool_comparison_preflight_rejected"), Payload);
				Finish(FString::Printf(TEXT("formal_start_position_mismatch: NPC at %s; expected within %.0f cm of %s; restart PIE"),
					*NPCPosition.ToString(), FormalNPCStartTolerance, *FormalNPCStart.ToString()));
				return;
			}
		}
		if (!LoadPlanPoolExperimentScenario(PlanPoolComparisonScenarioId, 1234, true, Lines))
		{
			Finish(FString::Join(Lines, TEXT("; ")));
			return;
		}
	}
	else if (SuspendedPlans.IsEmpty() || PlanPoolExperimentCompletedGoals.Num() < PlanPoolValidationAutoStage)
	{
		Finish(SuspendedPlans.IsEmpty() ? TEXT("pool_empty") : TEXT("no_completed_action_to_advance"));
		return;
	}

	Lines.Reset();
	const bool bAccepted = PlanPoolComparisonMethod == TEXT("local")
		? ResolvePlanPoolExperimentLocal(true, Lines)
		: StartPlanPoolArbitration(PlanPoolComparisonMethod == TEXT("hybrid"), true, PlanPoolComparisonInjection, Lines);
	if (!bAccepted)
	{
		Finish(FString::Join(Lines, TEXT("; ")));
		return;
	}
	++PlanPoolValidationAutoStage;
	PlanPoolValidationAutoStageStart = Now;
}

void UNPCAutonomyComponent::AbortPlanPoolValidationAuto(const TCHAR* Reason)
{
	if (!bPlanPoolValidationAutoRunning)
	{
		return;
	}
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(PlanPoolValidationAutoTimer);
	}
	bPlanPoolValidationAutoRunning = false;
	TArray<FString> Discard;
	if (!PlanPoolExperimentScenarioId.IsEmpty())
	{
		ResetPlanPoolExperiment(Discard);
	}
	if (bPlanPoolValidationFrozen || !PlanPoolValidationPlanIDs.IsEmpty() || bValidationFailNextResumeStart)
	{
		ResetPlanPoolValidation(Discard);
	}
	UE_LOG(LogTemp, Warning, TEXT("[PlanPoolValidation] auto: aborted (%s); scenario and validation state cleaned up"), Reason);
}

void UNPCAutonomyComponent::TickPlanPoolValidationAuto()
{
	UWorld* World = GetWorld();
	if (!World || !bPlanPoolValidationAutoRunning)
	{
		AbortPlanPoolValidationAuto(TEXT("world_missing"));
		return;
	}
	const double Now = World->GetTimeSeconds();
	if (PlanPoolValidationRun == EPlanPoolValidationRun::Comparison)
	{
		TickPlanPoolContinuityComparison(Now);
		return;
	}
	constexpr double IdleTimeoutSeconds = 240.0;
	constexpr int32 ScenarioSeed = 1234;
	const int32 PlanID = 9001;

	auto Log = [](const FString& Text)
	{
		UE_LOG(LogTemp, Warning, TEXT("[PlanPoolValidation] auto: %s"), *Text);
	};
	auto Record = [this, &Log](const TCHAR* Name, const TCHAR* Verdict, const FString& Detail)
	{
		if (FCString::Strcmp(Verdict, TEXT("FAIL")) == 0)
		{
			bPlanPoolValidationAutoFailed = true;
		}
		const FString Line = FString::Printf(TEXT("%-34s %-8s %s"), Name, Verdict, *Detail);
		PlanPoolValidationAutoResults.Add(Line);
		Log(Line);
	};
	auto Next = [this, Now](int32 Stage)
	{
		PlanPoolValidationAutoStage = Stage;
		PlanPoolValidationAutoStageStart = Now;
	};
	auto IsTrialAwaitingDialogue = [this, Now]()
	{
		const ULLMClient* Client = PlanPoolValidationRun == EPlanPoolValidationRun::PlayerInterruptions
			? ULLMClient::GetMostRecentInteractiveClient() : nullptr;
		return Now < InteractiveRequestPendingUntilWorldTime || (Client && Client->IsInteractiveRequestPending());
	};
	auto CheckCompletedContext = [this](bool bWaterComplete, bool bCounterComplete)
	{
		const int32 ExpectedCount = static_cast<int32>(bWaterComplete) + static_cast<int32>(bCounterComplete);
		for (bool bHybrid : { false, true })
		{
			FNPCPlanArbitrationRequest Probe;
			Probe.bScoresProvided = bHybrid;
			BuildPlanArbitrationContext(Probe);
			TSharedPtr<FJsonObject> Root;
			if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Probe.ContextJson), Root) || !Root.IsValid())
			{
				return false;
			}
			const TSharedPtr<FJsonObject>* WorldFacts = nullptr;
			if (Root->HasField(TEXT("completed_plans"))
				|| !Root->TryGetObjectField(TEXT("world"), WorldFacts) || !WorldFacts || !WorldFacts->IsValid())
			{
				return false;
			}
			const TArray<TSharedPtr<FJsonValue>>* Completed = nullptr;
			if (ExpectedCount == 0)
			{
				if ((*WorldFacts)->HasField(TEXT("completed_goals"))) { return false; }
				continue;
			}
			if (!(*WorldFacts)->TryGetArrayField(TEXT("completed_goals"), Completed) || !Completed || Completed->Num() != ExpectedCount
				|| (bWaterComplete && Probe.Gates.Contains(PlanPoolExperiment::ContinuityWaterID))
				|| (bCounterComplete && Probe.Gates.Contains(PlanPoolExperiment::ContinuityCounterID)))
			{
				return false;
			}
			const int32 WaterIndex = bWaterComplete ? 0 : INDEX_NONE;
			const int32 CounterIndex = bCounterComplete ? ExpectedCount - 1 : INDEX_NONE;
			for (int32 Index = 0; Index < Completed->Num(); ++Index)
			{
				FString Goal;
				if (!(*Completed)[Index]->TryGetString(Goal)
					|| !((Index == WaterIndex && Goal == TEXT("Finish watering"))
						|| (Index == CounterIndex && Goal == TEXT("Finish organizing the counter"))))
				{
					return false;
				}
			}
		}
		return true;
	};
	// 1 = idle, 0 = keep waiting, -1 = timed out (already recorded as SKIPPED).
	auto WaitIdle = [this, Now, &Record](const TCHAR* Name, bool bNeedService) -> int32
	{
		TArray<FString> Blockers;
		GetPlanPoolValidationIdleBlockers(bNeedService, Blockers);
		if (Blockers.IsEmpty())
		{
			return 1;
		}
		if (Now - PlanPoolValidationAutoStageStart > IdleTimeoutSeconds)
		{
			Record(Name, TEXT("SKIPPED"), FString::Printf(TEXT("NPC never became idle: %s"), *FString::Join(Blockers, TEXT("; "))));
			return -1;
		}
		return 0;
	};

	TArray<FString> Lines;
	const int32 Stage = PlanPoolValidationAutoStage;
	switch (Stage)
	{
	case 0: // load resume_failure_single
	{
		const int32 Idle = WaitIdle(TEXT("resume_failure (all)"), true);
		if (Idle == 0)
		{
			return;
		}
		if (Idle < 0)
		{
			Next(6);
			return;
		}
		if (!LoadPlanPoolExperimentScenario(TEXT("resume_failure_single"), ScenarioSeed, true, Lines))
		{
			Record(TEXT("resume_failure: load"), TEXT("FAIL"), FString::Join(Lines, TEXT(" | ")));
			Next(6);
			return;
		}
		Next(1);
		return;
	}
	case 1: // arm the one-shot flag
	{
		if (!ArmValidationFailNextResumeStart(Lines))
		{
			Record(TEXT("resume_failure: arm flag"), TEXT("FAIL"), FString::Join(Lines, TEXT(" | ")));
			Next(5);
			return;
		}
		Next(2);
		return;
	}
	case 2: // first execute must fail through the production path
	{
		ResolvePlanPoolExperimentLocal(true, Lines);
		const int32 Index = FindSuspendedPlanIndexByID(PlanID);
		if (!SuspendedPlans.IsValidIndex(Index))
		{
			Record(TEXT("resume_failure: first execute"), TEXT("FAIL"), TEXT("plan #9001 missing from the pool after execute"));
			Next(5);
			return;
		}
		const FNPCSuspendedPlan& Plan = SuspendedPlans[Index];
		const double Wait = Plan.RetryNotBeforeWorldTime - Now;
		const bool bOk = Plan.ResumeAttemptCount == 1 && Plan.ResumeFailureCount == 1 && Plan.ResumeCount == 0
			&& Plan.LastGate == ENPCPlanGate::Blocked
			&& Plan.LastGateReason.Contains(TEXT("resume_retry_cooldown"))
			&& Wait > 4.0 && Wait < 5.3
			&& ActivePlan.Status == ENPCAutonomyPlanStatus::None && !bActivityRunning;
		Record(
			TEXT("resume_failure: first execute"),
			bOk ? TEXT("PASS") : TEXT("FAIL"),
			FString::Printf(
				TEXT("attempt=%d failure=%d resume=%d gate=%s reason=%s retry_in=%.1fs (expect 1/1/0 blocked resume_retry_cooldown ~5s)"),
				Plan.ResumeAttemptCount,
				Plan.ResumeFailureCount,
				Plan.ResumeCount,
				*GetPlanGateName(Plan.LastGate),
				*Plan.LastGateReason,
				Wait));
		PlanPoolValidationAutoWake = Plan.RetryNotBeforeWorldTime + 0.3;
		Next(3);
		return;
	}
	case 3: // second execute inside the cooldown must not attempt the plan again
	{
		const int32 BeforeIndex = FindSuspendedPlanIndexByID(PlanID);
		const int32 BeforeAttempt = SuspendedPlans.IsValidIndex(BeforeIndex) ? SuspendedPlans[BeforeIndex].ResumeAttemptCount : -1;
		const int32 BeforeFailure = SuspendedPlans.IsValidIndex(BeforeIndex) ? SuspendedPlans[BeforeIndex].ResumeFailureCount : -1;
		const bool bInsideCooldown = Now < PlanPoolValidationAutoWake - 0.3;
		ResolvePlanPoolExperimentLocal(true, Lines);
		const int32 AfterIndex = FindSuspendedPlanIndexByID(PlanID);
		const bool bPresent = SuspendedPlans.IsValidIndex(AfterIndex);
		const bool bOk = bInsideCooldown && bPresent
			&& SuspendedPlans[AfterIndex].ResumeAttemptCount == BeforeAttempt
			&& SuspendedPlans[AfterIndex].ResumeFailureCount == BeforeFailure
			&& ActivePlan.Status == ENPCAutonomyPlanStatus::None && !bActivityRunning;
		Record(
			TEXT("resume_failure: execute in cooldown"),
			bOk ? TEXT("PASS") : TEXT("FAIL"),
			FString::Printf(
				TEXT("inside_cooldown=%s attempt %d->%d failure %d->%d activity_started=%s"),
				bInsideCooldown ? TEXT("yes") : TEXT("NO(timing)"),
				BeforeAttempt,
				bPresent ? SuspendedPlans[AfterIndex].ResumeAttemptCount : -1,
				BeforeFailure,
				bPresent ? SuspendedPlans[AfterIndex].ResumeFailureCount : -1,
				bActivityRunning ? TEXT("YES") : TEXT("no")));
		Next(4);
		return;
	}
	case 4: // after the cooldown the plan starts normally
	{
		if (Now < PlanPoolValidationAutoWake)
		{
			return;
		}
		ResolvePlanPoolExperimentLocal(true, Lines);
		const bool bOk = bActivityRunning && CurrentActivityID.Equals(TEXT("check_supplies"), ESearchCase::IgnoreCase)
			&& ActivePlanResumeAttemptCount == 2 && ActivePlanResumeFailureCount == 1 && ActivePlanResumeCount == 1;
		Record(
			TEXT("resume_failure: execute after cooldown"),
			bOk ? TEXT("PASS") : TEXT("FAIL"),
			FString::Printf(
				TEXT("attempt=%d failure=%d resume=%d activity=%s (expect 2/1/1 check_supplies)"),
				ActivePlanResumeAttemptCount,
				ActivePlanResumeFailureCount,
				ActivePlanResumeCount,
				bActivityRunning ? *CurrentActivityID : TEXT("none")));
		Next(5);
		return;
	}
	case 5: // leave the scenario; the resumed check_supplies is allowed to finish
	{
		TArray<FString> ResetLines;
		ResetPlanPoolExperiment(ResetLines);
		Next(6);
		return;
	}
	case 6: case 8: case 10: // leisure / preference / task fixtures
	{
		static const TCHAR* Kinds[] = { TEXT("leisure"), TEXT("preference"), TEXT("task") };
		const TCHAR* Kind = Kinds[(Stage - 6) / 2];
		const FString Name = FString::Printf(TEXT("interrupt fixture: %s"), Kind);
		const int32 Idle = WaitIdle(*Name, false);
		if (Idle == 0)
		{
			return;
		}
		if (Idle < 0)
		{
			Next(Stage + 1);
			return;
		}
		const bool bRan = RunValidationInterruptFixture(Kind, Lines);
		const bool bMatches = bRan && Lines.ContainsByPredicate([](const FString& Line)
		{
			return Line.Contains(TEXT("observed matches expectation: yes"));
		});
		FString Summary;
		for (const FString& Line : Lines)
		{
			if (Line.StartsWith(TEXT("fixture kind=")) || Line.StartsWith(TEXT("rejected")))
			{
				Summary = Line;
			}
		}
		Record(*Name, bMatches ? TEXT("PASS") : TEXT("FAIL"), Summary);
		Next(Stage + 1);
		return;
	}
	case 7: case 9: case 11:
	{
		TArray<FString> ResetLines;
		ResetPlanPoolValidation(ResetLines);
		Next(Stage + 1);
		return;
	}
	case 12: // Progress changes the production score without changing gates or the age/commitment.
	{
		const int32 Idle = WaitIdle(TEXT("unified progress scoring"), true);
		if (Idle <= 0)
		{
			if (Idle < 0) { Next(13); }
			return;
		}
		if (!LoadPlanPoolExperimentScenario(TEXT("progress_scoring"), ScenarioSeed, true, Lines))
		{
			Record(TEXT("unified progress scoring"), TEXT("FAIL"), FString::Join(Lines, TEXT("; ")));
			Next(13);
			return;
		}
		FNPCPlanPoolLocalDecision Decision;
		ComputePlanPoolLocalDecision(Decision);
		const auto Find = [&Decision](int32 ID)
		{
			return Decision.Candidates.FindByPredicate([ID](const FNPCPlanPoolCandidateResult& C) { return C.PlanID == ID; });
		};
		const FNPCPlanPoolCandidateResult* Zero = Find(PlanID);
		const FNPCPlanPoolCandidateResult* Third = Find(PlanID + 1);
		const FNPCPlanPoolCandidateResult* Half = Find(PlanID + 2);
		const double Age = FMath::Max(World->GetTimeSeconds() - PlanPoolExperimentLoadedWorldTime, 0.0);
		const float Decay = FMath::Pow(0.5f, static_cast<float>(Age) / FMath::Max(PlanConcernHalfLifeSeconds, 1.0f));
		const float ProgressWeight = FMath::Max(PlanProgressBonus, 0.0f);
		const auto Expected = [this, Decay, ProgressWeight](float Progress)
		{
			return FMath::Clamp((PlanBaseConcernMedium + ProgressWeight * Progress) * Decay, 0.0f, 100.0f);
		};
		const bool bMatches = Zero && Third && Half
			&& FMath::IsNearlyEqual(Zero->Score, Expected(0.0f), 0.05f)
			&& FMath::IsNearlyEqual(Third->Score, Expected(1.0f / 3.0f), 0.05f)
			&& FMath::IsNearlyEqual(Half->Score, Expected(0.5f), 0.05f);
		Record(TEXT("unified progress scoring"), bMatches ? TEXT("PASS") : TEXT("FAIL"),
			FString::Printf(TEXT("scores at 0%%/33%%/50%%: %.2f / %.2f / %.2f"), Zero ? Zero->Score : -1.0f,
				Third ? Third->Score : -1.0f, Half ? Half->Score : -1.0f));
		Lines.Reset();
		ResetPlanPoolExperiment(Lines);
		Next(13);
		return;
	}
	case 20: case 23: // Load two already-suspended plans; evaluate genuine starts and finishes below.
	{
		using namespace PlanPoolExperiment;
		const bool bWaterSatisfied = Stage == 23;
		const TCHAR* Scenario = bWaterSatisfied ? ContinuityInvalid : ContinuityBoth;
		const int32 Idle = WaitIdle(Scenario, true);
		if (Idle <= 0)
		{
			if (Idle < 0) { Next(Stage + 3); }
			return;
		}
		if (!LoadPlanPoolExperimentScenario(Scenario, ScenarioSeed, true, Lines))
		{
			Record(Scenario, TEXT("FAIL"), FString::Join(Lines, TEXT("; ")));
			Next(Stage + 3);
			return;
		}
		const AWaterablePlantActor* Plant = FindPlant(World, ContinuityPlant);
		Lines.Reset();
		const bool bResolved = ResolvePlanPoolExperimentLocal(true, Lines);
		const int32 ExpectedActive = bWaterSatisfied ? ContinuityCounterID : ContinuityWaterID;
		const int32 ExpectedRetained = bWaterSatisfied ? 0 : ContinuityCounterID;
		const bool bPoolMatches = ExpectedRetained == 0
			? SuspendedPlans.IsEmpty()
			: SuspendedPlans.Num() == 1 && SuspendedPlans[0].PlanID == ExpectedRetained;
		const bool bInvalidDiscarded = !bWaterSatisfied || (Plant && !Plant->NeedsWater()
			&& Lines.ContainsByPredicate([](const FString& Line) { return Line.Contains(TEXT("invalid(target_no_longer_needs_water)")); }));
		const bool bPassed = bResolved && bActivityRunning && ActivePlanID == ExpectedActive && bPoolMatches && bInvalidDiscarded;
		Record(bWaterSatisfied ? TEXT("satisfied: discard water, start counter") : TEXT("both: start water, keep counter"),
			bPassed ? TEXT("PASS") : TEXT("FAIL"), FString::Join(Lines, TEXT(" | ")));
		Record(TEXT("completion context excludes uncompleted plans"),
			CheckCompletedContext(false, false) ? TEXT("PASS") : TEXT("FAIL"),
			bWaterSatisfied ? TEXT("prior scenario reset; watering invalidated; counter only started") : TEXT("watering only started"));
		if (!bPassed)
		{
			Lines.Reset();
			ResetPlanPoolExperiment(Lines);
		}
		Next(Stage + (bPassed ? 1 : 3));
		return;
	}
	case 21: case 22: case 24: // Wait for the real activity/plan completion, not just disappearance of an ID.
	{
		using namespace PlanPoolExperiment;
		const bool bFirstOfBoth = Stage == 21;
		const bool bWaterSatisfied = Stage == 24;
		const int32 NextFixture = bWaterSatisfied ? 26 : 23;
		const bool bBusy = bActivityRunning || ActivePlan.Status != ENPCAutonomyPlanStatus::None
			|| (ActionQueueComponent && ActionQueueComponent->bIsRunningQueue);
		if (bBusy && Now - PlanPoolValidationAutoStageStart < 120.0)
		{
			return;
		}
		const AWaterablePlantActor* Plant = FindPlant(World, ContinuityPlant);
		const bool bWaterComplete = PlanPoolExperimentCompletedGoals.Contains(ContinuityWaterID);
		const bool bCounterComplete = PlanPoolExperimentCompletedGoals.Contains(ContinuityCounterID);
		const bool bPassed = !bBusy && Plant && !Plant->NeedsWater() && (bFirstOfBoth
			? bWaterComplete && !bCounterComplete && SuspendedPlans.Num() == 1 && SuspendedPlans[0].PlanID == ContinuityCounterID
			: bCounterComplete && bWaterComplete == !bWaterSatisfied && SuspendedPlans.IsEmpty());
		const FString Detail = FString::Printf(TEXT("water_completed=%d counter_completed=%d pool=%d plant_needs_water=%d busy=%d"),
			bWaterComplete, bCounterComplete, SuspendedPlans.Num(), Plant ? Plant->NeedsWater() : -1, bBusy);
		Record(bFirstOfBoth ? TEXT("both: watering completed") : (bWaterSatisfied
			? TEXT("satisfied: only counter completed") : TEXT("both: second plan completed")),
			bPassed ? TEXT("PASS") : TEXT("FAIL"), Detail);
		Record(TEXT("completion context contains only finished plans"),
			CheckCompletedContext(!bWaterSatisfied, !bFirstOfBoth) ? TEXT("PASS") : TEXT("FAIL"),
			FString::Printf(TEXT("llm and hybrid: water=%d counter=%d"), !bWaterSatisfied, !bFirstOfBoth));
		RecordPlanPoolExperimentEvent(TEXT("plan_pool_continuity_checkpoint"), nullptr, TEXT("execute"), Detail, 0.0);
		if (bPassed && bFirstOfBoth)
		{
			const bool bResumed = ResolvePlanPoolExperimentLocal(true, Lines)
				&& bActivityRunning && ActivePlanID == ContinuityCounterID && SuspendedPlans.IsEmpty();
			Record(TEXT("both: resume counter without reset"), bResumed ? TEXT("PASS") : TEXT("FAIL"), FString::Join(Lines, TEXT(" | ")));
			if (bResumed)
			{
				Next(22);
				return;
			}
		}
		Lines.Reset();
		ResetPlanPoolExperiment(Lines);
		Next(NextFixture);
		return;
	}
	case 30: case 32: // Start a real foreground action, leaving any earlier suspended plan alone.
	{
		using namespace PlanPoolExperiment;
		const bool bFirst = Stage == 30;
		if (bFirst)
		{
			const int32 Idle = WaitIdle(ContinuityInterruptions, true);
			if (Idle == 0) { return; }
			if (Idle < 0) { Next(37); return; }
			if (!LoadPlanPoolExperimentScenario(ContinuityInterruptions, ScenarioSeed, true, Lines))
			{
				Record(TEXT("load live interruption trial"), TEXT("FAIL"), FString::Join(Lines, TEXT(" | ")));
				Next(37);
				return;
			}
		}
		if (!bFirst && (!CanRunAutonomy() || IsTrialAwaitingDialogue())
			&& Now - PlanPoolValidationAutoStageStart < 20.0)
		{
			return;
		}
		Lines.Reset();
		const bool bStarted = (bFirst ? SuspendedPlans.IsEmpty()
			: SuspendedPlans.Num() == 1 && SuspendedPlans[0].PlanID == ContinuityWaterID)
			&& StartPlanPoolInterruptTrialActivity(bFirst ? 1 : 2, Lines);
		if (!bStarted)
		{
			Record(bFirst ? TEXT("start foreground watering") : TEXT("start counter while water is suspended"),
				TEXT("FAIL"), FString::Join(Lines, TEXT(" | ")));
			ResetPlanPoolExperiment(Lines);
			Next(37);
			return;
		}
		PlanPoolValidationAutoWake = 0.0;
		Next(Stage + 1);
		return;
	}
	case 31: case 33: // Wait for real work and use the same dialogue handlers as normal play.
	{
		using namespace PlanPoolExperiment;
		const bool bFirst = Stage == 31;
		const bool bManual = PlanPoolValidationRun == EPlanPoolValidationRun::PlayerInterruptions;
		const int32 ExpectedPlanID = bFirst ? ContinuityWaterID : ContinuityCounterID;
		const TCHAR* Label = bFirst ? TEXT("first interruption preserved watering") : TEXT("second interruption kept both plans");
		const int32 Index = FindSuspendedPlanIndexByID(ExpectedPlanID);
		if (SuspendedPlans.IsValidIndex(Index))
		{
			const FNPCSuspendedPlan& Suspended = SuspendedPlans[Index];
			const bool bDialogueStop = Suspended.InterruptionReason == TEXT("player_interaction")
				|| Suspended.InterruptionReason == TEXT("embodied_response_stop")
				|| Suspended.InterruptionReason == TEXT("embodied_response_transition");
			const int32 EarlierIndex = FindSuspendedPlanIndexByID(ContinuityWaterID);
			const bool bEarlierPlanKept = bFirst || (SuspendedPlans.IsValidIndex(EarlierIndex)
				&& SuspendedPlans[EarlierIndex].UnfinishedWaterPlantID == ContinuityPlant
				&& SuspendedPlans[EarlierIndex].Plan.InterruptedStepProgress > 0.0f
				&& SuspendedPlans[EarlierIndex].ResumeCount == 0);
			const bool bPassed = bDialogueStop && PlanPoolTrialConversationPlanID == ExpectedPlanID
				&& SuspendedPlans.Num() == (bFirst ? 1 : 2) && bEarlierPlanKept
				&& Suspended.Plan.InterruptedStepProgress > 0.0f
				&& (!bFirst || Suspended.UnfinishedWaterPlantID == ContinuityPlant)
				&& ActivePlan.Status == ENPCAutonomyPlanStatus::None;
			const FString Detail = FString::Printf(TEXT("plan_id=%d reason=%s conversation_plan_id=%d progress=%.3f pool=%d"),
				ExpectedPlanID, *Suspended.InterruptionReason, PlanPoolTrialConversationPlanID,
				Suspended.Plan.InterruptedStepProgress, SuspendedPlans.Num());
			Record(Label, bPassed ? TEXT("PASS") : TEXT("FAIL"), Detail);
			RecordPlanPoolExperimentEvent(TEXT("plan_pool_continuity_interruption_observed"), nullptr,
				bManual ? TEXT("manual") : TEXT("auto"), Detail, 0.0);
			if (!bPassed)
			{
				ResetPlanPoolExperiment(Lines);
			}
			Next(bPassed ? Stage + 1 : 37);
			return;
		}
		if (ActivePlanID != ExpectedPlanID || !bActivityRunning || Now - PlanPoolValidationAutoStageStart > 120.0)
		{
			Record(Label, TEXT("FAIL"), TEXT("work ended or timed out without the expected dialogue suspension; retry the trial"));
			ResetPlanPoolExperiment(Lines);
			Next(37);
			return;
		}
		const bool bWorkStarted = bFirst ? WateringAddedMoisture >= 2.0f
			: ActionQueueComponent && ActionQueueComponent->GetAutonomyWorkProgress() >= 0.10f;
		if (bWorkStarted && PlanPoolValidationAutoWake == 0.0)
		{
			PlanPoolValidationAutoWake = Now;
			const FString Prompt = bFirst ? TEXT("1/2 Watering: ask her to stop now.")
				: TEXT("2/2 Organizing the counter: ask her to stop now.");
			if (bManual)
			{
				Log(Prompt);
				if (GEngine) { GEngine->AddOnScreenDebugMessage(-1, 8.0f, FColor::Cyan, Prompt); }
			}
			else
			{
				HandleInteractiveLLMRequestStarted();
				bPendingPlayerSpeechStartle = false; // This test controls interruption, not the random startle reaction.
				FNPCEmbodiedResponseSignal Signal;
				Signal.BaseActionPolicy = TEXT("stop");
				Signal.Reason = TEXT("continuity_validation_simulated_reply");
				HandleEmbodiedResponseRequested(Signal);
			}
		}
		return;
	}
	case 34: case 35: case 36:
	{
		using namespace PlanPoolExperiment;
		const bool bInitialRecovery = Stage == 34;
		const bool bBothDone = Stage == 36;
		const bool bBusy = !CanRunAutonomy() || ActivePlan.Status != ENPCAutonomyPlanStatus::None
			|| IsTrialAwaitingDialogue();
		if (bBusy && Now - PlanPoolValidationAutoStageStart < 120.0) { return; }

		const bool bWaterComplete = PlanPoolExperimentCompletedGoals.Contains(ContinuityWaterID);
		const bool bCounterComplete = PlanPoolExperimentCompletedGoals.Contains(ContinuityCounterID);
		const AWaterablePlantActor* Plant = FindPlant(World, ContinuityPlant);
		const bool bValid = !bBusy && Plant && (bInitialRecovery
			? SuspendedPlans.Num() == 2 && Plant->NeedsWater()
			: bWaterComplete && !Plant->NeedsWater() && (bBothDone
				? bCounterComplete && SuspendedPlans.IsEmpty()
				: !bCounterComplete && SuspendedPlans.Num() == 1 && SuspendedPlans[0].PlanID == ContinuityCounterID));
		const TCHAR* Label = bInitialRecovery ? TEXT("recover water after two interruptions")
			: (bBothDone ? TEXT("both plans genuinely completed") : TEXT("recover retained counter after watering"));
		bool bPassed = bValid;
		if (bValid && !bBothDone)
		{
			if (bInitialRecovery)
			{
				// Normalize the service release after the scripted interactions; the dialogue did not have to say it.
				ReleaseSuspendedPlan(TEXT("continuity_validation_end_of_interactions"), 0.0f);
			}
			bPassed = ResolvePlanPoolExperimentLocal(true, Lines)
				&& bActivityRunning && ActivePlanID == (bInitialRecovery ? ContinuityWaterID : ContinuityCounterID);
		}
		const FString Detail = FString::Printf(TEXT("water_done=%d counter_done=%d pool=%d busy=%d %s"),
			bWaterComplete, bCounterComplete, SuspendedPlans.Num(), bBusy, *FString::Join(Lines, TEXT(" | ")));
		Record(Label, bPassed ? TEXT("PASS") : TEXT("FAIL"), Detail);
		RecordPlanPoolExperimentEvent(TEXT("plan_pool_continuity_checkpoint"), nullptr, TEXT("execute"), Detail, 0.0);
		if (!bPassed || bBothDone)
		{
			Lines.Reset();
			ResetPlanPoolExperiment(Lines);
			Next(37);
			return;
		}
		Next(Stage + 1);
		return;
	}
	default:
	{
		World->GetTimerManager().ClearTimer(PlanPoolValidationAutoTimer);
		bPlanPoolValidationAutoRunning = false;
		Log(TEXT("================ summary ================"));
		for (const FString& Line : PlanPoolValidationAutoResults)
		{
			Log(Line);
		}
		int32 Skipped = 0;
		for (const FString& Line : PlanPoolValidationAutoResults)
		{
			Skipped += Line.Contains(TEXT(" SKIPPED ")) ? 1 : 0;
		}
		const TCHAR* Overall = bPlanPoolValidationAutoFailed ? TEXT("FAIL") : (Skipped > 0 ? TEXT("INCOMPLETE") : TEXT("PASS"));
		const bool bInterruptionTrial = PlanPoolValidationRun == EPlanPoolValidationRun::PlayerInterruptions
			|| PlanPoolValidationRun == EPlanPoolValidationRun::SimulatedInterruptions;
		Log(FString::Printf(
			TEXT("overall: %s (checks=%d skipped=%d)"),
			Overall,
			PlanPoolValidationAutoResults.Num(),
			Skipped));
		RecordPlanPoolValidationEvent(
			bInterruptionTrial ? TEXT("plan_pool_continuity_interruptions_finished")
				: (PlanPoolValidationRun == EPlanPoolValidationRun::Continuity ? TEXT("plan_pool_continuity_validation_finished") : TEXT("plan_pool_validation_auto_finished")),
			FString::Join(PlanPoolValidationAutoResults, TEXT(" || ")));
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(
				-1,
				15.0f,
				bPlanPoolValidationAutoFailed ? FColor::Red : (Skipped > 0 ? FColor::Orange : FColor::Green),
				FString::Printf(TEXT("[PlanPoolValidation] %s finished: %s (see log)"),
					bInterruptionTrial ? TEXT("continuity interruptions")
						: (PlanPoolValidationRun == EPlanPoolValidationRun::Continuity ? TEXT("continuity validation") : TEXT("auto run")), Overall));
		}
		return;
	}
	}
}

void UNPCAutonomyComponent::GetPlanPoolScenarioSet(
	const FString& SetId,
	TArray<FString>& OutScenarioIds,
	FString& OutSetVersion) const
{
	OutScenarioIds.Reset();
	OutSetVersion.Reset();
	for (const PlanPoolExperiment::FFixture& Fixture : PlanPoolExperiment::GetFixtures())
	{
		if (Fixture.SetId.Equals(SetId, ESearchCase::IgnoreCase))
		{
			OutScenarioIds.Add(Fixture.Id);
			OutSetVersion = Fixture.SetVersion;
		}
	}
}

bool UNPCAutonomyComponent::GetPlanPoolScenarioInfo(
	const FString& ScenarioId,
	FString& OutSetId,
	FString& OutSetVersion,
	FString& OutUtterance) const
{
	const PlanPoolExperiment::FFixture* Fixture = PlanPoolExperiment::FindFixture(ScenarioId);
	if (!Fixture)
	{
		return false;
	}
	OutSetId = Fixture->SetId;
	OutSetVersion = Fixture->SetVersion.IsEmpty() ? FString(PlanPoolExperiment::ScenarioVersion) : Fixture->SetVersion;
	OutUtterance = Fixture->ContextNote;
	return true;
}
