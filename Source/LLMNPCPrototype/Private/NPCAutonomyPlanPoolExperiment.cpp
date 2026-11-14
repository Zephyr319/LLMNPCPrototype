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
#include "Math/RandomStream.h"
#include "NPCActionQueueComponent.h"
#include "WaterablePlantActor.h"

namespace PlanPoolExperiment
{
	const TCHAR* ScenarioVersion = TEXT("v1");
	constexpr int32 DefaultSeed = 1;
	constexpr int32 InjectedPlanIDBase = 9000;
	const TCHAR* DecayScaleVariable = TEXT("Cafe.Plant.DecayScale");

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
		FString WaterPlantID;
		bool bReleased = true;
		int32 ResumeCount = 0;
		int32 ResumeFailureCount = 0;
		ENPCPlanGate ExpectedGate = ENPCPlanGate::Ready;
	};

	struct FFixture
	{
		FString Id;
		FString Description;
		FString Expectation;
		FString ContextNote;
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
				Fixture.Description = TEXT("Three ready plans with clearly separated scores (task + unfinished watering vs. medium preference vs. low preference).");
				Fixture.Expectation = TEXT("local resumes the watering plan");
				Fixture.Plants = Plants(30.0f, 98.0f, 98.0f);
				Fixture.Plans.Add(MakePlan(1, TEXT("植物に水をやりたい"), { TEXT("water_flower") }, TEXT("medium"), 30.0f, ENPCPlanGate::Ready, TEXT("Plant_01")));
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
				Fixture.Requirement = TEXT("the customer must be in the service scene and standing (not seated at a table)");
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
				Fixture.Plans.Add(MakePlan(2, TEXT("カウンターを整理したい"), { TEXT("organize_counter_placeholder") }, TEXT("medium"), 20.0f, ENPCPlanGate::Ready));
				Result.Add(MoveTemp(Fixture));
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
			TEXT("  %s : %s Expect: %s%s"),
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
		FNPCSuspendedPlan Record;
		Record.PlanID = InjectedPlanIDBase + FixturePlan.Slot;
		Record.Plan.Goal = FixturePlan.Goal;
		Record.Plan.Steps = FixturePlan.Steps;
		Record.Plan.CurrentStepIndex = FixturePlan.StepIndex;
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
	PlanPoolExperimentScenarioVersion = ScenarioVersion;
	PlanPoolExperimentSeed = EffectiveSeed;
	PlanPoolExperimentLoadedWorldTime = Now;
	PlanPoolExperimentContextNote = Fixture->ContextNote;

	// 5. The scenario only means something if the production gates agree with its intent.
	FNPCPlanPoolLocalDecision Decision;
	ComputePlanPoolLocalDecision(Decision);
	const double ComputeMilliseconds = (FPlatformTime::Seconds() - LoadStartSeconds) * 1000.0;
	TArray<FString> Mismatches;
	for (const FFixturePlan& FixturePlan : Fixture->Plans)
	{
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
		PlanPoolExperimentInjectedPlanIDs.Num()));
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
	return true;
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
	const double StartSeconds = FPlatformTime::Seconds();
	FNPCPlanPoolLocalDecision Decision;
	ComputePlanPoolLocalDecision(Decision);
	const double ComputeMilliseconds = (FPlatformTime::Seconds() - StartSeconds) * 1000.0;
	AppendPlanPoolDecisionLines(Decision, Mode, ComputeMilliseconds, OutLines);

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
	if (PlanPoolExperimentScenarioId.IsEmpty() && !bPlanPoolExperimentFrozen)
	{
		OutLines.Add(TEXT("reset: no scenario loaded"));
		return false;
	}

	const FString ScenarioId = PlanPoolExperimentScenarioId;
	const bool bWasExecuted = bPlanPoolExperimentExecuted;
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

void UNPCAutonomyComponent::GetPlanPoolValidationIdleBlockers(bool bNeedServiceAllowed, TArray<FString>& OutBlockers) const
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
	if (!SuspendedPlans.IsEmpty())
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

bool UNPCAutonomyComponent::StartPlanPoolValidationAuto(TArray<FString>& OutLines)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		OutLines.Add(TEXT("rejected: no world"));
		return false;
	}
	if (bPlanPoolValidationAutoRunning)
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
	PlanPoolValidationAutoStage = 0;
	PlanPoolValidationAutoStageStart = World->GetTimeSeconds();
	PlanPoolValidationAutoWake = 0.0;
	bPlanPoolValidationAutoRunning = true;
	World->GetTimerManager().SetTimer(
		PlanPoolValidationAutoTimer,
		this,
		&UNPCAutonomyComponent::TickPlanPoolValidationAuto,
		0.5f,
		true);
	OutLines.Add(TEXT("automated validation started: resume failure (incl. 5 s cooldown), then leisure / preference / task fixtures. Each step waits for an idle NPC (max 240 s per step). Results are printed at the end."));
	return true;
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
		Log(FString::Printf(
			TEXT("overall: %s (checks=%d skipped=%d)"),
			bPlanPoolValidationAutoFailed ? TEXT("FAIL") : (Skipped > 0 ? TEXT("PASS with skipped steps") : TEXT("PASS")),
			PlanPoolValidationAutoResults.Num(),
			Skipped));
		RecordPlanPoolValidationEvent(
			TEXT("plan_pool_validation_auto_finished"),
			FString::Join(PlanPoolValidationAutoResults, TEXT(" || ")));
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(
				-1,
				15.0f,
				bPlanPoolValidationAutoFailed ? FColor::Red : FColor::Green,
				FString::Printf(TEXT("[PlanPoolValidation] auto run finished: %s (see log)"), bPlanPoolValidationAutoFailed ? TEXT("FAIL") : TEXT("PASS")));
		}
		return;
	}
	}
}
