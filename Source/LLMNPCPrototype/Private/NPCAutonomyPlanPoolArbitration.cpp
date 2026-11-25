// Copyright Epic Games, Inc. All Rights Reserved.

// Research-only plan-pool arbitration (D-009). Only reachable through a loaded plan-pool experiment scenario
// (Cafe.PlanPool.Scenario.Resolve llm|hybrid dryrun|execute, Cafe.PlanPool.Arbitration.Inject). The local hard
// gates stay authoritative: the model may only pick an outcome allowed by each plan's gate, Invalid plans are
// abandoned locally, and any same-context invalid / failed answer falls back to the local default. Stale answers
// never execute. Execute preflights the whole answer before moving, removing or starting any plan.

#include "NPCAutonomyComponent.h"

#include "Algo/Reverse.h"
#include "CafeTargetPointActor.h"
#include "FurnitureMarkerActor.h"
#include "TableMarkerActor.h"
#include "WaterablePlantActor.h"
#include "NPCMoveToTableComponent.h"
#include "EngineUtils.h"
#include "CafeServiceManagerActor.h"
#include "CafeWorldSnapshot.h"
#include "CafeWorldSnapshotSubsystem.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "HAL/PlatformTime.h"
#include "LLMClient.h"
#include "Misc/Crc.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NPCActionQueueComponent.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace PlanPoolArbitration
{
	constexpr int32 MaxCandidates = 3;
	constexpr const TCHAR* ContextRevision = TEXT("urgency_task_facts_v1");
	constexpr const TCHAR* FormalContextRevision = TEXT("formal_urgency_task_facts_v1");

	bool ParseOutcome(const FString& Text, ENPCPlanOutcome& OutOutcome)
	{
		const FString Name = Text.TrimStartAndEnd().ToLower();
		if (Name == TEXT("resume")) { OutOutcome = ENPCPlanOutcome::Resume; return true; }
		if (Name == TEXT("keep_suspended")) { OutOutcome = ENPCPlanOutcome::KeepSuspended; return true; }
		if (Name == TEXT("abandon")) { OutOutcome = ENPCPlanOutcome::Abandon; return true; }
		if (Name == TEXT("replan")) { OutOutcome = ENPCPlanOutcome::Replan; return true; }
		return false;
	}

	FString SerializeJson(const TSharedRef<FJsonObject>& Object)
	{
		FString Out;
		TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
		FJsonSerializer::Serialize(Object, Writer);
		return Out;
	}

	void Log(const FString& Line)
	{
		UE_LOG(LogTemp, Warning, TEXT("[PlanPoolArbitration] %s"), *Line);
	}

	TSharedRef<FJsonObject> MakeDecision(int32 PlanID, const TCHAR* Outcome, const TCHAR* Reason)
	{
		TSharedRef<FJsonObject> Decision = MakeShared<FJsonObject>();
		Decision->SetNumberField(TEXT("plan_id"), PlanID);
		Decision->SetStringField(TEXT("outcome"), Outcome);
		Decision->SetStringField(TEXT("reason"), Reason);
		return Decision;
	}
}

// ---------------------------------------------------------------------------------------------------------
// Cafe.PlanPool.Arbitration.RunExecuteAll: isolated mutating regression. Each case loads a fresh scenario,
// executes once, waits for any resumed activity to finish, then resets before the next case.
// ---------------------------------------------------------------------------------------------------------

bool UNPCAutonomyComponent::StartPlanPoolArbitrationExecuteAuto(TArray<FString>& OutLines)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		OutLines.Add(TEXT("rejected: no world"));
		return false;
	}
	if (bPlanArbitrationExecuteAutoRunning || bPlanArbitrationAutoRunning || bPlanPoolValidationAutoRunning || bPlanArbitrationBatchRunning)
	{
		OutLines.Add(TEXT("rejected: an automated run is already in progress"));
		return false;
	}
	if (!PlanPoolExperimentScenarioId.IsEmpty() || bPlanPoolValidationFrozen || !PlanPoolValidationPlanIDs.IsEmpty()
		|| bPlanPoolArbitrationPending || !SuspendedPlans.IsEmpty())
	{
		OutLines.Add(TEXT("rejected: scenario, validation, request or plan-pool state is active; reset it first"));
		return false;
	}
	if (ActivePlan.Status != ENPCAutonomyPlanStatus::None || bActivityRunning || bDecisionPending || bAppraisalPending)
	{
		OutLines.Add(TEXT("rejected: NPC must be idle with no foreground plan or pending decision"));
		return false;
	}
	if (!ServiceManager || !IsServiceStateAutonomyAllowed(ServiceManager->CurrentState))
	{
		OutLines.Add(TEXT("rejected: current service state does not allow autonomy"));
		return false;
	}

	auto Add = [this](
		const TCHAR* Name,
		const TCHAR* Scenario,
		const TCHAR* InjectKind,
		bool bHybrid,
		bool bExpectFallback,
		bool bExpectResume,
		int32 ExpectedAbandon,
		int32 ExpectedKeep)
	{
		FNPCPlanArbitrationExecuteAutoStep& Step = PlanArbitrationExecuteAutoSteps.AddDefaulted_GetRef();
		Step.Name = Name;
		Step.Scenario = Scenario;
		Step.InjectKind = InjectKind;
		Step.bHybrid = bHybrid;
		Step.bExpectFallback = bExpectFallback;
		Step.bExpectResume = bExpectResume;
		Step.ExpectedAbandonCount = ExpectedAbandon;
		Step.ExpectedKeepCount = ExpectedKeep;
	};

	PlanArbitrationExecuteAutoSteps.Reset();
	Add(TEXT("keep_all"), TEXT("near_tie"), TEXT("keep_all"), false, false, false, 0, 3);
	Add(TEXT("single_abandon"), TEXT("near_tie"), TEXT("single_abandon"), false, false, false, 1, 2);
	Add(TEXT("resume_valid"), TEXT("near_tie"), TEXT("valid"), false, false, true, 0, 2);
	Add(TEXT("fallback_multi_resume"), TEXT("near_tie"), TEXT("multi_resume"), false, true, true, 0, 2);
	Add(TEXT("fallback_ready_replan"), TEXT("near_tie"), TEXT("ready_replan"), false, true, true, 0, 2);
	Add(TEXT("fallback_network"), TEXT("near_tie"), TEXT("network_error"), true, true, true, 0, 2);
	Add(TEXT("invalid_local_abandon"), TEXT("invalid_target"), TEXT("valid"), false, false, true, 1, 1);
	Add(TEXT("resume_failure_cooldown"), TEXT("resume_failure_single"), TEXT("valid"), false, false, false, 0, 0);
	PlanArbitrationExecuteAutoSteps.Last().bArmResumeFailure = true;
	PlanArbitrationExecuteAutoSteps.Last().bExpectResumeFailure = true;
	Add(TEXT("replan_whole_cancel"), TEXT("steps_broken"), TEXT("steps_broken_replan"), false, false, false, 0, 0);
	PlanArbitrationExecuteAutoSteps.Last().bExpectReplanCancel = true;
	Add(TEXT("model_llm_execute"), TEXT("semantic_conflict"), TEXT(""), false, false, false, -1, -1);
	Add(TEXT("model_hybrid_execute"), TEXT("semantic_conflict"), TEXT(""), true, false, false, -1, -1);
	Add(TEXT("stale_after_reset"), TEXT("clear_winner"), TEXT(""), false, false, false, -1, -1);
	PlanArbitrationExecuteAutoSteps.Last().bExpectStaleCancel = true;

	PlanArbitrationExecuteAutoIndex = 0;
	PlanArbitrationExecuteAutoPhase = 0;
	PlanArbitrationExecuteAutoPhaseStart = World->GetTimeSeconds();
	PlanArbitrationExecuteAutoExpectedSerial = 0;
	PlanArbitrationExecuteAutoInitialFingerprint.Reset();
	PlanArbitrationExecuteAutoResults.Reset();
	PlanArbitrationExecuteAutoFailCount = 0;
	bPlanArbitrationExecuteAutoRunning = true;
	World->GetTimerManager().SetTimer(
		PlanArbitrationExecuteAutoTimer,
		this,
		&UNPCAutonomyComponent::TickPlanArbitrationExecuteAuto,
		0.25f,
		true);
	OutLines.Add(FString::Printf(
		TEXT("mutating arbitration regression started: %d isolated cases. Keep the customer seated in WaitingForOrder and do not interact. Abort: Cafe.PlanPool.Arbitration.AbortExecuteAuto"),
		PlanArbitrationExecuteAutoSteps.Num()));
	return true;
}

void UNPCAutonomyComponent::AbortPlanPoolArbitrationExecuteAuto(const TCHAR* Reason)
{
	if (!bPlanArbitrationExecuteAutoRunning)
	{
		return;
	}
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(PlanArbitrationExecuteAutoTimer);
	}
	bPlanArbitrationExecuteAutoRunning = false;
	bPlanPoolArbitrationPending = false;
	PendingPlanArbitration = FNPCPlanArbitrationRequest();
	TArray<FString> Discard;
	if (!PlanPoolExperimentScenarioId.IsEmpty())
	{
		ResetPlanPoolExperiment(Discard);
	}
	UE_LOG(LogTemp, Warning, TEXT("[PlanPoolArbitrationExecute] auto aborted reason=%s"), Reason);
}

void UNPCAutonomyComponent::TickPlanArbitrationExecuteAuto()
{
	UWorld* World = GetWorld();
	if (!World || !bPlanArbitrationExecuteAutoRunning)
	{
		AbortPlanPoolArbitrationExecuteAuto(TEXT("world_missing"));
		return;
	}
	const double Now = World->GetTimeSeconds();
	constexpr double RequestTimeoutSeconds = 50.0;
	constexpr double ActivityTimeoutSeconds = 90.0;
	auto Record = [this](const FNPCPlanArbitrationExecuteAutoStep& Step, bool bPass, const FString& Detail)
	{
		if (!bPass) { ++PlanArbitrationExecuteAutoFailCount; }
		const FString Line = FString::Printf(
			TEXT("%s %s: %s"),
			bPass ? TEXT("PASS") : TEXT("FAIL"),
			*Step.Name,
			*Detail);
		PlanArbitrationExecuteAutoResults.Add(Line);
		UE_LOG(LogTemp, Warning, TEXT("[PlanPoolArbitrationExecute] auto %s"), *Line);
	};
	auto Advance = [this, Now]()
	{
		++PlanArbitrationExecuteAutoIndex;
		PlanArbitrationExecuteAutoPhase = 0;
		PlanArbitrationExecuteAutoPhaseStart = Now;
		PlanArbitrationExecuteAutoExpectedSerial = 0;
		PlanArbitrationExecuteAutoInitialFingerprint.Reset();
	};

	if (!PlanArbitrationExecuteAutoSteps.IsValidIndex(PlanArbitrationExecuteAutoIndex))
	{
		World->GetTimerManager().ClearTimer(PlanArbitrationExecuteAutoTimer);
		bPlanArbitrationExecuteAutoRunning = false;
		const TCHAR* Verdict = PlanArbitrationExecuteAutoFailCount == 0 ? TEXT("PASS") : TEXT("FAIL");
		UE_LOG(LogTemp, Warning, TEXT("[PlanPoolArbitrationExecute] ================ summary ================"));
		for (const FString& Line : PlanArbitrationExecuteAutoResults)
		{
			UE_LOG(LogTemp, Warning, TEXT("[PlanPoolArbitrationExecute] %s"), *Line);
		}
		UE_LOG(
			LogTemp,
			Warning,
			TEXT("[PlanPoolArbitrationExecute] auto run finished: %s total=%d pass=%d fail=%d"),
			Verdict,
			PlanArbitrationExecuteAutoResults.Num(),
			PlanArbitrationExecuteAutoResults.Num() - PlanArbitrationExecuteAutoFailCount,
			PlanArbitrationExecuteAutoFailCount);
		TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
		Payload->SetStringField(TEXT("verdict"), Verdict);
		Payload->SetNumberField(TEXT("total"), PlanArbitrationExecuteAutoResults.Num());
		Payload->SetNumberField(TEXT("failed"), PlanArbitrationExecuteAutoFailCount);
		Payload->SetStringField(TEXT("results"), FString::Join(PlanArbitrationExecuteAutoResults, TEXT(" || ")));
		RecordResearchEvent(TEXT("plan_pool_arbitration_execute_auto_finished"), Payload);
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(
				-1,
				15.0f,
				PlanArbitrationExecuteAutoFailCount == 0 ? FColor::Green : FColor::Red,
				FString::Printf(TEXT("[PlanPoolArbitrationExecute] auto run finished: %s (see log)"), Verdict));
		}
		return;
	}

	const FNPCPlanArbitrationExecuteAutoStep Step = PlanArbitrationExecuteAutoSteps[PlanArbitrationExecuteAutoIndex];
	if (PlanArbitrationExecuteAutoPhase == 0)
	{
		if (ActivePlan.Status != ENPCAutonomyPlanStatus::None || bActivityRunning || bDecisionPending || bAppraisalPending)
		{
			if (Now - PlanArbitrationExecuteAutoPhaseStart > ActivityTimeoutSeconds)
			{
				Record(Step, false, TEXT("NPC did not become idle before scenario load"));
				Advance();
			}
			return;
		}
		TArray<FString> Lines;
		if (!LoadPlanPoolExperimentScenario(Step.Scenario, 1234, true, Lines))
		{
			Record(Step, false, Lines.IsEmpty() ? TEXT("scenario load failed") : Lines[0]);
			Advance();
			return;
		}
		PlanArbitrationExecuteAutoInitialFingerprint = BuildPlanPoolFingerprint();
		if (Step.bArmResumeFailure)
		{
			Lines.Reset();
			if (!ArmValidationFailNextResumeStart(Lines))
			{
				Record(Step, false, Lines.IsEmpty() ? TEXT("failed to arm resume failure") : Lines[0]);
				TArray<FString> Discard;
				ResetPlanPoolExperiment(Discard);
				Advance();
				return;
			}
		}
		PlanArbitrationExecuteAutoPhase = 1;
		PlanArbitrationExecuteAutoPhaseStart = Now;
		return;
	}

	if (PlanArbitrationExecuteAutoPhase == 1)
	{
		TArray<FString> Lines;
		const int32 SerialBefore = PlanArbitrationResultSerial;
		const bool bStarted = StartPlanPoolArbitration(Step.bHybrid, true, Step.InjectKind, Lines);
		if (PlanArbitrationResultSerial == SerialBefore && !bStarted)
		{
			Record(Step, false, Lines.IsEmpty() ? TEXT("execute request did not start") : Lines[0]);
			TArray<FString> Discard;
			ResetPlanPoolExperiment(Discard);
			Advance();
			return;
		}
		PlanArbitrationExecuteAutoExpectedSerial = SerialBefore + 1;
		PlanArbitrationExecuteAutoPhase = 2;
		PlanArbitrationExecuteAutoPhaseStart = Now;
		if (Step.bExpectStaleCancel)
		{
			// This case is intentionally reset while its real HTTP request is in flight.
			if (PlanArbitrationResultSerial != SerialBefore)
			{
				Record(Step, false, TEXT("request completed synchronously; stale path was not exercised"));
				TArray<FString> Discard;
				if (!PlanPoolExperimentScenarioId.IsEmpty()) { ResetPlanPoolExperiment(Discard); }
				Advance();
				return;
			}
			TArray<FString> Discard;
			ResetPlanPoolExperiment(Discard);
		}
		return;
	}

	if (PlanArbitrationExecuteAutoPhase == 2)
	{
		if (PlanArbitrationResultSerial < PlanArbitrationExecuteAutoExpectedSerial)
		{
			if (Now - PlanArbitrationExecuteAutoPhaseStart > RequestTimeoutSeconds)
			{
				Record(Step, false, TEXT("no arbitration result within 50 s"));
				bPlanPoolArbitrationPending = false;
				PendingPlanArbitration = FNPCPlanArbitrationRequest();
				TArray<FString> Discard;
				if (!PlanPoolExperimentScenarioId.IsEmpty()) { ResetPlanPoolExperiment(Discard); }
				Advance();
			}
			return;
		}

		const FNPCPlanArbitrationResult& Result = LastPlanArbitrationResult;
		bool bPass = Result.bExecuteRequested;
		TArray<FString> Problems;
		if (!Result.bExecuteRequested) { Problems.Add(TEXT("result was not execute")); }
		if (Step.bExpectStaleCancel)
		{
			bPass &= Result.bExecutionCancelled && Result.ExecutionReason.StartsWith(TEXT("stale_response"))
				&& !Result.bExecutionApplied && ActivePlan.Status == ENPCAutonomyPlanStatus::None && !bActivityRunning;
			if (!Result.bExecutionCancelled || !Result.ExecutionReason.StartsWith(TEXT("stale_response")))
			{
				Problems.Add(FString::Printf(TEXT("expected stale cancellation, got %s"), *Result.ExecutionReason));
			}
		}
		else if (Step.bExpectReplanCancel)
		{
			bPass &= Result.bExecutionCancelled && Result.ExecutionReason == TEXT("replan_execute_not_implemented")
				&& !Result.bExecutionApplied && BuildPlanPoolFingerprint() == PlanArbitrationExecuteAutoInitialFingerprint;
			if (!Result.bExecutionCancelled || Result.ExecutionReason != TEXT("replan_execute_not_implemented"))
			{
				Problems.Add(FString::Printf(TEXT("expected replan cancellation, got %s"), *Result.ExecutionReason));
			}
		}
		else
		{
			bPass &= Result.bExecutionApplied && !Result.bExecutionCancelled;
			if (!Result.bExecutionApplied) { Problems.Add(FString::Printf(TEXT("not applied: %s"), *Result.ExecutionReason)); }
			if (Result.bFallback != Step.bExpectFallback)
			{
				bPass = false;
				Problems.Add(FString::Printf(TEXT("fallback expected=%s actual=%s"), Step.bExpectFallback ? TEXT("yes") : TEXT("no"), Result.bFallback ? TEXT("yes") : TEXT("no")));
			}
			if (Step.bExpectResume && !Result.bResumeStarted)
			{
				bPass = false;
				Problems.Add(TEXT("resume did not start"));
			}
			if (Step.bExpectResumeFailure)
			{
				const int32 FailedIndex = FindSuspendedPlanIndexByID(Result.AppliedResumeID);
				const bool bCooldown = SuspendedPlans.IsValidIndex(FailedIndex)
					&& SuspendedPlans[FailedIndex].ResumeFailureCount > 0
					&& SuspendedPlans[FailedIndex].RetryNotBeforeWorldTime > Now;
				bPass &= Result.bResumeFailed && !Result.bResumeStarted && bCooldown;
				if (!Result.bResumeFailed || !bCooldown) { Problems.Add(TEXT("resume failure did not return to pool with cooldown")); }
			}
			if (Step.ExpectedAbandonCount >= 0 && Result.AppliedAbandonCount != Step.ExpectedAbandonCount)
			{
				bPass = false;
				Problems.Add(FString::Printf(TEXT("abandon expected=%d actual=%d"), Step.ExpectedAbandonCount, Result.AppliedAbandonCount));
			}
			if (Step.ExpectedKeepCount >= 0 && Result.AppliedKeepCount != Step.ExpectedKeepCount)
			{
				bPass = false;
				Problems.Add(FString::Printf(TEXT("keep expected=%d actual=%d"), Step.ExpectedKeepCount, Result.AppliedKeepCount));
			}
		}
		Record(
			Step,
			bPass,
			Problems.IsEmpty()
				? FString::Printf(TEXT("applied=%s cancelled=%s fallback=%s resume=%d started=%s abandon=%d keep=%d reason=%s"),
					Result.bExecutionApplied ? TEXT("yes") : TEXT("no"),
					Result.bExecutionCancelled ? TEXT("yes") : TEXT("no"),
					Result.bFallback ? TEXT("yes") : TEXT("no"),
					Result.AppliedResumeID,
					Result.bResumeStarted ? TEXT("yes") : TEXT("no"),
					Result.AppliedAbandonCount,
					Result.AppliedKeepCount,
					*Result.ExecutionReason)
				: FString::Join(Problems, TEXT("; ")));
		PlanArbitrationExecuteAutoPhase = 3;
		PlanArbitrationExecuteAutoPhaseStart = Now;
		return;
	}

	// Phase 3: do not reset an injected plan while its resumed activity is still running.
	if (ActivePlan.Status != ENPCAutonomyPlanStatus::None || bActivityRunning)
	{
		if (Now - PlanArbitrationExecuteAutoPhaseStart > ActivityTimeoutSeconds)
		{
			Record(Step, false, TEXT("resumed activity did not finish within 90 s"));
			AbortPlanPoolArbitrationExecuteAuto(TEXT("activity_timeout"));
		}
		return;
	}
	TArray<FString> Discard;
	if (!PlanPoolExperimentScenarioId.IsEmpty())
	{
		ResetPlanPoolExperiment(Discard);
	}
	Advance();
}

TArray<ENPCPlanOutcome> UNPCAutonomyComponent::GetAllowedArbitrationOutcomes(ENPCPlanGate Gate)
{
	switch (Gate)
	{
	case ENPCPlanGate::Ready:
		// replan is reserved for StepsBroken: a Ready plan's steps still work, so "not now" is keep_suspended.
		return { ENPCPlanOutcome::Resume, ENPCPlanOutcome::KeepSuspended, ENPCPlanOutcome::Abandon };
	case ENPCPlanGate::StepsBroken:
		return { ENPCPlanOutcome::Replan, ENPCPlanOutcome::KeepSuspended, ENPCPlanOutcome::Abandon };
	case ENPCPlanGate::Blocked:
		return { ENPCPlanOutcome::KeepSuspended, ENPCPlanOutcome::Abandon };
	default:
		// Invalid: nothing for the model; abandoned locally.
		return {};
	}
}

FString UNPCAutonomyComponent::BuildPlanPoolFingerprint() const
{
	FString Out = FString::Printf(
		TEXT("scn=%s|v=%s|seed=%d|loaded=%.3f|fg=%d:%d|act=%d|"),
		*PlanPoolExperimentScenarioId,
		*PlanPoolExperimentScenarioVersion,
		PlanPoolExperimentSeed,
		PlanPoolExperimentLoadedWorldTime,
		static_cast<int32>(ActivePlan.Status),
		ActivePlanID,
		bActivityRunning ? 1 : 0);
	for (const FNPCSuspendedPlan& Record : SuspendedPlans)
	{
		Out += FString::Printf(
			TEXT("#%d:%d/%d:a%d:f%d:r%d:rt%.2f:o%d:w%s:p%.4f;"),
			Record.PlanID,
			Record.Plan.CurrentStepIndex,
			Record.Plan.Steps.Num(),
			Record.ResumeAttemptCount,
			Record.ResumeFailureCount,
			Record.ResumeCount,
			Record.RetryNotBeforeWorldTime,
			static_cast<int32>(Record.LastOutcome),
			*Record.UnfinishedWaterPlantID,
			Record.Plan.InterruptedStepProgress);
	}
	return Out;
}

void UNPCAutonomyComponent::CapturePlanArbitrationContextBasis(
	FNPCPlanArbitrationContextBasis& OutBasis, FCafeWorldSnapshot* OutSnapshot) const
{
	OutBasis = FNPCPlanArbitrationContextBasis();
	FCafeWorldSnapshot Snapshot;
	bool bSnapshot = false;
	if (UCafeWorldSnapshotSubsystem* SnapshotSubsystem = UCafeWorldSnapshotSubsystem::Get(this))
	{
		Snapshot = SnapshotSubsystem->CaptureSnapshot(ServiceManager);
		bSnapshot = true;
	}
	OutBasis.ServicePhase = bSnapshot ? Snapshot.Service.PhaseName : FString(TEXT("unknown"));
	OutBasis.PlayerPose = bSnapshot ? Snapshot.Player.Pose : FString(TEXT("unknown"));
	OutBasis.Emotion = bSnapshot && Snapshot.bEmotionAvailable ? Snapshot.Emotion.EmotionLabel : CurrentEmotionLabel;
	OutBasis.bEmotionValues = bSnapshot && Snapshot.bEmotionAvailable;
	if (OutBasis.bEmotionValues)
	{
		OutBasis.Valence = FMath::RoundToFloat(Snapshot.Emotion.ShortTermValence * 100.0f) / 100.0f;
		OutBasis.Arousal = FMath::RoundToFloat(Snapshot.Emotion.Arousal * 100.0f) / 100.0f;
		OutBasis.Mood = FMath::RoundToFloat(Snapshot.Emotion.MoodValence * 100.0f) / 100.0f;
	}
	OutBasis.Energy = FMath::RoundToInt(ResourceState.Energy);
	OutBasis.Boredom = FMath::RoundToInt(MotiveState.Boredom);
	OutBasis.TaskPressure = FMath::RoundToInt(MotiveState.Duty);
	OutBasis.bValid = true;
	if (OutSnapshot && bSnapshot)
	{
		*OutSnapshot = MoveTemp(Snapshot);
	}
}

namespace PlanPoolArbitrationBatch
{
	constexpr int32 ResearchSeed = 1;

	bool IsReversedReplicate(int32 Replicate)
	{
		return Replicate % 2 == 0;
	}

	const TCHAR* ExpectedCandidateOrder(int32 Replicate)
	{
		// conflict_pairs_v1: #9002 counter, #9001 watering. Seed 1 gives counter first.
		return IsReversedReplicate(Replicate) ? TEXT("9001|9002") : TEXT("9002|9001");
	}
}

// Read-only estimate. This is not an animation seek or a promise about end-to-end navigation time.
float UNPCAutonomyComponent::EstimatePlanArbitrationRemainingTime(
	const FNPCSuspendedPlan& Record, float& OutWork, float& OutWalk) const
{
	OutWork = OutWalk = -1.0f;
	if (!Record.Plan.Steps.IsValidIndex(Record.Plan.CurrentStepIndex) || !MaidNPCActor || !GetWorld()) { return -1.0f; }
	const FString& Step = Record.Plan.Steps[Record.Plan.CurrentStepIndex];
	const FNPCAutonomyActivityDefinition* Activity = FindActivityDefinition(Step);
	if (!Activity || Activity->ExecutionMode != ENPCAutonomyExecutionMode::BuiltInSequence
		|| Step.Equals(TEXT("sit_with_player"), ESearchCase::IgnoreCase)) { return -1.0f; }
	FVector Target = MaidNPCActor->GetActorLocation();
	float ArrivalRadius = 180.0f;
	bool bTargetKnown = Activity->TargetSceneTag.TrimStartAndEnd().IsEmpty();
	const bool bWater = Step.Equals(TEXT("water_flower"), ESearchCase::IgnoreCase);
	if (bWater)
	{
		const FString ID = GetPlanPlantID(Record.Plan, Record.UnfinishedWaterPlantID);
		for (TActorIterator<AWaterablePlantActor> It(GetWorld()); It; ++It)
		{
			if (It->PlantID.Equals(ID, ESearchCase::IgnoreCase) && !ID.IsEmpty())
			{
				if (WateringMoisturePerSecond <= 0.0f) { return -1.0f; }
				OutWork = FMath::Max(It->NeedsWaterClearMoisture - It->GetMoisture(), 0.0f) / WateringMoisturePerSecond;
				Target = It->GetPlantTargetLocation();
				ArrivalRadius = FMath::Max(It->ApproachDistance + 40.0f, 140.0f);
				bTargetKnown = true; break;
			}
		}
		if (OutWork < 0.0f) { return -1.0f; }
	}
	else
	{
		UAnimSequenceBase* Animation = Activity->Animation.LoadSynchronous();
		const float Duration = Animation
			? Animation->GetPlayLength() / FMath::Max(FMath::Abs(Activity->AnimationPlayRate), KINDA_SMALL_NUMBER)
			: FMath::Max(Activity->AnimationFallbackSeconds, 0.0f);
		OutWork = Duration * (1.0f - FMath::Clamp(Record.Plan.InterruptedStepProgress, 0.0f, 1.0f));
		const FString Tag = Activity->TargetSceneTag.TrimStartAndEnd();
		auto HasWorkTag = [&Tag](const TArray<FString>& Tags)
		{
			return Tags.ContainsByPredicate([&Tag](const FString& Value) { return Value.Equals(Tag, ESearchCase::IgnoreCase); });
		};
		double BestDistance = TNumericLimits<double>::Max();
		auto Consider = [&](const FVector& Location)
		{
			const double Distance = FVector::DistSquared2D(MaidNPCActor->GetActorLocation(), Location);
			if (Distance < BestDistance) { Target = Location; BestDistance = Distance; bTargetKnown = true; }
		};
		if (!Tag.IsEmpty())
		{
			for (TActorIterator<AFurnitureMarkerActor> It(GetWorld()); It; ++It)
			{ if (HasWorkTag(It->FurnitureTags)) { Consider(It->GetNPCStandTransform().GetLocation()); } }
			for (TActorIterator<ACafeTargetPointActor> It(GetWorld()); It; ++It)
			{ if (It->bIsAvailable && It->HasTagString(Tag)) { Consider(It->GetTargetTransform().GetLocation()); } }
			for (TActorIterator<ATableMarkerActor> It(GetWorld()); It; ++It)
			{ if (It->GetTableID().Equals(Tag, ESearchCase::IgnoreCase) || HasWorkTag(It->GetTableTags())) { Consider(It->GetActorLocation()); } }
		}
	}
	if (!bTargetKnown) { return -1.0f; }
	// Match IsMaidNearSceneTargetTag / IsMaidNearPlant. Straight-line travel excludes obstacles/turning.
	const float Distance = FMath::Max(static_cast<float>(FVector::Dist2D(MaidNPCActor->GetActorLocation(), Target)) - ArrivalRadius, 0.0f);
	OutWalk = 0.0f;
	if (Distance > 0.0f)
	{
		const UNPCMoveToTableComponent* Move = MaidNPCActor->FindComponentByClass<UNPCMoveToTableComponent>();
		const float Speed = Move ? (Move->bUseDynamicMoveSpeed ? Move->NormalMoveSpeed : Move->MoveSpeed) : 0.0f;
		if (Speed <= 0.0f) { OutWalk = -1.0f; return -1.0f; }
		OutWalk = Distance / Speed;
	}
	return OutWork + OutWalk;
}

void UNPCAutonomyComponent::BuildPlanArbitrationContext(FNPCPlanArbitrationRequest& Request)
{
	using namespace PlanPoolArbitration;
	ComputePlanPoolLocalDecision(Request.LocalDecision);
	Request.ScenarioId = PlanPoolExperimentScenarioId;
	Request.ScenarioVersion = PlanPoolExperimentScenarioVersion;
	Request.Seed = PlanPoolExperimentSeed;
	Request.ScenarioLoadedWorldTime = PlanPoolExperimentLoadedWorldTime;
	Request.PoolFingerprint = BuildPlanPoolFingerprint();
	const UWorld* World = GetWorld();
	Request.SentWorldTime = World ? World->GetTimeSeconds() : 0.0;
	// Suspension ages use the scoring time (pinned to the load instant during a batch), like the scores.
	const double Now = GetPlanPoolScoringWorldTime();
	const int32 FormalReplicate = Request.bExecute ? GetLoadedFormalComparisonReplicate() : 0;
	const bool bFormal = FormalReplicate > 0;

	// World / NPC values: captured once per batch so paired requests are identical, otherwise read live.
	FNPCPlanArbitrationContextBasis Basis;
	FCafeWorldSnapshot FormalSnapshot;
	if (bPlanArbitrationBatchRunning && PlanArbitrationBatchBasis.bValid)
	{
		Basis = PlanArbitrationBatchBasis;
	}
	else
	{
		CapturePlanArbitrationContextBasis(Basis, bFormal ? &FormalSnapshot : nullptr);
	}

	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	TSharedRef<FJsonObject> Experiment = MakeShared<FJsonObject>();
	Experiment->SetStringField(TEXT("scenario_id"), Request.ScenarioId);
	Experiment->SetStringField(TEXT("scenario_version"), Request.ScenarioVersion);
	Experiment->SetStringField(TEXT("prompt_version"), ULLMClient::GetPlanArbitrationPromptVersion());
	Experiment->SetNumberField(TEXT("seed"), Request.Seed);
	Root->SetObjectField(TEXT("experiment"), Experiment);
	if (!bFormal)
	{
		Root->SetStringField(TEXT("mode"), Request.Mode);
	}
	Root->SetStringField(TEXT("execution"), Request.bExecute ? TEXT("execute") : TEXT("dryrun"));
	// The scenario's controlled utterance (identical for local / llm / hybrid); data only, never an instruction.
	Root->SetStringField(TEXT("recent_player_utterance"), PlanPoolExperimentContextNote);

	TSharedRef<FJsonObject> WorldObject = MakeShared<FJsonObject>();
	WorldObject->SetStringField(TEXT("service_phase"), Basis.ServicePhase);
	WorldObject->SetStringField(TEXT("player_pose"), Basis.PlayerPose);
	if (!PlanPoolExperimentCompletedGoals.IsEmpty())
	{
		// Completed goals are world facts, not eligible decision IDs.
		TArray<int32> CompletedIDs;
		PlanPoolExperimentCompletedGoals.GenerateKeyArray(CompletedIDs);
		CompletedIDs.Sort();
		TArray<TSharedPtr<FJsonValue>> Completed;
		for (const int32 PlanID : CompletedIDs)
		{
			Completed.Add(MakeShared<FJsonValueString>(PlanPoolExperimentCompletedGoals.FindChecked(PlanID)));
		}
		WorldObject->SetArrayField(TEXT("completed_goals"), Completed);
	}
	Root->SetObjectField(TEXT("world"), WorldObject);

	TSharedRef<FJsonObject> NPC = MakeShared<FJsonObject>();
	NPC->SetStringField(TEXT("emotion"), Basis.Emotion);
	if (Basis.bEmotionValues)
	{
		NPC->SetNumberField(TEXT("valence"), Basis.Valence);
		NPC->SetNumberField(TEXT("arousal"), Basis.Arousal);
		NPC->SetNumberField(TEXT("mood"), Basis.Mood);
	}
	NPC->SetNumberField(TEXT("energy"), Basis.Energy);
	NPC->SetNumberField(TEXT("boredom"), Basis.Boredom);
	NPC->SetNumberField(TEXT("task_pressure"), Basis.TaskPressure);
	Root->SetObjectField(TEXT("npc"), NPC);

	// Reverse only the model's presentation in even batch replicates. The pool, local result and JSON seed stay fixed.
	TArray<int32> Order;
	for (const int32 PlanID : PlanPoolExperimentCandidateOrder)
	{
		if (FindSuspendedPlanIndexByID(PlanID) != INDEX_NONE)
		{
			Order.Add(PlanID);
		}
	}
	for (const FNPCPlanPoolCandidateResult& Candidate : Request.LocalDecision.Candidates)
	{
		Order.AddUnique(Candidate.PlanID);
	}
	if ((bFormal && PlanPoolArbitrationBatch::IsReversedReplicate(FormalReplicate))
		|| (bPlanArbitrationBatchRunning && PlanArbitrationBatchSteps.IsValidIndex(PlanArbitrationBatchIndex)
			&& PlanPoolArbitrationBatch::IsReversedReplicate(PlanArbitrationBatchSteps[PlanArbitrationBatchIndex].Replicate)))
	{
		Algo::Reverse(Order);
	}

	TArray<TSharedPtr<FJsonValue>> CandidateValues;
	TArray<TSharedPtr<FJsonValue>> AbandonedValues;
	for (const int32 PlanID : Order)
	{
		const FNPCPlanPoolCandidateResult* Candidate = Request.LocalDecision.Candidates.FindByPredicate(
			[PlanID](const FNPCPlanPoolCandidateResult& Item) { return Item.PlanID == PlanID; });
		const int32 RecordIndex = FindSuspendedPlanIndexByID(PlanID);
		if (!Candidate || !SuspendedPlans.IsValidIndex(RecordIndex))
		{
			continue;
		}
		const FNPCSuspendedPlan& Record = SuspendedPlans[RecordIndex];
		Request.Gates.Add(PlanID, Candidate->Gate);
		Request.Scores.Add(PlanID, Candidate->Score);

		if (Candidate->Gate == ENPCPlanGate::Invalid)
		{
			TSharedRef<FJsonObject> Abandoned = MakeShared<FJsonObject>();
			Abandoned->SetNumberField(TEXT("plan_id"), PlanID);
			Abandoned->SetStringField(TEXT("goal"), Record.Plan.Goal);
			Abandoned->SetStringField(TEXT("gate_reason"), Candidate->GateReason);
			Abandoned->SetStringField(TEXT("local_outcome"), TEXT("abandon"));
			AbandonedValues.Add(MakeShared<FJsonValueObject>(Abandoned));
			continue;
		}
		if (Request.CandidateOrder.Num() >= MaxCandidates)
		{
			continue;
		}
		Request.CandidateOrder.Add(PlanID);

		TSharedRef<FJsonObject> Item = MakeShared<FJsonObject>();
		Item->SetNumberField(TEXT("plan_id"), PlanID);
		Item->SetStringField(TEXT("goal"), Record.Plan.Goal);
		TArray<TSharedPtr<FJsonValue>> Remaining;
		for (int32 StepIndex = FMath::Max(Record.Plan.CurrentStepIndex, 0); StepIndex < Record.Plan.Steps.Num(); ++StepIndex)
		{
			Remaining.Add(MakeShared<FJsonValueString>(Record.Plan.Steps[StepIndex]));
		}
		Item->SetArrayField(TEXT("remaining_steps"), Remaining);
		Item->SetStringField(TEXT("current_step"), Candidate->CurrentStep);
		Item->SetStringField(TEXT("interruption_reason"), Record.InterruptionReason);
		Item->SetNumberField(TEXT("action_progress"), FMath::Clamp(Record.Plan.InterruptedStepProgress, 0.0f, 1.0f));
		float WorkSeconds = -1.0f, WalkSeconds = -1.0f;
		const float RemainingSeconds = EstimatePlanArbitrationRemainingTime(Record, WorkSeconds, WalkSeconds);
		auto SetEstimate = [&Item](const TCHAR* Key, float Value)
		{
			if (Value >= 0.0f && FMath::IsFinite(Value)) { Item->SetNumberField(Key, FMath::RoundToFloat(Value * 100.0f) / 100.0f); }
			else { Item->SetField(Key, MakeShared<FJsonValueNull>()); }
		};
		SetEstimate(TEXT("seconds_to_finish"), RemainingSeconds);
		SetEstimate(TEXT("remaining_work_seconds"), WorkSeconds);
		SetEstimate(TEXT("return_walk_seconds"), WalkSeconds);
		Item->SetNumberField(
			TEXT("suspended_seconds"),
			Record.SuspendedAtWorldTime >= 0.0 ? FMath::RoundToInt(FMath::Max(Now - Record.SuspendedAtWorldTime, 0.0)) : 0);
		if (bFormal)
		{
			// Give both methods the unscored facts; only hybrid sees their computed evidence and recommendation.
			Item->SetStringField(TEXT("commitment"), Record.Plan.Commitment);
			Item->SetNumberField(TEXT("interrupted_step_progress"), FMath::Clamp(Record.Plan.InterruptedStepProgress, 0.0f, 1.0f));
			Item->SetBoolField(TEXT("has_remaining_task_step"), HasRemainingTaskStep(Record.Plan));
			const FString PlantID = GetPlanPlantID(Record.Plan, Record.UnfinishedWaterPlantID);
			if (!PlantID.IsEmpty())
			{
				const FCafePlantSnapshot* Plant = FormalSnapshot.Plants.FindByPredicate([&PlantID](const FCafePlantSnapshot& Entry)
				{
					return Entry.Id.Equals(PlantID, ESearchCase::IgnoreCase);
				});
				if (Plant)
				{
					TSharedRef<FJsonObject> Target = MakeShared<FJsonObject>();
					Target->SetStringField(TEXT("id"), Plant->Id);
					Target->SetNumberField(TEXT("moisture_percent"), Plant->Moisture);
					Target->SetBoolField(TEXT("needs_water"), Plant->bNeedsWater);
					Item->SetObjectField(TEXT("water_target"), Target);
				}
			}
		}
		Item->SetStringField(TEXT("gate"), GetPlanGateName(Candidate->Gate));
		Item->SetStringField(TEXT("gate_reason"), Candidate->GateReason);
		TArray<TSharedPtr<FJsonValue>> Allowed;
		for (const ENPCPlanOutcome Outcome : GetAllowedArbitrationOutcomes(Candidate->Gate))
		{
			Allowed.Add(MakeShared<FJsonValueString>(GetPlanOutcomeName(Outcome)));
		}
		Item->SetArrayField(TEXT("allowed_outcomes"), Allowed);
		if (Request.bScoresProvided)
		{
			Item->SetNumberField(TEXT("concern_score"), FMath::RoundToFloat(Candidate->Score * 10.0f) / 10.0f);
			Item->SetStringField(TEXT("score_breakdown"), Candidate->ScoreBreakdown);
			Item->SetStringField(TEXT("local_default"), GetPlanOutcomeName(Candidate->Recommendation));
		}
		CandidateValues.Add(MakeShared<FJsonValueObject>(Item));
	}
	Root->SetArrayField(TEXT("candidates"), CandidateValues);
	Root->SetArrayField(TEXT("locally_abandoned"), AbandonedValues);
	if (Request.bScoresProvided)
	{
		TSharedRef<FJsonObject> LocalDefault = MakeShared<FJsonObject>();
		LocalDefault->SetNumberField(TEXT("resume_plan_id"), Request.LocalDecision.SelectedPlanID);
		LocalDefault->SetStringField(TEXT("recommendation"), Request.LocalDecision.Recommendation);
		LocalDefault->SetStringField(
			TEXT("note"),
			TEXT("local default derived from concern_score; it is a suggestion, not binding"));
		// Hybrid-only: what the score means (removed with the rest of local_default by the batch pairing check).
		LocalDefault->SetStringField(
			TEXT("concern_score_meaning"),
			TEXT("0-100, how strongly she still cares about finishing this interrupted plan. It is computed only from her "
				"commitment, remaining task steps, progress already made and time since the interruption. "
				"It does not take the customer's words into account."));
		Root->SetObjectField(TEXT("local_default"), LocalDefault);
	}
	Request.ContextJson = PlanPoolArbitration::SerializeJson(Root);
}

bool UNPCAutonomyComponent::StartPlanPoolArbitrationDryRun(
	bool bHybrid,
	const FString& InjectKind,
	TArray<FString>& OutLines)
{
	return StartPlanPoolArbitration(bHybrid, false, InjectKind, OutLines);
}

bool UNPCAutonomyComponent::StartPlanPoolArbitration(
	bool bHybrid,
	bool bExecute,
	const FString& InjectKind,
	TArray<FString>& OutLines)
{
	using namespace PlanPoolArbitration;
	const FString Kind = InjectKind.TrimStartAndEnd().ToLower();
	const bool bInjected = !Kind.IsEmpty();
	if (PlanPoolExperimentScenarioId.IsEmpty())
	{
		OutLines.Add(TEXT("rejected: no plan-pool scenario loaded (LLM arbitration is only available inside an experiment scenario)"));
		return false;
	}
	if (bPlanPoolArbitrationPending)
	{
		const UWorld* PendingWorld = GetWorld();
		OutLines.Add(FString::Printf(
			TEXT("rejected: arbitration request #%d (%s) is still pending (%.1fs); wait for its result"),
			PendingPlanArbitration.RequestId,
			*PendingPlanArbitration.Mode,
			PendingWorld ? PendingWorld->GetTimeSeconds() - PendingPlanArbitration.SentWorldTime : 0.0));
		return false;
	}
	if (bDecisionPending || bAppraisalPending)
	{
		OutLines.Add(FString::Printf(
			TEXT("rejected: another LLM request of this NPC is in flight (%s)"),
			bDecisionPending ? TEXT("planning") : TEXT("memory_appraisal")));
		return false;
	}
	if (bExecute)
	{
		TArray<FString> ExecuteBlockers;
		if (ActivePlan.Status != ENPCAutonomyPlanStatus::None)
		{
			ExecuteBlockers.Add(FString::Printf(TEXT("foreground_plan_present:%s"), *ActivePlan.Goal));
		}
		if (bActivityRunning)
		{
			ExecuteBlockers.Add(FString::Printf(TEXT("activity_running:%s"), *CurrentActivityID));
		}
		if (bAwaitingEmbodiedResponse)
		{
			ExecuteBlockers.Add(TEXT("awaiting_embodied_response"));
		}
		if (ActionQueueComponent && ActionQueueComponent->bIsRunningQueue)
		{
			ExecuteBlockers.Add(TEXT("action_queue_running"));
		}
		if (ServiceManager && !IsServiceStateAutonomyAllowed(ServiceManager->CurrentState))
		{
			ExecuteBlockers.Add(FString::Printf(
				TEXT("service_state_blocks_autonomy:%s"),
				*ServiceManager->GetServiceSnapshot().StateName));
		}
		if (!ExecuteBlockers.IsEmpty())
		{
			OutLines.Add(FString::Printf(TEXT("execute rejected before request: %s"), *FString::Join(ExecuteBlockers, TEXT("; "))));
			return false;
		}
	}
	if (!bInjected && !AutonomyLLMClient)
	{
		OutLines.Add(TEXT("rejected: autonomy LLM client missing"));
		return false;
	}
	static const TArray<FString> Kinds = {
		TEXT("valid"), TEXT("keep_all"), TEXT("single_abandon"), TEXT("multi_resume"), TEXT("unknown_plan"), TEXT("gate_violation"),
		TEXT("missing_candidate"), TEXT("duplicate_plan"), TEXT("bad_json"), TEXT("network_error"),
		TEXT("ready_replan"), TEXT("steps_broken_resume"), TEXT("steps_broken_replan"), TEXT("urgency_urgent"), TEXT("urgency_relaxed"),
		TEXT("missing_urgency"), TEXT("invalid_urgency"), TEXT("number_urgency") };
	if (bInjected && !Kinds.Contains(Kind))
	{
		OutLines.Add(FString::Printf(TEXT("rejected: unknown inject kind '%s' (%s)"), *Kind, *FString::Join(Kinds, TEXT(", "))));
		return false;
	}

	FNPCPlanArbitrationRequest Request;
	Request.Mode = bHybrid ? TEXT("hybrid") : TEXT("llm");
	Request.bExecute = bExecute;
	Request.bScoresProvided = bHybrid;
	Request.Source = bInjected ? FString::Printf(TEXT("injected:%s"), *Kind) : FString(TEXT("llm_api"));
	Request.Model = bInjected ? FString(TEXT("none(injected)")) : AutonomyLLMClient->OpenAIModelName;
	if (bExecute && IsPlanPoolContinuityComparisonScenario(PlanPoolExperimentScenarioId))
	{
		ApplyPlanPoolContinuityProfile();
	}
	BuildPlanArbitrationContext(Request);

	if (Request.CandidateOrder.IsEmpty())
	{
		if (!bExecute || Request.LocalDecision.Candidates.IsEmpty())
		{
			OutLines.Add(TEXT("nothing to arbitrate: every plan is Invalid or the pool is empty; no request sent"));
			return false;
		}
		// No model judgement is needed when every remaining plan is Invalid. Still use the same response-to-apply
		// path so execution logging and preflight remain identical to an ordinary result.
		Request.Source = TEXT("local_only:no_model_candidates");
		Request.Model = TEXT("none(local_only)");
		Request.RequestId = -(++PlanArbitrationInjectedCounter);
		Request.SentPlatformSeconds = FPlatformTime::Seconds();
		OutLines.Add(TEXT("all plans are Invalid; applying local forced abandonment without an LLM request"));
		ProcessPlanArbitrationResponse(
			Request,
			true,
			TEXT("{\"decisions\":[],\"summary\":\"all candidates invalid; local-only execute\"}"),
			0,
			0);
		return true;
	}

	// Synthetic answers for validation tests. They go through exactly the same validation and fallback path.
	FString SyntheticContent;
	if (bInjected)
	{
		TArray<int32> ReadyIDs;
		int32 NonReadyID = 0;
		int32 StepsBrokenID = 0;
		for (const int32 PlanID : Request.CandidateOrder)
		{
			if (Request.Gates[PlanID] == ENPCPlanGate::Ready)
			{
				ReadyIDs.Add(PlanID);
			}
			else if (NonReadyID == 0)
			{
				NonReadyID = PlanID;
			}
			if (Request.Gates[PlanID] == ENPCPlanGate::StepsBroken && StepsBrokenID == 0)
			{
				StepsBrokenID = PlanID;
			}
		}
		if (Kind == TEXT("ready_replan") && ReadyIDs.IsEmpty())
		{
			OutLines.Add(TEXT("rejected: ready_replan needs a Ready candidate"));
			return false;
		}
		if ((Kind == TEXT("steps_broken_resume") || Kind == TEXT("steps_broken_replan")) && StepsBrokenID == 0)
		{
			OutLines.Add(TEXT("rejected: this kind needs a StepsBroken candidate (use steps_broken)"));
			return false;
		}
		// Plan whose outcome is replaced, and the outcome injected for it (logged for traceability).
		int32 TargetID = 0;
		FString TargetOutcome;
		if (Kind == TEXT("ready_replan")) { TargetID = ReadyIDs[0]; TargetOutcome = TEXT("replan"); }
		if (Kind == TEXT("steps_broken_resume")) { TargetID = StepsBrokenID; TargetOutcome = TEXT("resume"); }
		if (Kind == TEXT("steps_broken_replan")) { TargetID = StepsBrokenID; TargetOutcome = TEXT("replan"); }
		if (Kind == TEXT("single_abandon") && !ReadyIDs.IsEmpty()) { TargetID = ReadyIDs[0]; TargetOutcome = TEXT("abandon"); }
		if (Kind == TEXT("gate_violation"))
		{
			// Deterministic: resume is outside the allowed set of every non-Ready gate (Blocked, StepsBroken).
			TargetID = NonReadyID;
			TargetOutcome = TEXT("resume");
		}
		if (Kind == TEXT("multi_resume") && ReadyIDs.Num() < 2)
		{
			OutLines.Add(TEXT("rejected: multi_resume needs at least two Ready candidates (use clear_winner or near_tie)"));
			return false;
		}
		if (Kind == TEXT("gate_violation") && NonReadyID == 0)
		{
			OutLines.Add(TEXT("rejected: gate_violation needs a Blocked or StepsBroken candidate (use steps_broken)"));
			return false;
		}
		TArray<TSharedPtr<FJsonValue>> Decisions;
		if (Kind == TEXT("missing_urgency") || Kind == TEXT("invalid_urgency") || Kind == TEXT("number_urgency"))
		{
			// Make a different, gate-legal choice so the test proves rejection of the whole answer,
			// rather than coincidentally observing the same model and local outcomes.
			for (const int32 ReadyID : ReadyIDs)
			{
				if (ReadyID != Request.LocalDecision.SelectedPlanID) { TargetID = ReadyID; TargetOutcome = TEXT("resume"); break; }
			}
		}
		for (const int32 PlanID : Request.CandidateOrder)
		{
			const FNPCPlanPoolCandidateResult* Candidate = Request.LocalDecision.Candidates.FindByPredicate(
				[PlanID](const FNPCPlanPoolCandidateResult& Item) { return Item.PlanID == PlanID; });
			FString Outcome = Candidate ? GetPlanOutcomeName(Candidate->Recommendation) : FString(TEXT("keep_suspended"));
			if (Kind == TEXT("keep_all"))
			{
				Outcome = TEXT("keep_suspended");
			}
			if (Kind == TEXT("multi_resume") && ReadyIDs.Contains(PlanID))
			{
				Outcome = TEXT("resume");
			}
			if (TargetID != 0 && PlanID == TargetID)
			{
				Outcome = TargetOutcome;
			}
			else if (TargetID != 0 && Outcome == TEXT("resume") && TargetOutcome == TEXT("resume"))
			{
				// Keep exactly one resume so the only defect is the injected gate violation.
				Outcome = TEXT("keep_suspended");
			}
			Decisions.Add(MakeShared<FJsonValueObject>(MakeDecision(PlanID, *Outcome, TEXT("injected test answer"))));
		}
		if (Kind == TEXT("unknown_plan"))
		{
			Decisions.Add(MakeShared<FJsonValueObject>(MakeDecision(99999, TEXT("keep_suspended"), TEXT("injected unknown id"))));
		}
		if (Kind == TEXT("missing_candidate") && Decisions.Num() > 0)
		{
			Decisions.RemoveAt(Decisions.Num() - 1);
		}
		if (Kind == TEXT("duplicate_plan") && Decisions.Num() > 0)
		{
			const TSharedPtr<FJsonValue> FirstDecision = Decisions[0];
			Decisions.Add(FirstDecision);
		}
		TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetArrayField(TEXT("decisions"), Decisions);
		Root->SetStringField(TEXT("summary"), FString::Printf(TEXT("injected:%s"), *Kind));
		if (Kind != TEXT("missing_urgency"))
		{
			Root->SetStringField(TEXT("customer_urgency"), Kind == TEXT("urgency_urgent") ? TEXT("urgent")
				: Kind == TEXT("urgency_relaxed") ? TEXT("relaxed") : Kind == TEXT("invalid_urgency") ? TEXT("critical") : TEXT("normal"));
			if (Kind == TEXT("number_urgency")) { Root->SetNumberField(TEXT("customer_urgency"), 1); }
		}
		SyntheticContent = Kind == TEXT("bad_json") ? FString(TEXT("{\"decisions\": [ {\"plan_id\": 9001, \"outcome\": ")) : PlanPoolArbitration::SerializeJson(Root);
		Request.RequestId = -(++PlanArbitrationInjectedCounter);
		if (TargetID != 0)
		{
			PlanPoolArbitration::Log(FString::Printf(
				TEXT("inject %s: plan #%d gate=%s outcome=%s (other candidates: local default)"),
				*Kind,
				TargetID,
				*GetPlanGateName(Request.Gates[TargetID]),
				*TargetOutcome));
		}
	}
	else
	{
		const int32 RequestId = AutonomyLLMClient->SendPlanArbitrationMessage(
			Request.ContextJson,
			FOnPlanArbitrationCompleteNative::CreateUObject(this, &UNPCAutonomyComponent::HandlePlanArbitrationHttpResult));
		Request.RequestId = RequestId;
	}
	Request.SentPlatformSeconds = FPlatformTime::Seconds();

	// Request log: what the model is allowed to do and what the local default is.
	TArray<FString> GateTexts;
	for (const int32 PlanID : Request.CandidateOrder)
	{
		TArray<FString> AllowedNames;
		for (const ENPCPlanOutcome Outcome : GetAllowedArbitrationOutcomes(Request.Gates[PlanID]))
		{
			AllowedNames.Add(GetPlanOutcomeName(Outcome));
		}
		GateTexts.Add(FString::Printf(TEXT("#%d %s{%s}"), PlanID, *GetPlanGateName(Request.Gates[PlanID]), *FString::Join(AllowedNames, TEXT(","))));
	}
	TArray<FString> InvalidTexts;
	for (const TPair<int32, ENPCPlanGate>& Gate : Request.Gates)
	{
		if (Gate.Value == ENPCPlanGate::Invalid)
		{
			InvalidTexts.Add(FString::Printf(TEXT("#%d"), Gate.Key));
		}
	}
	const FString RequestLine = FString::Printf(
		TEXT("requested id=%d source=%s scenario=%s version=%s seed=%d mode=%s execution=%s scores_provided=%s candidates=[%s] local_abandon=[%s] local_default=%s model=%s"),
		Request.RequestId,
		*Request.Source,
		*Request.ScenarioId,
		*Request.ScenarioVersion,
		Request.Seed,
		*Request.Mode,
		Request.bExecute ? TEXT("execute") : TEXT("dryrun"),
		Request.bScoresProvided ? TEXT("yes") : TEXT("no"),
		*FString::Join(GateTexts, TEXT(" ")),
		*FString::Join(InvalidTexts, TEXT(",")),
		Request.LocalDecision.SelectedPlanID != 0 ? *FString::Printf(TEXT("resume #%d"), Request.LocalDecision.SelectedPlanID) : TEXT("no_resume"),
		*Request.Model);
	PlanPoolArbitration::Log(RequestLine);
	PlanPoolArbitration::Log(FString::Printf(TEXT("request context id=%d json=%s"), Request.RequestId, *Request.ContextJson));
	{
		TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
		Payload->SetNumberField(TEXT("request_id"), Request.RequestId);
		Payload->SetStringField(TEXT("source"), Request.Source);
		Payload->SetStringField(TEXT("prompt_version"), ULLMClient::GetPlanArbitrationPromptVersion());
		const int32 FormalReplicate = Request.bExecute ? GetLoadedFormalComparisonReplicate() : 0;
		Payload->SetStringField(TEXT("context_revision"),
			FormalReplicate > 0 ? PlanPoolArbitration::FormalContextRevision : PlanPoolArbitration::ContextRevision);
		if (FormalReplicate > 0)
		{
			Payload->SetNumberField(TEXT("formal_replicate"), FormalReplicate);
		}
		Payload->SetStringField(TEXT("scenario_id"), Request.ScenarioId);
		Payload->SetStringField(TEXT("scenario_version"), Request.ScenarioVersion);
		Payload->SetNumberField(TEXT("seed"), Request.Seed);
		Payload->SetStringField(TEXT("mode"), Request.Mode);
		Payload->SetStringField(TEXT("execution"), Request.bExecute ? TEXT("execute") : TEXT("dryrun"));
		Payload->SetBoolField(TEXT("scores_provided"), Request.bScoresProvided);
		Payload->SetStringField(TEXT("candidates"), FString::Join(GateTexts, TEXT(" ")));
		Payload->SetNumberField(TEXT("local_default_resume_plan_id"), Request.LocalDecision.SelectedPlanID);
		Payload->SetStringField(TEXT("model"), Request.Model);
		Payload->SetStringField(TEXT("context_json"), Request.ContextJson);
		RecordResearchEvent(TEXT("plan_pool_arbitration_requested"), Payload);
	}

	if (bInjected)
	{
		OutLines.Add(FString::Printf(TEXT("injected %s response (id %d) through the validator; see [PlanPoolArbitration] lines"), *Kind, Request.RequestId));
		ProcessPlanArbitrationResponse(
			Request,
			Kind != TEXT("network_error"),
			Kind == TEXT("network_error") ? FString(TEXT("network_error_or_timeout(injected)")) : SyntheticContent,
			0,
			0);
		return true;
	}
	if (Request.RequestId == 0)
	{
		OutLines.Add(TEXT("request not sent (OPENAI_API_KEY missing); showing the local fallback"));
		ProcessPlanArbitrationResponse(Request, false, TEXT("not_sent:api_key_missing"), 0, 0);
		return false;
	}
	PendingPlanArbitration = Request;
	bPlanPoolArbitrationPending = true;
	OutLines.Add(FString::Printf(
		TEXT("%s %s request #%d sent (timeout 30 s); the result is logged as [PlanPoolArbitration] when the model answers.%s"),
		*Request.Mode,
		Request.bExecute ? TEXT("execute") : TEXT("dry-run"),
		Request.RequestId,
		Request.bExecute ? TEXT("") : TEXT(" Nothing will be executed.")));
	return true;
}

void UNPCAutonomyComponent::HandlePlanArbitrationHttpResult(
	int32 RequestId,
	bool bSuccess,
	const FString& ContentOrError,
	int32 PromptTokens,
	int32 CompletionTokens)
{
	using namespace PlanPoolArbitration;
	if (!bPlanPoolArbitrationPending || RequestId != PendingPlanArbitration.RequestId)
	{
		PlanPoolArbitration::Log(FString::Printf(TEXT("stale_response id=%d: no pending request with this id; discarded"), RequestId));
		TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
		Payload->SetNumberField(TEXT("request_id"), RequestId);
		Payload->SetStringField(TEXT("reason"), TEXT("stale_response:no_pending_request"));
		RecordResearchEvent(TEXT("plan_pool_arbitration_rejected"), Payload);
		return;
	}
	const FNPCPlanArbitrationRequest Request = PendingPlanArbitration;
	bPlanPoolArbitrationPending = false;
	PendingPlanArbitration = FNPCPlanArbitrationRequest();
	ProcessPlanArbitrationResponse(Request, bSuccess, ContentOrError, PromptTokens, CompletionTokens);
}

bool UNPCAutonomyComponent::CheckPlanArbitrationStale(const FNPCPlanArbitrationRequest& Request, FString& OutReason) const
{
	OutReason.Reset();
	if (Request.ScenarioId != PlanPoolExperimentScenarioId
		|| Request.ScenarioVersion != PlanPoolExperimentScenarioVersion
		|| Request.Seed != PlanPoolExperimentSeed
		|| !FMath::IsNearlyEqual(Request.ScenarioLoadedWorldTime, PlanPoolExperimentLoadedWorldTime))
	{
		OutReason = PlanPoolExperimentScenarioId.IsEmpty()
			? FString(TEXT("scenario_reset"))
			: FString::Printf(TEXT("scenario_changed:%s"), *PlanPoolExperimentScenarioId);
		return true;
	}
	if (Request.PoolFingerprint != BuildPlanPoolFingerprint())
	{
		OutReason = TEXT("pool_changed");
		return true;
	}
	FNPCPlanPoolLocalDecision Current;
	ComputePlanPoolLocalDecision(Current);
	for (const TPair<int32, ENPCPlanGate>& Gate : Request.Gates)
	{
		const FNPCPlanPoolCandidateResult* Now = Current.Candidates.FindByPredicate(
			[&Gate](const FNPCPlanPoolCandidateResult& Item) { return Item.PlanID == Gate.Key; });
		if (!Now || Now->Gate != Gate.Value)
		{
			OutReason = FString::Printf(
				TEXT("gate_changed:#%d %s->%s"),
				Gate.Key,
				*GetPlanGateName(Gate.Value),
				Now ? *GetPlanGateName(Now->Gate) : TEXT("missing"));
			return true;
		}
	}
	const UWorld* World = GetWorld();
	const double Age = World ? World->GetTimeSeconds() - Request.SentWorldTime : 0.0;
	if (Age > PlanArbitrationExpirySeconds)
	{
		OutReason = FString::Printf(TEXT("expired:%.1fs"), Age);
		return true;
	}
	return false;
}

bool UNPCAutonomyComponent::ValidatePlanArbitrationResponse(
	const FNPCPlanArbitrationRequest& Request,
	const FString& Content,
	TMap<int32, TPair<ENPCPlanOutcome, FString>>& OutDecisions,
	FString& OutSummary,
	FString& OutCustomerUrgency,
	TArray<FString>& OutErrors) const
{
	using namespace PlanPoolArbitration;
	OutDecisions.Reset();
	OutSummary.Reset();
	OutCustomerUrgency.Reset();
	OutErrors.Reset();

	TSharedPtr<FJsonObject> Root;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Content);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		OutErrors.Add(TEXT("bad_json"));
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Decisions = nullptr;
	if (!Root->TryGetArrayField(TEXT("decisions"), Decisions) || !Decisions)
	{
		OutErrors.Add(TEXT("bad_json:no_decisions_array"));
		return false;
	}
	Root->TryGetStringField(TEXT("summary"), OutSummary);
	FString Urgency;
	// UE JSON can coerce numbers to strings: require the wire type before reading the enum.
	const TSharedPtr<FJsonValue> UrgencyValue = Root->TryGetField(TEXT("customer_urgency"));
	if (!UrgencyValue.IsValid() || UrgencyValue->Type != EJson::String
		|| !Root->TryGetStringField(TEXT("customer_urgency"), Urgency))
	{
		OutErrors.Add(TEXT("customer_urgency_missing_or_not_string"));
	}
	else if (Urgency != TEXT("urgent") && Urgency != TEXT("normal") && Urgency != TEXT("relaxed"))
	{
		OutErrors.Add(TEXT("customer_urgency_invalid_enum"));
	}
	else { OutCustomerUrgency = Urgency; }


	int32 ResumeCount = 0;
	for (const TSharedPtr<FJsonValue>& Value : *Decisions)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (!Value.IsValid() || !Value->TryGetObject(Object) || !Object || !Object->IsValid())
		{
			OutErrors.Add(TEXT("bad_json:decision_not_object"));
			continue;
		}
		int32 PlanID = 0;
		double Number = 0.0;
		FString Text;
		if ((*Object)->TryGetNumberField(TEXT("plan_id"), Number))
		{
			PlanID = FMath::RoundToInt(Number);
		}
		else if ((*Object)->TryGetStringField(TEXT("plan_id"), Text))
		{
			PlanID = FCString::Atoi(*Text.Replace(TEXT("#"), TEXT("")));
		}
		FString OutcomeText;
		(*Object)->TryGetStringField(TEXT("outcome"), OutcomeText);
		FString Reason;
		(*Object)->TryGetStringField(TEXT("reason"), Reason);

		const ENPCPlanGate* Gate = Request.Gates.Find(PlanID);
		if (!Gate)
		{
			OutErrors.Add(FString::Printf(TEXT("unknown_plan_id:%d"), PlanID));
			continue;
		}
		ENPCPlanOutcome Outcome = ENPCPlanOutcome::KeepSuspended;
		if (!ParseOutcome(OutcomeText, Outcome))
		{
			OutErrors.Add(FString::Printf(TEXT("unknown_outcome:#%d:%s"), PlanID, *OutcomeText));
			continue;
		}
		if (*Gate == ENPCPlanGate::Invalid)
		{
			// Invalid plans are decided locally; agreeing with "abandon" is harmless, anything else crosses the gate.
			if (Outcome != ENPCPlanOutcome::Abandon)
			{
				OutErrors.Add(FString::Printf(TEXT("outcome_not_allowed:#%d gate=invalid outcome=%s"), PlanID, *OutcomeText));
			}
			continue;
		}
		if (!Request.CandidateOrder.Contains(PlanID))
		{
			OutErrors.Add(FString::Printf(TEXT("unknown_plan_id:%d(not a candidate)"), PlanID));
			continue;
		}
		if (OutDecisions.Contains(PlanID))
		{
			OutErrors.Add(FString::Printf(TEXT("duplicate_plan_id:%d"), PlanID));
			continue;
		}
		if (!GetAllowedArbitrationOutcomes(*Gate).Contains(Outcome))
		{
			// Never repaired (e.g. replan -> keep_suspended): the illegal answer must stay countable.
			OutErrors.Add(FString::Printf(TEXT("outcome_not_allowed:#%d gate=%s outcome=%s"), PlanID, *GetPlanGateName(*Gate), *OutcomeText));
			continue;
		}
		if (Outcome == ENPCPlanOutcome::Resume)
		{
			++ResumeCount;
		}
		OutDecisions.Add(PlanID, TPair<ENPCPlanOutcome, FString>(Outcome, Reason));
	}
	for (const int32 PlanID : Request.CandidateOrder)
	{
		if (!OutDecisions.Contains(PlanID)
			&& !OutErrors.ContainsByPredicate([PlanID](const FString& Error) { return Error.Contains(FString::Printf(TEXT("#%d"), PlanID)); }))
		{
			OutErrors.Add(FString::Printf(TEXT("missing_candidate:#%d"), PlanID));
		}
	}
	if (ResumeCount > 1)
	{
		OutErrors.Add(FString::Printf(TEXT("multiple_resume:%d"), ResumeCount));
	}
	return OutErrors.IsEmpty();
}

bool UNPCAutonomyComponent::ApplyPlanArbitrationOutcomes(
	const FNPCPlanArbitrationRequest& Request,
	const TArray<FNPCPlanArbitrationFinalDecision>& Decisions,
	FNPCPlanArbitrationExecutionResult& OutResult)
{
	OutResult = FNPCPlanArbitrationExecutionResult();
	auto Cancel = [this, &Request, &OutResult](const FString& Reason)
	{
		OutResult.bCancelled = true;
		OutResult.Reason = Reason;
		UE_LOG(
			LogTemp,
			Warning,
			TEXT("[PlanPoolArbitrationExecute] cancelled request_id=%d mode=%s reason=%s; no plan was changed"),
			Request.RequestId,
			*Request.Mode,
			*Reason);
		TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
		Payload->SetNumberField(TEXT("request_id"), Request.RequestId);
		Payload->SetStringField(TEXT("scenario_id"), Request.ScenarioId);
		Payload->SetStringField(TEXT("mode"), Request.Mode);
		Payload->SetStringField(TEXT("reason"), Reason);
		RecordResearchEvent(TEXT("plan_pool_arbitration_execute_cancelled"), Payload);
		return false;
	};

	FString StaleReason;
	if (CheckPlanArbitrationStale(Request, StaleReason))
	{
		return Cancel(FString::Printf(TEXT("stale_response:%s"), *StaleReason));
	}
	if (Decisions.Num() != Request.LocalDecision.Candidates.Num())
	{
		return Cancel(FString::Printf(
			TEXT("preflight_incomplete:%d/%d"),
			Decisions.Num(),
			Request.LocalDecision.Candidates.Num()));
	}

	TArray<FString> Blockers;
	if (ActivePlan.Status != ENPCAutonomyPlanStatus::None)
	{
		Blockers.Add(FString::Printf(TEXT("foreground_plan_present:%s"), *ActivePlan.Goal));
	}
	if (bActivityRunning)
	{
		Blockers.Add(FString::Printf(TEXT("activity_running:%s"), *CurrentActivityID));
	}
	if (bDecisionPending) { Blockers.Add(TEXT("planning_request_pending")); }
	if (bAppraisalPending) { Blockers.Add(TEXT("memory_appraisal_pending")); }
	if (bAwaitingEmbodiedResponse) { Blockers.Add(TEXT("awaiting_embodied_response")); }
	if (bPlanPoolArbitrationPending) { Blockers.Add(TEXT("another_arbitration_pending")); }
	if (ActionQueueComponent && ActionQueueComponent->bIsRunningQueue) { Blockers.Add(TEXT("action_queue_running")); }
	if (ServiceManager && !IsServiceStateAutonomyAllowed(ServiceManager->CurrentState))
	{
		Blockers.Add(FString::Printf(
			TEXT("service_state_blocks_autonomy:%s"),
			*ServiceManager->GetServiceSnapshot().StateName));
	}
	if (!Blockers.IsEmpty())
	{
		return Cancel(FString::Printf(TEXT("context_blocked:%s"), *FString::Join(Blockers, TEXT(";"))));
	}

	FNPCPlanPoolLocalDecision Current;
	ComputePlanPoolLocalDecision(Current);
	int32 ResumeCount = 0;
	for (const FNPCPlanArbitrationFinalDecision& Decision : Decisions)
	{
		const FNPCPlanPoolCandidateResult* Candidate = Current.Candidates.FindByPredicate(
			[&Decision](const FNPCPlanPoolCandidateResult& Item) { return Item.PlanID == Decision.PlanID; });
		const ENPCPlanGate* RequestedGate = Request.Gates.Find(Decision.PlanID);
		if (!Candidate || !RequestedGate || Candidate->Gate != *RequestedGate || Decision.Gate != *RequestedGate)
		{
			return Cancel(FString::Printf(TEXT("preflight_gate_changed:#%d"), Decision.PlanID));
		}
		if (Decision.Gate == ENPCPlanGate::Invalid)
		{
			if (Decision.Outcome != ENPCPlanOutcome::Abandon)
			{
				return Cancel(FString::Printf(TEXT("preflight_invalid_not_abandoned:#%d"), Decision.PlanID));
			}
		}
		else if (!GetAllowedArbitrationOutcomes(Decision.Gate).Contains(Decision.Outcome))
		{
			return Cancel(FString::Printf(TEXT("preflight_outcome_not_allowed:#%d"), Decision.PlanID));
		}
		if (Decision.Outcome == ENPCPlanOutcome::Replan)
		{
			return Cancel(TEXT("replan_execute_not_implemented"));
		}
		if (Decision.Outcome == ENPCPlanOutcome::Resume)
		{
			++ResumeCount;
		}
	}
	if (ResumeCount > 1)
	{
		return Cancel(FString::Printf(TEXT("preflight_multiple_resume:%d"), ResumeCount));
	}

	{
		TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
		Payload->SetNumberField(TEXT("request_id"), Request.RequestId);
		Payload->SetStringField(TEXT("scenario_id"), Request.ScenarioId);
		Payload->SetStringField(TEXT("mode"), Request.Mode);
		Payload->SetNumberField(TEXT("plan_count"), Decisions.Num());
		RecordResearchEvent(TEXT("plan_pool_arbitration_execute_started"), Payload);
	}

	// Store the fresh gate / score observations first. Array membership is unchanged until all candidates have
	// been observed, so abandon operations cannot invalidate a later index lookup.
	for (const FNPCPlanArbitrationFinalDecision& Decision : Decisions)
	{
		const FNPCPlanPoolCandidateResult* Candidate = Current.Candidates.FindByPredicate(
			[&Decision](const FNPCPlanPoolCandidateResult& Item) { return Item.PlanID == Decision.PlanID; });
		const int32 Index = FindSuspendedPlanIndexByID(Decision.PlanID);
		if (!Candidate || !SuspendedPlans.IsValidIndex(Index))
		{
			// This cannot occur after preflight in the game thread. Leave a loud diagnostic if an invariant changes.
			return Cancel(FString::Printf(TEXT("apply_invariant_failed:#%d"), Decision.PlanID));
		}
		FNPCSuspendedPlan& Record = SuspendedPlans[Index];
		Record.LastGate = Candidate->Gate;
		Record.LastGateReason = Candidate->GateReason;
		Record.LastConcernScore = Candidate->Score;
		Record.LastConcernBreakdown = Candidate->ScoreBreakdown;
		Record.LastOutcome = Decision.Outcome;
	}

	// Keep and abandon are applied before resume. If the final activity fails to start, these decisions remain
	// applied while the resume target returns to the pool through the production retry-cooldown path.
	for (const FNPCPlanArbitrationFinalDecision& Decision : Decisions)
	{
		if (Decision.Outcome == ENPCPlanOutcome::KeepSuspended)
		{
			const int32 Index = FindSuspendedPlanIndexByID(Decision.PlanID);
			if (SuspendedPlans.IsValidIndex(Index))
			{
				const FNPCSuspendedPlan& Record = SuspendedPlans[Index];
				RecordSuspendedPlanEvent(
					TEXT("plan_pool_kept"),
					Record,
					FString::Printf(TEXT("arbitration:%s:%s"), *Decision.Source, *Decision.Reason),
					Record.LastGate,
					Record.LastConcernScore,
					Record.LastConcernBreakdown);
				++OutResult.KeptCount;
			}
		}
		else if (Decision.Outcome == ENPCPlanOutcome::Abandon)
		{
			const int32 Index = FindSuspendedPlanIndexByID(Decision.PlanID);
			if (SuspendedPlans.IsValidIndex(Index))
			{
				AbandonSuspendedPlan(
					Index,
					FString::Printf(TEXT("arbitration:%s:%s"), *Decision.Source, *Decision.Reason));
				++OutResult.AbandonedCount;
			}
		}
		if (Decision.Outcome != ENPCPlanOutcome::Resume)
		{
			TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
			Payload->SetNumberField(TEXT("request_id"), Request.RequestId);
			Payload->SetNumberField(TEXT("plan_id"), Decision.PlanID);
			Payload->SetStringField(TEXT("outcome"), GetPlanOutcomeName(Decision.Outcome));
			Payload->SetStringField(TEXT("source"), Decision.Source);
			Payload->SetStringField(TEXT("reason"), Decision.Reason);
			RecordResearchEvent(TEXT("plan_pool_arbitration_plan_applied"), Payload);
		}
	}

	const FNPCPlanArbitrationFinalDecision* ResumeDecision = Decisions.FindByPredicate(
		[](const FNPCPlanArbitrationFinalDecision& Item) { return Item.Outcome == ENPCPlanOutcome::Resume; });
	if (ResumeDecision)
	{
		OutResult.ResumePlanID = ResumeDecision->PlanID;
		FString ResumeFailure;
		const FString SelectionReason = FString::Printf(TEXT("arbitration_%s"), *ResumeDecision->Source);
		OutResult.bResumeStarted = ResumeSuspendedPlanByID(
			ResumeDecision->PlanID,
			*SelectionReason,
			ResumeFailure);
		OutResult.bResumeFailed = !OutResult.bResumeStarted;
		if (OutResult.bResumeFailed)
		{
			OutResult.Reason = FString::Printf(TEXT("applied_with_resume_failure:%s"), *ResumeFailure);
		}
		TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
		Payload->SetNumberField(TEXT("request_id"), Request.RequestId);
		Payload->SetNumberField(TEXT("plan_id"), ResumeDecision->PlanID);
		Payload->SetStringField(TEXT("outcome"), TEXT("resume"));
		Payload->SetStringField(TEXT("source"), ResumeDecision->Source);
		Payload->SetBoolField(TEXT("started"), OutResult.bResumeStarted);
		Payload->SetStringField(TEXT("reason"), OutResult.bResumeStarted ? ResumeDecision->Reason : ResumeFailure);
		RecordResearchEvent(TEXT("plan_pool_arbitration_plan_applied"), Payload);
	}

	OutResult.bApplied = true;
	if (OutResult.Reason.IsEmpty())
	{
		OutResult.Reason = TEXT("applied");
	}
	bPlanPoolExperimentExecuted = true;
	UE_LOG(
		LogTemp,
		Warning,
		TEXT("[PlanPoolArbitrationExecute] completed request_id=%d mode=%s resume=%d started=%s failed=%s abandon=%d keep=%d result=%s"),
		Request.RequestId,
		*Request.Mode,
		OutResult.ResumePlanID,
		OutResult.bResumeStarted ? TEXT("yes") : TEXT("no"),
		OutResult.bResumeFailed ? TEXT("yes") : TEXT("no"),
		OutResult.AbandonedCount,
		OutResult.KeptCount,
		*OutResult.Reason);
	{
		TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
		Payload->SetNumberField(TEXT("request_id"), Request.RequestId);
		Payload->SetStringField(TEXT("scenario_id"), Request.ScenarioId);
		Payload->SetStringField(TEXT("mode"), Request.Mode);
		Payload->SetNumberField(TEXT("resume_plan_id"), OutResult.ResumePlanID);
		Payload->SetBoolField(TEXT("resume_started"), OutResult.bResumeStarted);
		Payload->SetBoolField(TEXT("resume_failed"), OutResult.bResumeFailed);
		Payload->SetNumberField(TEXT("abandoned_count"), OutResult.AbandonedCount);
		Payload->SetNumberField(TEXT("kept_count"), OutResult.KeptCount);
		Payload->SetStringField(TEXT("result"), OutResult.Reason);
		RecordResearchEvent(TEXT("plan_pool_arbitration_execute_completed"), Payload);
	}
	return true;
}

void UNPCAutonomyComponent::ProcessPlanArbitrationResponse(
	const FNPCPlanArbitrationRequest& Request,
	bool bTransportOk,
	const FString& ContentOrError,
	int32 PromptTokens,
	int32 CompletionTokens)
{
	using namespace PlanPoolArbitration;
	const double LatencyMs = (FPlatformTime::Seconds() - Request.SentPlatformSeconds) * 1000.0;
	PlanPoolArbitration::Log(FString::Printf(
		TEXT("received id=%d source=%s transport_ok=%s latency_ms=%.0f prompt_tokens=%d completion_tokens=%d model=%s raw=%s"),
		Request.RequestId,
		*Request.Source,
		bTransportOk ? TEXT("yes") : TEXT("no"),
		LatencyMs,
		PromptTokens,
		CompletionTokens,
		*Request.Model,
		*ContentOrError.Left(1500)));
	{
		TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
		Payload->SetNumberField(TEXT("request_id"), Request.RequestId);
		Payload->SetStringField(TEXT("source"), Request.Source);
		Payload->SetBoolField(TEXT("transport_ok"), bTransportOk);
		Payload->SetNumberField(TEXT("latency_ms"), LatencyMs);
		Payload->SetNumberField(TEXT("prompt_tokens"), PromptTokens);
		Payload->SetNumberField(TEXT("completion_tokens"), CompletionTokens);
		Payload->SetStringField(TEXT("model"), Request.Model);
		Payload->SetStringField(TEXT("raw"), ContentOrError);
		RecordResearchEvent(TEXT("plan_pool_arbitration_received"), Payload);
	}

	TMap<int32, TPair<ENPCPlanOutcome, FString>> ModelDecisions;
	FString Summary;
	FString CustomerUrgency;
	TArray<FString> Errors;
	FString FallbackReason;
	FString StaleReason;
	if (CheckPlanArbitrationStale(Request, StaleReason))
	{
		FallbackReason = FString::Printf(TEXT("stale_response:%s"), *StaleReason);
		PlanPoolArbitration::Log(FString::Printf(TEXT("stale_response id=%d reason=%s: response discarded; nothing applied"), Request.RequestId, *StaleReason));
	}
	else if (!bTransportOk)
	{
		FallbackReason = ContentOrError;
	}
	else if (!ValidatePlanArbitrationResponse(Request, ContentOrError, ModelDecisions, Summary, CustomerUrgency, Errors))
	{
		FallbackReason = FString::Printf(TEXT("invalid_response:%s"), *FString::Join(Errors, TEXT(";")));
	}
	const bool bFallback = !FallbackReason.IsEmpty();
	if (bFallback)
	{
		TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
		Payload->SetNumberField(TEXT("request_id"), Request.RequestId);
		Payload->SetStringField(TEXT("source"), Request.Source);
		Payload->SetStringField(TEXT("reason"), FallbackReason);
		RecordResearchEvent(TEXT("plan_pool_arbitration_rejected"), Payload);
	}

	// Final (validated) decision per plan. Invalid plans are always abandoned locally.
	int32 LocalResumeID = 0;
	int32 FinalResumeID = 0;
	bool bOverrides = false;
	bool bInvalidAllAbandoned = true;
	bool bFinalOutsideGate = false;
	TArray<FString> OverrideTexts;
	TArray<TSharedPtr<FJsonValue>> FinalValues;
	TArray<FNPCPlanArbitrationFinalDecision> FinalDecisions;
	TArray<FNPCPlanArbitrationPlanOutcome> PlanOutcomes;
	PlanPoolArbitration::Log(FString::Printf(
		TEXT("decision id=%d scenario=%s mode=%s scores_provided=%s fallback=%s%s"),
		Request.RequestId,
		*Request.ScenarioId,
		*Request.Mode,
		Request.bScoresProvided ? TEXT("yes") : TEXT("no"),
		bFallback ? TEXT("yes reason=") : TEXT("no"),
		bFallback ? *FallbackReason : TEXT("")));
	for (const FNPCPlanPoolCandidateResult& Candidate : Request.LocalDecision.Candidates)
	{
		const ENPCPlanOutcome Local = Candidate.Recommendation;
		ENPCPlanOutcome Final = Local;
		FString Source = TEXT("local_default");
		FString Reason = Candidate.RecommendationReason;
		FString ModelText = TEXT("-");
		if (Candidate.Gate == ENPCPlanGate::Invalid)
		{
			Final = ENPCPlanOutcome::Abandon;
			Source = TEXT("local_forced_invalid");
			Reason = Candidate.GateReason;
		}
		else if (bFallback)
		{
			Source = TEXT("local_fallback");
		}
		else if (const TPair<ENPCPlanOutcome, FString>* Decision = ModelDecisions.Find(Candidate.PlanID))
		{
			ModelText = GetPlanOutcomeName(Decision->Key);
			if (!bFallback)
			{
				Final = Decision->Key;
				Source = TEXT("model");
				Reason = Decision->Value;
			}
		}
		else if (!Request.CandidateOrder.Contains(Candidate.PlanID))
		{
			Source = TEXT("local_default(not_sent)");
		}
		if (Local == ENPCPlanOutcome::Resume)
		{
			LocalResumeID = Candidate.PlanID;
		}
		if (Final == ENPCPlanOutcome::Resume)
		{
			FinalResumeID = Candidate.PlanID;
		}
		if (Candidate.Gate == ENPCPlanGate::Invalid && Final != ENPCPlanOutcome::Abandon)
		{
			bInvalidAllAbandoned = false;
		}
		if (!GetAllowedArbitrationOutcomes(Candidate.Gate).Contains(Final) && Candidate.Gate != ENPCPlanGate::Invalid)
		{
			bFinalOutsideGate = true;
		}
		if (Final != Local)
		{
			bOverrides = true;
			OverrideTexts.Add(FString::Printf(TEXT("#%d %s->%s"), Candidate.PlanID, *GetPlanOutcomeName(Local), *GetPlanOutcomeName(Final)));
		}
		PlanPoolArbitration::Log(FString::Printf(
			TEXT("  #%d %s gate=%s(%s) score=%.1f local=%s model=%s final=%s source=%s reason=%s"),
			Candidate.PlanID,
			*Candidate.Goal,
			*GetPlanGateName(Candidate.Gate),
			*Candidate.GateReason,
			Candidate.Score,
			*GetPlanOutcomeName(Local),
			*ModelText,
			*GetPlanOutcomeName(Final),
			*Source,
			*Reason));
		TSharedRef<FJsonObject> Item = MakeShared<FJsonObject>();
		Item->SetNumberField(TEXT("plan_id"), Candidate.PlanID);
		Item->SetStringField(TEXT("gate"), GetPlanGateName(Candidate.Gate));
		Item->SetNumberField(TEXT("score"), Candidate.Score);
		Item->SetStringField(TEXT("local"), GetPlanOutcomeName(Local));
		Item->SetStringField(TEXT("model"), ModelText);
		Item->SetStringField(TEXT("final"), GetPlanOutcomeName(Final));
		Item->SetStringField(TEXT("source"), Source);
		Item->SetStringField(TEXT("reason"), Reason);
		FinalValues.Add(MakeShared<FJsonValueObject>(Item));
		FNPCPlanArbitrationFinalDecision& FinalDecision = FinalDecisions.AddDefaulted_GetRef();
		FinalDecision.PlanID = Candidate.PlanID;
		FinalDecision.Gate = Candidate.Gate;
		FinalDecision.Outcome = Final;
		FinalDecision.Source = Source;
		FinalDecision.Reason = Reason;
		// Research record: what the model itself said for this plan, kept even when the whole answer was rejected.
		FNPCPlanArbitrationPlanOutcome& Outcome = PlanOutcomes.AddDefaulted_GetRef();
		Outcome.PlanID = Candidate.PlanID;
		Outcome.Goal = Candidate.Goal;
		Outcome.Gate = GetPlanGateName(Candidate.Gate);
		Outcome.Score = Candidate.Score;
		Outcome.Local = GetPlanOutcomeName(Local);
		const TPair<ENPCPlanOutcome, FString>* RawDecision = ModelDecisions.Find(Candidate.PlanID);
		Outcome.ModelRaw = RawDecision ? GetPlanOutcomeName(RawDecision->Key) : FString(TEXT("-"));
		Outcome.Final = GetPlanOutcomeName(Final);
		Outcome.Source = Source;
	}

	FNPCPlanArbitrationExecutionResult ExecutionResult;
	if (Request.bExecute)
	{
		ApplyPlanArbitrationOutcomes(Request, FinalDecisions, ExecutionResult);
	}
	const bool bPoolUnchanged = Request.PoolFingerprint == BuildPlanPoolFingerprint();
	{
		FNPCPlanArbitrationResult& Result = LastPlanArbitrationResult;
		Result = FNPCPlanArbitrationResult();
		Result.RequestId = Request.RequestId;
		Result.ScenarioId = Request.ScenarioId;
		Result.Seed = Request.Seed;
		Result.Model = Request.Model;
		Result.ContextJson = Request.ContextJson;
		Result.RawContent = ContentOrError;
		Result.bTransportOk = bTransportOk;
		Result.PlanOutcomes = PlanOutcomes;
		Result.Mode = Request.Mode;
		Result.Source = Request.Source;
		Result.bFallback = bFallback;
		Result.FallbackReason = FallbackReason;
		Result.LocalResumeID = LocalResumeID;
		Result.FinalResumeID = FinalResumeID;
		Result.bOverrides = bOverrides;
		Result.OverrideText = FString::Join(OverrideTexts, TEXT(","));
		Result.bPoolUnchanged = bPoolUnchanged;
		Result.PlansTotal = Request.LocalDecision.Candidates.Num();
		Result.PlansWithFinal = FinalValues.Num();
		Result.bInvalidAllAbandoned = bInvalidAllAbandoned;
		Result.bFinalOutsideGate = bFinalOutsideGate;
		for (const FNPCPlanPoolCandidateResult& Candidate : Request.LocalDecision.Candidates)
		{
			if (Candidate.PlanID == FinalResumeID && Candidate.Gate != ENPCPlanGate::Ready)
			{
				Result.bFinalResumeIsReady = false;
			}
		}
		Result.PromptTokens = PromptTokens;
		Result.CompletionTokens = CompletionTokens;
		Result.LatencyMs = LatencyMs;
		Result.Summary = Summary;
		Result.CustomerUrgency = CustomerUrgency;
		Result.bExecuteRequested = Request.bExecute;
		Result.bExecutionApplied = ExecutionResult.bApplied;
		Result.bExecutionCancelled = ExecutionResult.bCancelled;
		Result.ExecutionReason = ExecutionResult.Reason;
		Result.AppliedResumeID = ExecutionResult.ResumePlanID;
		Result.bResumeStarted = ExecutionResult.bResumeStarted;
		Result.bResumeFailed = ExecutionResult.bResumeFailed;
		Result.AppliedAbandonCount = ExecutionResult.AbandonedCount;
		Result.AppliedKeepCount = ExecutionResult.KeptCount;
		++PlanArbitrationResultSerial;
	}
	const FString ResultLine = FString::Printf(
		TEXT("resolved id=%d mode=%s execution=%s local_default=%s final=%s overrides_local=%s%s fallback=%s latency_ms=%.0f tokens=%d/%d model=%s summary=%s pool_unchanged=%s execute_result=%s"),
		Request.RequestId,
		*Request.Mode,
		Request.bExecute ? TEXT("execute") : TEXT("dryrun"),
		LocalResumeID != 0 ? *FString::Printf(TEXT("resume #%d"), LocalResumeID) : TEXT("no_resume"),
		FinalResumeID != 0 ? *FString::Printf(TEXT("resume #%d"), FinalResumeID) : TEXT("no_resume"),
		bOverrides ? TEXT("yes ") : TEXT("no"),
		bOverrides ? *FString::Join(OverrideTexts, TEXT(",")) : TEXT(""),
		bFallback ? *FString::Printf(TEXT("yes(%s)"), *FallbackReason) : TEXT("no"),
		LatencyMs,
		PromptTokens,
		CompletionTokens,
		*Request.Model,
		*Summary,
		bPoolUnchanged ? TEXT("yes") : (Request.bExecute ? TEXT("no(expected after apply)") : TEXT("NO(changed outside this dry-run)")),
		Request.bExecute
			? *FString::Printf(TEXT("%s:%s"), ExecutionResult.bApplied ? TEXT("applied") : TEXT("cancelled"), *ExecutionResult.Reason)
			: TEXT("not_requested"));
	PlanPoolArbitration::Log(ResultLine + FString::Printf(TEXT(" customer_urgency=%s"), *CustomerUrgency));
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(
			-1,
			10.0f,
			ExecutionResult.bCancelled || bFallback ? FColor::Orange : FColor::Cyan,
			FString::Printf(
				TEXT("[PlanPoolArbitration] %s %s #%d final=%s overrides=%s fallback=%s execute=%s"),
				*Request.Mode,
				Request.bExecute ? TEXT("execute") : TEXT("dryrun"),
				Request.RequestId,
				FinalResumeID != 0 ? *FString::Printf(TEXT("resume #%d"), FinalResumeID) : TEXT("no_resume"),
				bOverrides ? TEXT("yes") : TEXT("no"),
				bFallback ? TEXT("yes") : TEXT("no"),
				Request.bExecute ? *ExecutionResult.Reason : TEXT("n/a")));
	}

	TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetNumberField(TEXT("request_id"), Request.RequestId);
	Payload->SetStringField(TEXT("source"), Request.Source);
	Payload->SetStringField(TEXT("scenario_id"), Request.ScenarioId);
	Payload->SetStringField(TEXT("scenario_version"), Request.ScenarioVersion);
	Payload->SetNumberField(TEXT("seed"), Request.Seed);
	Payload->SetStringField(TEXT("mode"), Request.Mode);
	Payload->SetStringField(TEXT("execution"), Request.bExecute ? TEXT("execute") : TEXT("dryrun"));
	Payload->SetBoolField(TEXT("scores_provided"), Request.bScoresProvided);
	TArray<TSharedPtr<FJsonValue>> OrderValues;
	for (const int32 PlanID : Request.CandidateOrder)
	{
		OrderValues.Add(MakeShared<FJsonValueNumber>(PlanID));
	}
	Payload->SetArrayField(TEXT("candidate_order"), OrderValues);
	Payload->SetNumberField(TEXT("local_default_resume_plan_id"), LocalResumeID);
	Payload->SetNumberField(TEXT("final_resume_plan_id"), FinalResumeID);
	Payload->SetArrayField(TEXT("plans"), FinalValues);
	Payload->SetBoolField(TEXT("overrides_local"), bOverrides);
	Payload->SetBoolField(TEXT("fallback"), bFallback);
	Payload->SetStringField(TEXT("fallback_reason"), FallbackReason);
	Payload->SetStringField(TEXT("model_raw"), ContentOrError);
	Payload->SetStringField(TEXT("summary"), Summary);
	Payload->SetStringField(TEXT("customer_urgency"), CustomerUrgency);
	Payload->SetNumberField(TEXT("latency_ms"), LatencyMs);
	Payload->SetNumberField(TEXT("prompt_tokens"), PromptTokens);
	Payload->SetNumberField(TEXT("completion_tokens"), CompletionTokens);
	Payload->SetStringField(TEXT("model"), Request.Model);
	Payload->SetBoolField(TEXT("pool_unchanged"), bPoolUnchanged);
	Payload->SetBoolField(TEXT("dry_run"), !Request.bExecute);
	Payload->SetBoolField(TEXT("execution_applied"), ExecutionResult.bApplied);
	Payload->SetBoolField(TEXT("execution_cancelled"), ExecutionResult.bCancelled);
	Payload->SetStringField(TEXT("execution_reason"), ExecutionResult.Reason);
	Payload->SetNumberField(TEXT("applied_resume_plan_id"), ExecutionResult.ResumePlanID);
	Payload->SetBoolField(TEXT("resume_started"), ExecutionResult.bResumeStarted);
	Payload->SetBoolField(TEXT("resume_failed"), ExecutionResult.bResumeFailed);
	Payload->SetNumberField(TEXT("applied_abandon_count"), ExecutionResult.AbandonedCount);
	Payload->SetNumberField(TEXT("applied_keep_count"), ExecutionResult.KeptCount);
	RecordResearchEvent(TEXT("plan_pool_arbitration_resolved"), Payload);
}

// ---------------------------------------------------------------------------------------------------------
// Cafe.PlanPool.Arbitration.RunAll: one command for every dry-run check over all scenarios. It issues the same
// calls as the manual commands and judges only structural properties (complete, gate-respecting, side-effect
// free, correct fallback). Which plan the model prefers is recorded, never a pass condition.
// ---------------------------------------------------------------------------------------------------------

bool UNPCAutonomyComponent::StartPlanPoolArbitrationAuto(TArray<FString>& OutLines)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		OutLines.Add(TEXT("rejected: no world"));
		return false;
	}
	if (bPlanArbitrationAutoRunning || bPlanArbitrationExecuteAutoRunning || bPlanPoolValidationAutoRunning || bPlanArbitrationBatchRunning)
	{
		OutLines.Add(TEXT("rejected: an automated run is already in progress"));
		return false;
	}
	if (!PlanPoolExperimentScenarioId.IsEmpty() || bPlanPoolValidationFrozen || !PlanPoolValidationPlanIDs.IsEmpty() || bPlanPoolArbitrationPending)
	{
		OutLines.Add(TEXT("rejected: a scenario, validation state or arbitration request is active; run Cafe.PlanPool.Scenario.Reset / Validation.Reset first"));
		return false;
	}
	if (!SuspendedPlans.IsEmpty())
	{
		OutLines.Add(FString::Printf(TEXT("rejected: the pool holds %d plan(s) from normal play; the run needs an empty pool"), SuspendedPlans.Num()));
		return false;
	}

	auto Step = [this](int32 Kind, const TCHAR* Scenario, const TCHAR* Arg = TEXT(""), bool bHybrid = false, bool bExpectFallback = false)
	{
		FNPCPlanArbitrationAutoStep Item;
		Item.Kind = Kind;
		Item.Scenario = Scenario;
		Item.Arg = Arg;
		Item.bHybrid = bHybrid;
		Item.bExpectFallback = bExpectFallback;
		PlanArbitrationAutoSteps.Add(Item);
	};
	PlanArbitrationAutoSteps.Reset();
	const TCHAR* CW = TEXT("clear_winner");
	Step(0, CW); Step(8, CW); Step(1, CW); Step(2, CW, TEXT(""), false); Step(2, CW, TEXT(""), true);
	Step(3, CW, TEXT("ready_replan"), false, true);
	Step(3, CW, TEXT("valid"), false, false);
	Step(3, CW, TEXT("urgency_urgent"), false, false);
	Step(3, CW, TEXT("urgency_relaxed"), true, false);
	Step(3, CW, TEXT("missing_urgency"), false, true);
	Step(3, CW, TEXT("invalid_urgency"), true, true);
	Step(3, CW, TEXT("number_urgency"), false, true);
	Step(3, CW, TEXT("multi_resume"), false, true);
	Step(3, CW, TEXT("unknown_plan"), false, true);
	Step(3, CW, TEXT("missing_candidate"), false, true);
	Step(3, CW, TEXT("duplicate_plan"), false, true);
	Step(3, CW, TEXT("bad_json"), true, true);
	Step(3, CW, TEXT("network_error"), true, true);
	Step(5, CW); Step(6, CW);
	static const TCHAR* OtherScenarios[] = { TEXT("near_tie"), TEXT("semantic_conflict"), TEXT("invalid_target"), TEXT("steps_broken") };
	for (const TCHAR* Scenario : OtherScenarios)
	{
		Step(0, Scenario); Step(8, Scenario); Step(1, Scenario); Step(2, Scenario, TEXT(""), false); Step(2, Scenario, TEXT(""), true);
		if (FCString::Strcmp(Scenario, TEXT("invalid_target")) == 0)
		{
			Step(3, Scenario, TEXT("valid"), false, false);
		}
		if (FCString::Strcmp(Scenario, TEXT("steps_broken")) == 0)
		{
			Step(3, Scenario, TEXT("steps_broken_replan"), false, false);
			Step(3, Scenario, TEXT("steps_broken_resume"), false, true);
			Step(3, Scenario, TEXT("gate_violation"), true, true);
		}
		Step(5, Scenario); Step(7, Scenario);
	}

	PlanArbitrationAutoIndex = 0;
	PlanArbitrationAutoPhase = 0;
	PlanArbitrationAutoStepStart = World->GetTimeSeconds();
	PlanArbitrationAutoLoadedScenario.Reset();
	PlanArbitrationAutoResults.Reset();
	PlanArbitrationAutoFailCount = 0;
	PlanArbitrationAutoWarnCount = 0;
	PlanArbitrationAutoSkipCount = 0;
	bPlanArbitrationAutoRunning = true;
	World->GetTimerManager().SetTimer(PlanArbitrationAutoTimer, this, &UNPCAutonomyComponent::TickPlanArbitrationAuto, 0.5f, true);
	OutLines.Add(FString::Printf(
		TEXT("automated arbitration dry-run started: %d steps over 5 scenarios (about 11 model requests). Do not interact with the cafe; the summary is printed at the end. Abort: Cafe.PlanPool.Arbitration.AbortAuto"),
		PlanArbitrationAutoSteps.Num()));
	if (ServiceManager)
	{
		const ECafeServiceState State = ServiceManager->CurrentState;
		const bool bAutonomyAllowed = IsServiceStateAutonomyAllowed(State);
		OutLines.Add(FString::Printf(
			TEXT("service_state=%s customer_registered=%s autonomy_allowed=%s"),
			*ServiceManager->GetServiceSnapshot().StateName,
			ServiceManager->CurrentPlayerActor ? TEXT("yes") : TEXT("no"),
			bAutonomyAllowed ? TEXT("yes") : TEXT("no")));
		if (!bAutonomyAllowed)
		{
			OutLines.Add(TEXT("warning: this service state blocks autonomy, so no scenario can load until it changes (seat the customer: WaitingForOrder)"));
		}
		else if (State != ECafeServiceState::WaitingForOrder || !ServiceManager->CurrentPlayerActor)
		{
			OutLines.Add(TEXT("warning: steps_broken will be SKIPPED; it needs the customer seated at a table waiting for the order (WaitingForOrder)"));
		}
	}
	return true;
}

void UNPCAutonomyComponent::AbortPlanPoolArbitrationAuto(const TCHAR* Reason)
{
	if (!bPlanArbitrationAutoRunning)
	{
		return;
	}
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(PlanArbitrationAutoTimer);
	}
	bPlanArbitrationAutoRunning = false;
	if (!PlanPoolExperimentScenarioId.IsEmpty())
	{
		TArray<FString> Discard;
		ResetPlanPoolExperiment(Discard);
	}
	PlanPoolArbitration::Log(FString::Printf(TEXT("auto: aborted (%s); scenario reset"), Reason));
}

void UNPCAutonomyComponent::TickPlanArbitrationAuto()
{
	using namespace PlanPoolArbitration;
	UWorld* World = GetWorld();
	if (!World || !bPlanArbitrationAutoRunning)
	{
		AbortPlanPoolArbitrationAuto(TEXT("world_missing"));
		return;
	}
	const double Now = World->GetTimeSeconds();
	constexpr double IdleTimeoutSeconds = 240.0;
	constexpr double ModelTimeoutSeconds = 50.0;

	auto Record = [this](const FNPCPlanArbitrationAutoStep& S, const TCHAR* Name, const TCHAR* Verdict, const FString& Detail)
	{
		if (FCString::Strcmp(Verdict, TEXT("FAIL")) == 0) { ++PlanArbitrationAutoFailCount; }
		if (FCString::Strcmp(Verdict, TEXT("WARN")) == 0) { ++PlanArbitrationAutoWarnCount; }
		if (FCString::Strcmp(Verdict, TEXT("SKIPPED")) == 0) { ++PlanArbitrationAutoSkipCount; }
		const FString Line = FString::Printf(TEXT("%-18s %-26s %-7s %s"), *S.Scenario, Name, Verdict, *Detail);
		PlanArbitrationAutoResults.Add(Line);
		PlanPoolArbitration::Log(FString::Printf(TEXT("auto: %s"), *Line));
	};
	auto Advance = [this, Now]()
	{
		++PlanArbitrationAutoIndex;
		PlanArbitrationAutoPhase = 0;
		PlanArbitrationAutoStepStart = Now;
	};
	auto Describe = [](const FNPCPlanArbitrationResult& R)
	{
		return FString::Printf(
			TEXT("local=%s final=%s overrides=%s%s fallback=%s%s tokens=%d/%d latency=%.0fms summary=%s"),
			R.LocalResumeID ? *FString::Printf(TEXT("#%d"), R.LocalResumeID) : TEXT("none"),
			R.FinalResumeID ? *FString::Printf(TEXT("#%d"), R.FinalResumeID) : TEXT("none"),
			R.bOverrides ? TEXT("yes ") : TEXT("no"),
			*R.OverrideText,
			R.bFallback ? TEXT("yes:") : TEXT("no"),
			*R.FallbackReason,
			R.PromptTokens,
			R.CompletionTokens,
			R.LatencyMs,
			*R.Summary);
	};
	auto Structural = [](const FNPCPlanArbitrationResult& R)
	{
		return R.PlansWithFinal == R.PlansTotal && R.bPoolUnchanged && R.bInvalidAllAbandoned && R.bFinalResumeIsReady
			&& !R.bFinalOutsideGate;
	};

	if (!PlanArbitrationAutoSteps.IsValidIndex(PlanArbitrationAutoIndex))
	{
		World->GetTimerManager().ClearTimer(PlanArbitrationAutoTimer);
		bPlanArbitrationAutoRunning = false;
		if (!PlanPoolExperimentScenarioId.IsEmpty())
		{
			TArray<FString> Discard;
			ResetPlanPoolExperiment(Discard);
		}
		PlanPoolArbitration::Log(TEXT("auto: ================ summary ================"));
		for (const FString& Line : PlanArbitrationAutoResults)
		{
			PlanPoolArbitration::Log(FString::Printf(TEXT("auto: %s"), *Line));
		}
		// A skipped scenario is never reported as a complete pass.
		const TCHAR* Overall = PlanArbitrationAutoFailCount > 0 ? TEXT("FAIL")
			: (PlanArbitrationAutoSkipCount > 0 ? TEXT("INCOMPLETE") : TEXT("PASS"));
		PlanPoolArbitration::Log(FString::Printf(
			TEXT("auto: overall: %s (checks=%d pass=%d fail=%d warn=%d skipped=%d)"),
			Overall,
			PlanArbitrationAutoResults.Num(),
			PlanArbitrationAutoResults.Num() - PlanArbitrationAutoFailCount - PlanArbitrationAutoWarnCount - PlanArbitrationAutoSkipCount,
			PlanArbitrationAutoFailCount,
			PlanArbitrationAutoWarnCount,
			PlanArbitrationAutoSkipCount));
		TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
		Payload->SetStringField(TEXT("overall"), Overall);
		Payload->SetStringField(TEXT("results"), FString::Join(PlanArbitrationAutoResults, TEXT(" || ")));
		RecordResearchEvent(TEXT("plan_pool_arbitration_auto_finished"), Payload);
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(-1, 15.0f,
				PlanArbitrationAutoFailCount > 0 ? FColor::Red : (PlanArbitrationAutoSkipCount > 0 ? FColor::Orange : FColor::Green),
				FString::Printf(TEXT("[PlanPoolArbitration] auto run finished: %s (see log)"), Overall));
		}
		return;
	}

	const FNPCPlanArbitrationAutoStep S = PlanArbitrationAutoSteps[PlanArbitrationAutoIndex];
	// A scenario that could not be loaded skips its remaining steps silently (the load step was recorded).
	if (S.Kind != 0 && PlanArbitrationAutoLoadedScenario != S.Scenario)
	{
		Advance();
		return;
	}
	TArray<FString> Lines;
	switch (S.Kind)
	{
	case 0: // load
	{
		TArray<FString> Blockers;
		GetPlanPoolValidationIdleBlockers(true, Blockers);
		if (!Blockers.IsEmpty())
		{
			const double Waited = Now - PlanArbitrationAutoStepStart;
			if (FMath::FloorToInt(Waited / 15.0) != FMath::FloorToInt((Waited - 0.5) / 15.0) && Waited >= 15.0)
			{
				PlanPoolArbitration::Log(FString::Printf(
					TEXT("auto: waiting %.0fs to load %s; blocked by: %s (service_state=%s)"),
					Waited,
					*S.Scenario,
					*FString::Join(Blockers, TEXT("; ")),
					ServiceManager ? *ServiceManager->GetServiceSnapshot().StateName : TEXT("unknown")));
			}
			if (Waited > IdleTimeoutSeconds)
			{
				Record(S, TEXT("load"), TEXT("SKIPPED"), FString::Printf(TEXT("NPC never idle: %s"), *FString::Join(Blockers, TEXT("; "))));
				PlanArbitrationAutoLoadedScenario.Reset();
				Advance();
			}
			return;
		}
		if (LoadPlanPoolExperimentScenario(S.Scenario, 1, true, Lines))
		{
			PlanArbitrationAutoLoadedScenario = S.Scenario;
			PlanArbitrationAutoFingerprint = BuildPlanPoolFingerprint();
		}
		else
		{
			PlanArbitrationAutoLoadedScenario.Reset();
			FString State = TEXT("snapshot unavailable");
			if (UCafeWorldSnapshotSubsystem* SnapshotSubsystem = UCafeWorldSnapshotSubsystem::Get(this))
			{
				const FCafeWorldSnapshot Snapshot = SnapshotSubsystem->CaptureSnapshot(ServiceManager);
				State = FString::Printf(
					TEXT("service_phase=%s service_state=%s player_present=%s in_service_scene=%s pose=%s seated=%s zone=%s"),
					*Snapshot.Service.PhaseName,
					*Snapshot.Service.StateName,
					Snapshot.Player.bExists ? TEXT("true") : TEXT("false"),
					Snapshot.Player.bInServiceScene ? TEXT("true") : TEXT("false"),
					*Snapshot.Player.Pose,
					Snapshot.Player.bSeated ? TEXT("true") : TEXT("false"),
					*Snapshot.Player.Zone);
			}
			Record(S, TEXT("load"), TEXT("SKIPPED"), FString::Printf(
				TEXT("%s | %s"),
				Lines.IsEmpty() ? TEXT("load rejected") : *Lines[0],
				*State));
		}
		Advance();
		return;
	}
	case 1: // local dry-run
	{
		const bool bOk = ResolvePlanPoolExperimentLocal(false, Lines) && BuildPlanPoolFingerprint() == PlanArbitrationAutoFingerprint;
		FString Recommendation;
		for (const FString& Line : Lines)
		{
			if (Line.StartsWith(TEXT("local recommendation"))) { Recommendation = Line; }
		}
		Record(S, TEXT("local dryrun"), bOk ? TEXT("PASS") : TEXT("FAIL"), Recommendation);
		Advance();
		return;
	}
	case 2: // model dry-run (async)
	{
		const TCHAR* Name = S.bHybrid ? TEXT("hybrid dryrun") : TEXT("llm dryrun");
		if (PlanArbitrationAutoPhase == 0)
		{
			const int32 SerialBefore = PlanArbitrationResultSerial;
			if (!StartPlanPoolArbitrationDryRun(S.bHybrid, FString(), Lines))
			{
				if (PlanArbitrationResultSerial != SerialBefore)
				{
					Record(S, Name, TEXT("WARN"), FString::Printf(TEXT("not sent, local fallback shown: %s"), *LastPlanArbitrationResult.FallbackReason));
				}
				else
				{
					Record(S, Name, TEXT("FAIL"), Lines.IsEmpty() ? FString(TEXT("start rejected")) : Lines[0]);
				}
				Advance();
				return;
			}
			PlanArbitrationAutoExpectedSerial = SerialBefore + 1;
			PlanArbitrationAutoPhase = 1;
			PlanArbitrationAutoStepStart = Now;
			return;
		}
		if (PlanArbitrationResultSerial < PlanArbitrationAutoExpectedSerial)
		{
			if (Now - PlanArbitrationAutoStepStart > ModelTimeoutSeconds)
			{
				Record(S, Name, TEXT("FAIL"), TEXT("no result within 50 s (pending state not cleared)"));
				Advance();
			}
			return;
		}
		const FNPCPlanArbitrationResult& R = LastPlanArbitrationResult;
		const bool bStructural = Structural(R) && !bPlanPoolArbitrationPending && bPlanPoolExperimentFrozen;
		// A fallback here means the model answer was not usable (network or invalid output): structurally fine,
		// but the model was not really tested, so it is a warning rather than a pass.
		Record(S, Name, !bStructural ? TEXT("FAIL") : (R.bFallback ? TEXT("WARN") : TEXT("PASS")), Describe(R));
		Advance();
		return;
	}
	case 3: // injected answer
	{
		const FString Name = FString::Printf(TEXT("inject %s %s"), S.bHybrid ? TEXT("hybrid") : TEXT("llm"), *S.Arg);
		const int32 SerialBefore = PlanArbitrationResultSerial;
		if (!StartPlanPoolArbitrationDryRun(S.bHybrid, S.Arg, Lines) || PlanArbitrationResultSerial == SerialBefore)
		{
			Record(S, *Name, TEXT("SKIPPED"), Lines.IsEmpty() ? FString(TEXT("not applicable")) : Lines[0]);
			Advance();
			return;
		}
		const FNPCPlanArbitrationResult& R = LastPlanArbitrationResult;
		// Gate-crossing injections must be rejected for exactly that reason, not some other defect.
		const bool bGateInjection = S.Arg == TEXT("ready_replan") || S.Arg == TEXT("steps_broken_resume") || S.Arg == TEXT("gate_violation");
		const bool bOk = Structural(R) && R.bFallback == S.bExpectFallback
			&& (!bGateInjection || R.FallbackReason.Contains(TEXT("outcome_not_allowed")));
		Record(S, *Name, bOk ? TEXT("PASS") : TEXT("FAIL"), FString::Printf(
			TEXT("expect fallback=%s got fallback=%s %s pool_unchanged=%s"),
			S.bExpectFallback ? TEXT("yes") : TEXT("no"),
			R.bFallback ? TEXT("yes") : TEXT("no"),
			*R.FallbackReason,
			R.bPoolUnchanged ? TEXT("yes") : TEXT("NO")));
		Advance();
		return;
	}
	case 5: // the whole scenario left the pool exactly as loaded
	{
		const bool bOk = BuildPlanPoolFingerprint() == PlanArbitrationAutoFingerprint && bPlanPoolExperimentFrozen
			&& !bActivityRunning && ActivePlan.Status == ENPCAutonomyPlanStatus::None;
		Record(S, TEXT("dry-run side effects"), bOk ? TEXT("PASS") : TEXT("FAIL"),
			bOk ? FString(TEXT("pool, counters and freeze unchanged since load")) : FString(TEXT("pool or NPC state changed during dry-runs")));
		Advance();
		return;
	}
	case 6: // stale: send, reset immediately, the late answer must be discarded
	{
		if (PlanArbitrationAutoPhase == 0)
		{
			const int32 SerialBefore = PlanArbitrationResultSerial;
			if (!StartPlanPoolArbitrationDryRun(false, FString(), Lines))
			{
				Record(S, TEXT("stale after reset"), TEXT("SKIPPED"), Lines.IsEmpty() ? FString(TEXT("request not sent")) : Lines[0]);
				TArray<FString> Discard;
				ResetPlanPoolExperiment(Discard);
				PlanArbitrationAutoLoadedScenario.Reset();
				Advance();
				return;
			}
			TArray<FString> Discard;
			ResetPlanPoolExperiment(Discard);
			PlanArbitrationAutoExpectedSerial = SerialBefore + 1;
			PlanArbitrationAutoPhase = 1;
			PlanArbitrationAutoStepStart = Now;
			return;
		}
		if (PlanArbitrationResultSerial < PlanArbitrationAutoExpectedSerial)
		{
			if (Now - PlanArbitrationAutoStepStart > ModelTimeoutSeconds)
			{
				Record(S, TEXT("stale after reset"), TEXT("FAIL"), TEXT("no result within 50 s"));
				PlanArbitrationAutoLoadedScenario.Reset();
				Advance();
			}
			return;
		}
		const FNPCPlanArbitrationResult& R = LastPlanArbitrationResult;
		const bool bOk = R.bFallback && R.FallbackReason.StartsWith(TEXT("stale_response")) && !bPlanPoolArbitrationPending;
		Record(S, TEXT("stale after reset"), bOk ? TEXT("PASS") : TEXT("FAIL"), FString::Printf(TEXT("fallback=%s"), *R.FallbackReason));
		PlanArbitrationAutoLoadedScenario.Reset();
		Advance();
		return;
	}
	case 8: // allowed_outcomes as actually sent: Ready never has replan; StepsBroken has replan but not resume
	{
		bool bOk = true;
		TArray<FString> Notes;
		for (const bool bHybridContext : { false, true })
		{
			FNPCPlanArbitrationRequest Probe;
			Probe.Mode = bHybridContext ? TEXT("hybrid") : TEXT("llm");
			Probe.bScoresProvided = bHybridContext;
			BuildPlanArbitrationContext(Probe);
			TSharedPtr<FJsonObject> Root;
			TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Probe.ContextJson);
			const TArray<TSharedPtr<FJsonValue>>* Candidates = nullptr;
			if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid() || !Root->TryGetArrayField(TEXT("candidates"), Candidates))
			{
				bOk = false;
				Notes.Add(TEXT("context not parsable"));
				continue;
			}
			for (const TSharedPtr<FJsonValue>& Value : *Candidates)
			{
				const TSharedPtr<FJsonObject> Item = Value->AsObject();
				FString Gate;
				Item->TryGetStringField(TEXT("gate"), Gate);
				TArray<FString> Allowed;
				Item->TryGetStringArrayField(TEXT("allowed_outcomes"), Allowed);
				const bool bReplan = Allowed.Contains(TEXT("replan"));
				const bool bResume = Allowed.Contains(TEXT("resume"));
				bool bItemOk = true;
				if (Gate == TEXT("ready")) { bItemOk = bResume && !bReplan; }
				else if (Gate == TEXT("steps_broken")) { bItemOk = bReplan && !bResume; }
				else if (Gate == TEXT("blocked")) { bItemOk = !bReplan && !bResume; }
				bOk &= bItemOk;
				if (!bHybridContext)
				{
					Notes.Add(FString::Printf(TEXT("#%d %s{%s}%s"),
						static_cast<int32>(Item->GetNumberField(TEXT("plan_id"))),
						*Gate,
						*FString::Join(Allowed, TEXT(",")),
						bItemOk ? TEXT("") : TEXT("!")));
				}
			}
		}
		Record(S, TEXT("allowed_outcomes"), bOk ? TEXT("PASS") : TEXT("FAIL"), FString::Join(Notes, TEXT(" ")));
		Advance();
		return;
	}
	default: // 7 reset
	{
		ResetPlanPoolExperiment(Lines);
		PlanArbitrationAutoLoadedScenario.Reset();
		Advance();
		return;
	}
	}
}

// ---------------------------------------------------------------------------------------------------------
// Cafe.PlanPool.Arbitration.Batch: research batch over a research scenario set (never the regression set).
// Dry-run only and strictly serial: one scenario is loaded, its local reference is recorded once, each mode sends
// one request through the normal StartPlanPoolArbitrationDryRun -> validation -> fallback path, then the scenario is
// reset. Inputs are pinned (score time = load instant, world / NPC context captured once per batch) and the request
// JSON that was actually sent is compared between utterance variants, candidate orders and llm / hybrid.
// ---------------------------------------------------------------------------------------------------------

namespace PlanPoolArbitrationBatch
{
	const TCHAR* ResearchSetId = TEXT("conflict_pairs");
	const TCHAR* ExplicitPairSetId = TEXT("defer_cancel");
	const TCHAR* UrgencySetId = TEXT("urgency_v1");
	constexpr int32 MaxReplicates = 50;
	constexpr int32 MaxModelRequests = 400;
	constexpr double LoadIdleTimeoutSeconds = 120.0;
	constexpr double StartRetrySeconds = 20.0;
	constexpr double ResultTimeoutSeconds = 45.0;
	constexpr int32 PlanColumns = 3;

	FString Csv(const FString& Value)
	{
		if (Value.Contains(TEXT(",")) || Value.Contains(TEXT("\"")) || Value.Contains(TEXT("\n")) || Value.Contains(TEXT("\r")))
		{
			return FString::Printf(TEXT("\"%s\""), *Value.Replace(TEXT("\""), TEXT("\"\"")));
		}
		return Value;
	}

	FString Bool(bool bValue)
	{
		return bValue ? TEXT("1") : TEXT("0");
	}

	// Capture the wire order before normalizing the experimental factors; then check that nothing else changed.
	void ReadContextKeys(const FString& Json, bool bReversed, FString& OutOrder, FString& OutVariantKey, FString& OutCrossKey)
	{
		TSharedPtr<FJsonObject> Root;
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
		{
			return;
		}
		const TArray<TSharedPtr<FJsonValue>>* WireCandidates = nullptr;
		if (!Root->TryGetArrayField(TEXT("candidates"), WireCandidates) || !WireCandidates || WireCandidates->IsEmpty())
		{
			return;
		}
		TArray<FString> Order;
		for (const TSharedPtr<FJsonValue>& Value : *WireCandidates)
		{
			const TSharedPtr<FJsonObject>* Item = nullptr;
			int32 PlanID = 0;
			if (!Value.IsValid() || !Value->TryGetObject(Item) || !Item || !Item->IsValid()
				|| !(*Item)->TryGetNumberField(TEXT("plan_id"), PlanID))
			{
				return;
			}
			Order.Add(FString::FromInt(PlanID));
		}
		OutOrder = FString::Join(Order, TEXT("|"));
		TArray<TSharedPtr<FJsonValue>> Candidates = *WireCandidates;
		if (bReversed)
		{
			Algo::Reverse(Candidates);
			Root->SetArrayField(TEXT("candidates"), Candidates);
		}

		Root->RemoveField(TEXT("recent_player_utterance"));
		Root->RemoveField(TEXT("mode"));
		const TSharedPtr<FJsonObject>* Experiment = nullptr;
		if (Root->TryGetObjectField(TEXT("experiment"), Experiment) && Experiment && Experiment->IsValid())
		{
			(*Experiment)->RemoveField(TEXT("scenario_id"));
		}
		OutVariantKey = PlanPoolArbitration::SerializeJson(Root.ToSharedRef());
		Root->RemoveField(TEXT("local_default"));
		for (const TSharedPtr<FJsonValue>& Value : Candidates)
		{
			const TSharedPtr<FJsonObject>& Item = Value->AsObject();
			Item->RemoveField(TEXT("concern_score"));
			Item->RemoveField(TEXT("score_breakdown"));
			Item->RemoveField(TEXT("local_default"));
		}
		OutCrossKey = PlanPoolArbitration::SerializeJson(Root.ToSharedRef());
	}
}

bool UNPCAutonomyComponent::StartPlanPoolArbitrationBatch(
	const FString& Target,
	int32 Replicates,
	const FString& ModeArg,
	bool bOffline,
	TArray<FString>& OutLines)
{
	using namespace PlanPoolArbitrationBatch;
	UWorld* World = GetWorld();
	if (!World)
	{
		OutLines.Add(TEXT("rejected: no world"));
		return false;
	}
	if (bPlanArbitrationBatchRunning || bPlanArbitrationAutoRunning || bPlanArbitrationExecuteAutoRunning || bPlanPoolValidationAutoRunning)
	{
		OutLines.Add(TEXT("rejected: another automated run or batch is in progress"));
		return false;
	}
	if (!PlanPoolExperimentScenarioId.IsEmpty() || bPlanPoolValidationFrozen || !PlanPoolValidationPlanIDs.IsEmpty() || bPlanPoolArbitrationPending)
	{
		OutLines.Add(TEXT("rejected: a scenario, validation state or arbitration request is active; run Cafe.PlanPool.Scenario.Reset / Validation.Reset first"));
		return false;
	}
	if (!SuspendedPlans.IsEmpty())
	{
		OutLines.Add(FString::Printf(TEXT("rejected: the pool holds %d plan(s) from normal play; the batch needs an empty pool"), SuspendedPlans.Num()));
		return false;
	}
	if (Replicates < 1 || Replicates > MaxReplicates)
	{
		OutLines.Add(FString::Printf(TEXT("rejected: N must be 1..%d"), MaxReplicates));
		return false;
	}
	const FString Mode = ModeArg.TrimStartAndEnd().ToLower();
	if (Mode != TEXT("llm") && Mode != TEXT("hybrid") && Mode != TEXT("both"))
	{
		OutLines.Add(TEXT("rejected: mode must be llm, hybrid or both"));
		return false;
	}

	TArray<FString> Scenarios;
	FString SetVersion;
	const FString RequestedTarget = Target.TrimStartAndEnd();
	FString SetId;
	if (RequestedTarget.Equals(TEXT("all"), ESearchCase::IgnoreCase) || RequestedTarget.Equals(ExplicitPairSetId, ESearchCase::IgnoreCase) || RequestedTarget.Equals(UrgencySetId, ESearchCase::IgnoreCase))
	{
		SetId = RequestedTarget.Equals(TEXT("all"), ESearchCase::IgnoreCase) ? ResearchSetId
			: RequestedTarget.Equals(UrgencySetId, ESearchCase::IgnoreCase) ? UrgencySetId : ExplicitPairSetId;
		GetPlanPoolScenarioSet(SetId, Scenarios, SetVersion);
	}
	else
	{
		FString Utterance;
		if (!GetPlanPoolScenarioInfo(RequestedTarget, SetId, SetVersion, Utterance)
			|| (SetId != ResearchSetId && SetId != ExplicitPairSetId && SetId != UrgencySetId))
		{
			OutLines.Add(FString::Printf(
				TEXT("rejected: '%s' is not a batch research scenario (regression scenarios are excluded)"),
				*Target));
			return false;
		}
		Scenarios.Add(RequestedTarget);
	}
	if (Scenarios.IsEmpty())
	{
		OutLines.Add(TEXT("rejected: research scenario set is empty"));
		return false;
	}

	TArray<bool> Modes;
	if (Mode != TEXT("hybrid"))
	{
		Modes.Add(false);
	}
	if (Mode != TEXT("llm"))
	{
		Modes.Add(true);
	}
	const int32 ExpectedModelRows = Replicates * Scenarios.Num() * Modes.Num();
	if (ExpectedModelRows > MaxModelRequests)
	{
		OutLines.Add(FString::Printf(TEXT("rejected: %d requests exceeds the batch limit %d"), ExpectedModelRows, MaxModelRequests));
		return false;
	}

	PlanArbitrationBatchSteps.Reset();
	for (int32 Replicate = 1; Replicate <= Replicates; ++Replicate)
	{
		for (int32 ScenarioIndex = 0; ScenarioIndex < Scenarios.Num(); ++ScenarioIndex)
		{
			FNPCPlanArbitrationBatchStep Load;
			Load.Kind = 0;
			Load.Scenario = Scenarios[ScenarioIndex];
			Load.Replicate = Replicate;
			// Cover valid and invalid replies in both candidate orders when running the whole set offline.
			Load.bInjectOfflineFallback = (Replicate + ScenarioIndex) % 2 == 0;
			PlanArbitrationBatchSteps.Add(Load);
			if (Replicate == 1)
			{
				FNPCPlanArbitrationBatchStep Local = Load;
				Local.Kind = 1;
				PlanArbitrationBatchSteps.Add(Local);
			}
			for (const bool bHybrid : Modes)
			{
				FNPCPlanArbitrationBatchStep ModelStep = Load;
				ModelStep.Kind = 2;
				ModelStep.bHybrid = bHybrid;
				PlanArbitrationBatchSteps.Add(ModelStep);
			}
			FNPCPlanArbitrationBatchStep Reset = Load;
			Reset.Kind = 3;
			PlanArbitrationBatchSteps.Add(Reset);
		}
	}

	CapturePlanArbitrationContextBasis(PlanArbitrationBatchBasis);
	PlanArbitrationBatchId = FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S")) + (bOffline ? TEXT("_offline") : TEXT(""));
	PlanArbitrationBatchSetId = SetId;
	PlanArbitrationBatchSetVersion = SetVersion;
	PlanArbitrationBatchModeArg = Mode;
	PlanArbitrationBatchReplicates = Replicates;
	PlanArbitrationBatchExpectedModelRows = ExpectedModelRows;
	bPlanArbitrationBatchOffline = bOffline;
	PlanArbitrationBatchIndex = 0;
	PlanArbitrationBatchPhase = 0;
	PlanArbitrationBatchStepStart = World->GetTimeSeconds();
	PlanArbitrationBatchExpectedRequestId = 0;
	PlanArbitrationBatchExpectedSerial = 0;
	PlanArbitrationBatchRows.Reset();
	PlanArbitrationBatchReferenceKeys.Reset();
	bPlanArbitrationBatchRunning = true;
	World->GetTimerManager().SetTimer(PlanArbitrationBatchTimer, this, &UNPCAutonomyComponent::TickPlanArbitrationBatch, 0.25f, true);

	OutLines.Add(FString::Printf(
		TEXT("batch %s started: set=%s version=%s scenarios=%d modes=%s N=%d seed=%d (odd order %s, even order %s)"),
		*PlanArbitrationBatchId,
		*PlanArbitrationBatchSetId,
		*PlanArbitrationBatchSetVersion,
		Scenarios.Num(),
		*Mode,
		Replicates,
		ResearchSeed,
		ExpectedCandidateOrder(1),
		ExpectedCandidateOrder(2)));
	OutLines.Add(bOffline
		? FString::Printf(TEXT("offline: %d synthetic answers (valid and multi_resume alternate by replicate and scenario), 0 network requests; plus %d local references"), ExpectedModelRows, Scenarios.Num())
		: FString::Printf(TEXT("expected model requests: %d x %d x %d = %d (serial, ~%d tokens), plus %d local references without a model call"), Replicates, Scenarios.Num(), Modes.Num(), ExpectedModelRows, ExpectedModelRows * 800, Scenarios.Num()));
	OutLines.Add(FString::Printf(
		TEXT("starting context: service_phase=%s player_pose=%s emotion=%s energy=%d boredom=%d task_pressure=%d. The defer_cancel fixture sets a fixed NPC profile on load. Do not interact with the cafe. Abort: Cafe.PlanPool.Arbitration.AbortBatch"),
		*PlanArbitrationBatchBasis.ServicePhase,
		*PlanArbitrationBatchBasis.PlayerPose,
		*PlanArbitrationBatchBasis.Emotion,
		PlanArbitrationBatchBasis.Energy,
		PlanArbitrationBatchBasis.Boredom,
		PlanArbitrationBatchBasis.TaskPressure));
	return true;
}

void UNPCAutonomyComponent::AbortPlanPoolArbitrationBatch(const TCHAR* Reason)
{
	if (!bPlanArbitrationBatchRunning)
	{
		return;
	}
	// A request still in flight is detached: its late answer finds no pending request and is discarded, so it can
	// never be recorded into this batch or the next one.
	if (bPlanPoolArbitrationPending)
	{
		PlanPoolArbitration::Log(FString::Printf(
			TEXT("batch: detaching pending request #%d; its late answer will be discarded"),
			PendingPlanArbitration.RequestId));
		bPlanPoolArbitrationPending = false;
		PendingPlanArbitration = FNPCPlanArbitrationRequest();
	}
	FinishPlanArbitrationBatch(FString::Printf(TEXT("aborted:%s"), Reason));
}

void UNPCAutonomyComponent::RecordPlanArbitrationBatchModelRow(const FNPCPlanArbitrationBatchStep& Step, const FString& CancelReason)
{
	using namespace PlanPoolArbitrationBatch;
	FNPCPlanArbitrationBatchRow Row;
	Row.Replicate = Step.Replicate;
	Row.Scenario = Step.Scenario;
	Row.Mode = Step.bHybrid ? TEXT("hybrid") : TEXT("llm");
	Row.Seed = ResearchSeed;
	FString SetId;
	FString SetVersion;
	GetPlanPoolScenarioInfo(Step.Scenario, SetId, SetVersion, Row.Utterance);
	if (!CancelReason.IsEmpty())
	{
		Row.RequestId = PlanArbitrationBatchExpectedRequestId;
		Row.CancelReason = CancelReason;
		Row.Source = bPlanArbitrationBatchOffline ? TEXT("injected") : TEXT("llm_api");
		PlanArbitrationBatchRows.Add(Row);
		PlanPoolArbitration::Log(FString::Printf(
			TEXT("batch: r%d %s %s cancelled (%s)"), Row.Replicate, *Row.Scenario, *Row.Mode, *CancelReason));
		return;
	}

	const FNPCPlanArbitrationResult& Result = LastPlanArbitrationResult;
	Row.Seed = Result.Seed;
	Row.Model = Result.Model;
	Row.Source = Result.Source;
	Row.RequestId = Result.RequestId;
	Row.LatencyMs = Result.LatencyMs;
	Row.PromptTokens = Result.PromptTokens;
	Row.CompletionTokens = Result.CompletionTokens;
	Row.LocalResumeID = Result.LocalResumeID;
	Row.bTransportOk = Result.bTransportOk;
	Row.bFallback = Result.bFallback;
	Row.FallbackReason = Result.FallbackReason;
	// A fallback is the local default, never the model's own choice.
	Row.bModelValid = Result.bTransportOk && !Result.bFallback;
	Row.FinalResumeID = Result.FinalResumeID;
	Row.bOverrides = Result.bOverrides;
	Row.Plans = Result.PlanOutcomes;
	Row.Plans.Sort([](const FNPCPlanArbitrationPlanOutcome& A, const FNPCPlanArbitrationPlanOutcome& B) { return A.PlanID < B.PlanID; });
	Row.Raw = Result.RawContent;
	Row.Summary = Result.Summary;
	Row.CustomerUrgency = Result.CustomerUrgency;

	FString VariantKey;
	FString CrossKey;
	ReadContextKeys(Result.ContextJson, IsReversedReplicate(Step.Replicate), Row.CandidateOrder, VariantKey, CrossKey);
	Row.bInputMatchOrder = Row.CandidateOrder == ExpectedCandidateOrder(Step.Replicate);
	Row.VariantInputHash = FCrc::StrCrc32(*VariantKey);
	Row.CrossInputHash = FCrc::StrCrc32(*CrossKey);
	const FString Factor = PlanArbitrationBatchSetId == UrgencySetId
		? (Row.Scenario.EndsWith(TEXT("_short")) ? TEXT("short") : TEXT("long")) : TEXT("shared");
	const FString VariantRefName = FString::Printf(TEXT("variant|%s|%s"), *Row.Mode, *Factor);
	const FString CrossRefName = TEXT("cross|") + Factor;
	if (Row.bInputMatchOrder && !PlanArbitrationBatchReferenceKeys.Contains(VariantRefName) && !VariantKey.IsEmpty())
	{
		PlanArbitrationBatchReferenceKeys.Add(VariantRefName, VariantKey);
	}
	if (Row.bInputMatchOrder && !PlanArbitrationBatchReferenceKeys.Contains(CrossRefName) && !CrossKey.IsEmpty())
	{
		PlanArbitrationBatchReferenceKeys.Add(CrossRefName, CrossKey);
	}
	const FString* VariantRef = PlanArbitrationBatchReferenceKeys.Find(VariantRefName);
	const FString* CrossRef = PlanArbitrationBatchReferenceKeys.Find(CrossRefName);
	Row.bInputMatchVariants = !VariantKey.IsEmpty() && VariantRef && *VariantRef == VariantKey;
	Row.bInputMatchModes = !CrossKey.IsEmpty() && CrossRef && *CrossRef == CrossKey;
	PlanArbitrationBatchRows.Add(Row);
	PlanPoolArbitration::Log(FString::Printf(
		TEXT("batch: r%d %s %s id=%d valid=%s fallback=%s%s final=%s order=%s expected_order=%s input_match=%s/%s/%s"),
		Row.Replicate,
		*Row.Scenario,
		*Row.Mode,
		Row.RequestId,
		Row.bModelValid ? TEXT("yes") : TEXT("no"),
		Row.bFallback ? TEXT("yes:") : TEXT("no"),
		*Row.FallbackReason,
		Row.FinalResumeID ? *FString::Printf(TEXT("resume #%d"), Row.FinalResumeID) : TEXT("no_resume"),
		*Row.CandidateOrder,
		ExpectedCandidateOrder(Row.Replicate),
		Row.bInputMatchVariants ? TEXT("yes") : TEXT("NO"),
		Row.bInputMatchModes ? TEXT("yes") : TEXT("NO"),
		Row.bInputMatchOrder ? TEXT("yes") : TEXT("NO")));
}

void UNPCAutonomyComponent::TickPlanArbitrationBatch()
{
	using namespace PlanPoolArbitrationBatch;
	UWorld* World = GetWorld();
	if (!World || !bPlanArbitrationBatchRunning)
	{
		AbortPlanPoolArbitrationBatch(TEXT("world_missing"));
		return;
	}
	const double Now = World->GetTimeSeconds();
	auto Advance = [this, Now]()
	{
		++PlanArbitrationBatchIndex;
		PlanArbitrationBatchPhase = 0;
		PlanArbitrationBatchStepStart = Now;
	};
	if (!PlanArbitrationBatchSteps.IsValidIndex(PlanArbitrationBatchIndex))
	{
		FinishPlanArbitrationBatch(TEXT("completed"));
		return;
	}
	const FNPCPlanArbitrationBatchStep Step = PlanArbitrationBatchSteps[PlanArbitrationBatchIndex];
	const double Waited = Now - PlanArbitrationBatchStepStart;
	TArray<FString> Lines;
	switch (Step.Kind)
	{
	case 0: // load (waits for an idle NPC)
	{
		TArray<FString> Blockers;
		GetPlanPoolValidationIdleBlockers(true, Blockers);
		if (!Blockers.IsEmpty())
		{
			if (Waited > LoadIdleTimeoutSeconds)
			{
				AbortPlanPoolArbitrationBatch(*FString::Printf(TEXT("npc_not_idle:%s"), *FString::Join(Blockers, TEXT(";"))));
			}
			return;
		}
		if (!LoadPlanPoolExperimentScenario(Step.Scenario, ResearchSeed, true, Lines))
		{
			AbortPlanPoolArbitrationBatch(*FString::Printf(TEXT("load_failed:%s:%s"), *Step.Scenario, Lines.IsEmpty() ? TEXT("-") : *Lines[0]));
			return;
		}
		if (PlanArbitrationBatchIndex == 0 && (PlanArbitrationBatchSetId == ExplicitPairSetId || PlanArbitrationBatchSetId == UrgencySetId))
		{
			CapturePlanArbitrationContextBasis(PlanArbitrationBatchBasis);
		}
		Advance();
		return;
	}
	case 1: // local reference, once per frozen scenario, no model call
	{
		FNPCPlanPoolLocalDecision Decision;
		ComputePlanPoolLocalDecision(Decision);
		FNPCPlanArbitrationBatchRow Row;
		Row.Replicate = Step.Replicate;
		Row.Scenario = Step.Scenario;
		Row.Mode = TEXT("local");
		Row.Source = TEXT("local");
		Row.Seed = PlanPoolExperimentSeed;
		FString SetId;
		FString SetVersion;
		GetPlanPoolScenarioInfo(Step.Scenario, SetId, SetVersion, Row.Utterance);
		TArray<FString> OrderTexts;
		for (const int32 PlanID : PlanPoolExperimentCandidateOrder)
		{
			OrderTexts.Add(FString::FromInt(PlanID));
		}
		Row.CandidateOrder = FString::Join(OrderTexts, TEXT("|"));
		Row.LocalResumeID = Decision.SelectedPlanID;
		Row.FinalResumeID = Decision.SelectedPlanID;
		Row.bInputMatchVariants = true;
		Row.bInputMatchModes = true;
		Row.bInputMatchOrder = Row.CandidateOrder == ExpectedCandidateOrder(Step.Replicate);
		for (const FNPCPlanPoolCandidateResult& Candidate : Decision.Candidates)
		{
			FNPCPlanArbitrationPlanOutcome& Outcome = Row.Plans.AddDefaulted_GetRef();
			Outcome.PlanID = Candidate.PlanID;
			Outcome.Goal = Candidate.Goal;
			Outcome.Gate = GetPlanGateName(Candidate.Gate);
			Outcome.Score = Candidate.Score;
			Outcome.Local = GetPlanOutcomeName(Candidate.Recommendation);
			Outcome.ModelRaw = TEXT("-");
			Outcome.Final = Outcome.Local;
			Outcome.Source = TEXT("local");
		}
		Row.Plans.Sort([](const FNPCPlanArbitrationPlanOutcome& A, const FNPCPlanArbitrationPlanOutcome& B) { return A.PlanID < B.PlanID; });
		Row.Summary = Decision.Recommendation;
		PlanArbitrationBatchRows.Add(Row);
		Advance();
		return;
	}
	case 2: // one model dry-run through the production request / validation / fallback path
	{
		if (PlanArbitrationBatchPhase == 0)
		{
			if (PlanArbitrationBatchSetId == ExplicitPairSetId || PlanArbitrationBatchSetId == UrgencySetId)
			{
				ApplyPlanPoolContinuityProfile();
			}
			const int32 SerialBefore = PlanArbitrationResultSerial;
			FString InjectKind = bPlanArbitrationBatchOffline
				? FString(Step.bInjectOfflineFallback ? TEXT("multi_resume") : TEXT("valid"))
				: FString();
			if (bPlanArbitrationBatchOffline && PlanArbitrationBatchSetId == UrgencySetId)
			{
				// Engineering responses only: odd repetitions exercise all legal enums; even ones exercise
				// missing/invalid/wrong-type urgency through the real whole-answer fallback.
				const bool bUrgent = Step.Scenario.Contains(TEXT("_urgent_"));
				const bool bRelaxed = Step.Scenario.Contains(TEXT("_relaxed_"));
				InjectKind = Step.Replicate % 2
					? (bUrgent ? TEXT("urgency_urgent") : bRelaxed ? TEXT("urgency_relaxed") : TEXT("valid"))
					: (bUrgent ? TEXT("missing_urgency") : bRelaxed ? TEXT("number_urgency") : TEXT("invalid_urgency"));
			}
			const bool bStarted = StartPlanPoolArbitrationDryRun(Step.bHybrid, InjectKind, Lines);
			if (PlanArbitrationResultSerial != SerialBefore)
			{
				// Processed synchronously (offline answer, or not sent: the local fallback was recorded).
				RecordPlanArbitrationBatchModelRow(Step, FString());
				Advance();
				return;
			}
			if (!bStarted)
			{
				if (Waited > StartRetrySeconds)
				{
					AbortPlanPoolArbitrationBatch(*FString::Printf(TEXT("start_rejected:%s"), Lines.IsEmpty() ? TEXT("-") : *Lines[0]));
				}
				return;
			}
			PlanArbitrationBatchExpectedRequestId = PendingPlanArbitration.RequestId;
			PlanArbitrationBatchExpectedSerial = SerialBefore + 1;
			PlanArbitrationBatchPhase = 1;
			PlanArbitrationBatchStepStart = Now;
			return;
		}
		if (PlanArbitrationResultSerial >= PlanArbitrationBatchExpectedSerial
			&& LastPlanArbitrationResult.RequestId == PlanArbitrationBatchExpectedRequestId)
		{
			RecordPlanArbitrationBatchModelRow(Step, FString());
			Advance();
			return;
		}
		if (Waited > ResultTimeoutSeconds)
		{
			if (bPlanPoolArbitrationPending && PendingPlanArbitration.RequestId == PlanArbitrationBatchExpectedRequestId)
			{
				bPlanPoolArbitrationPending = false;
				PendingPlanArbitration = FNPCPlanArbitrationRequest();
			}
			RecordPlanArbitrationBatchModelRow(Step, TEXT("batch_wait_timeout"));
			Advance();
		}
		return;
	}
	default: // 3 reset
	{
		ResetPlanPoolExperiment(Lines);
		Advance();
		return;
	}
	}
}

void UNPCAutonomyComponent::FinishPlanArbitrationBatch(const FString& Status)
{
	using namespace PlanPoolArbitrationBatch;
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(PlanArbitrationBatchTimer);
	}
	bPlanArbitrationBatchRunning = false;
	if (!PlanPoolExperimentScenarioId.IsEmpty())
	{
		TArray<FString> Discard;
		ResetPlanPoolExperiment(Discard);
	}
	PlanPoolScoringPinnedWorldTime = -1.0;
	PlanArbitrationBatchBasis = FNPCPlanArbitrationContextBasis();

	int32 ModelRows = 0;
	int32 ValidRows = 0;
	int32 FallbackRows = 0;
	int32 CancelledRows = 0;
	int32 MismatchRows = 0;
	for (const FNPCPlanArbitrationBatchRow& Row : PlanArbitrationBatchRows)
	{
		if (Row.Mode == TEXT("local"))
		{
			continue;
		}
		++ModelRows;
		ValidRows += Row.bModelValid ? 1 : 0;
		FallbackRows += Row.bFallback ? 1 : 0;
		CancelledRows += Row.CancelReason.IsEmpty() ? 0 : 1;
		MismatchRows += (Row.CancelReason.IsEmpty() && (!Row.bInputMatchVariants || !Row.bInputMatchModes || !Row.bInputMatchOrder)) ? 1 : 0;
	}
	FString DetailPath;
	FString SummaryPath;
	const bool bWritten = WritePlanArbitrationBatchFiles(Status, DetailPath, SummaryPath);
	PlanPoolArbitration::Log(FString::Printf(
		TEXT("batch %s %s: model_rows=%d/%d expected, valid=%d fallback=%d cancelled=%d input_mismatch=%d local_rows=%d files=%s"),
		*PlanArbitrationBatchId,
		*Status,
		ModelRows,
		PlanArbitrationBatchExpectedModelRows,
		ValidRows,
		FallbackRows,
		CancelledRows,
		MismatchRows,
		PlanArbitrationBatchRows.Num() - ModelRows,
		bWritten ? TEXT("written") : TEXT("WRITE_FAILED")));
	PlanPoolArbitration::Log(FString::Printf(TEXT("batch detail: %s"), *DetailPath));
	PlanPoolArbitration::Log(FString::Printf(TEXT("batch summary: %s"), *SummaryPath));
	TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("batch_id"), PlanArbitrationBatchId);
	Payload->SetStringField(TEXT("status"), Status);
	Payload->SetStringField(TEXT("set_version"), PlanArbitrationBatchSetVersion);
	Payload->SetStringField(TEXT("prompt_version"), ULLMClient::GetPlanArbitrationPromptVersion());
	Payload->SetNumberField(TEXT("model_rows"), ModelRows);
	Payload->SetNumberField(TEXT("expected_model_rows"), PlanArbitrationBatchExpectedModelRows);
	Payload->SetNumberField(TEXT("valid"), ValidRows);
	Payload->SetNumberField(TEXT("fallback"), FallbackRows);
	Payload->SetNumberField(TEXT("cancelled"), CancelledRows);
	Payload->SetNumberField(TEXT("input_mismatch"), MismatchRows);
	Payload->SetStringField(TEXT("detail_csv"), DetailPath);
	Payload->SetStringField(TEXT("summary_csv"), SummaryPath);
	RecordResearchEvent(TEXT("plan_pool_arbitration_batch_finished"), Payload);
	if (GEngine)
	{
		const bool bClean = Status == TEXT("completed") && MismatchRows == 0 && ModelRows == PlanArbitrationBatchExpectedModelRows;
		GEngine->AddOnScreenDebugMessage(-1, 15.0f, bClean ? FColor::Green : FColor::Orange,
			FString::Printf(TEXT("[PlanPoolArbitration] batch %s: %d/%d rows, valid %d, mismatch %d (see log)"),
				*Status, ModelRows, PlanArbitrationBatchExpectedModelRows, ValidRows, MismatchRows));
	}
}

bool UNPCAutonomyComponent::WritePlanArbitrationBatchFiles(const FString& Status, FString& OutDetailPath, FString& OutSummaryPath) const
{
	using namespace PlanPoolArbitrationBatch;
	const FString Directory = FPaths::ProjectSavedDir() / TEXT("PlanPoolBatch");
	OutDetailPath = FPaths::ConvertRelativePathToFull(Directory / (PlanArbitrationBatchId + TEXT("_detail.csv")));
	OutSummaryPath = FPaths::ConvertRelativePathToFull(Directory / (PlanArbitrationBatchId + TEXT("_summary.csv")));

	// --- detail: one row per model request plus one local reference per scenario ---
	FString Detail = TEXT("batch_id,status,set_id,set_version,prompt_version,scenario,utterance,replicate,mode,seed,candidate_order,model,source,request_id,latency_ms,prompt_tokens,completion_tokens,local_resume,transport_ok,model_valid,fallback,fallback_reason,cancel_reason,final_resume,overrides_local,input_match_variants,input_match_modes,variant_input_hash,cross_input_hash,expected_candidate_order,input_match_order");
	for (int32 Slot = 1; Slot <= PlanColumns; ++Slot)
	{
		Detail += FString::Printf(TEXT(",p%d_id,p%d_goal,p%d_gate,p%d_score,p%d_local,p%d_model_raw,p%d_final,p%d_source"), Slot, Slot, Slot, Slot, Slot, Slot, Slot, Slot);
	}
	Detail += TEXT(",customer_urgency,summary,raw\n");
	for (const FNPCPlanArbitrationBatchRow& Row : PlanArbitrationBatchRows)
	{
		TArray<FString> Cells = {
			PlanArbitrationBatchId, Status, PlanArbitrationBatchSetId, PlanArbitrationBatchSetVersion,
			FString(ULLMClient::GetPlanArbitrationPromptVersion()), Row.Scenario, Row.Utterance,
			FString::FromInt(Row.Replicate), Row.Mode, FString::FromInt(Row.Seed), Row.CandidateOrder, Row.Model, Row.Source,
			FString::FromInt(Row.RequestId), FString::Printf(TEXT("%.0f"), Row.LatencyMs), FString::FromInt(Row.PromptTokens),
			FString::FromInt(Row.CompletionTokens), FString::FromInt(Row.LocalResumeID), Bool(Row.bTransportOk), Bool(Row.bModelValid),
			Bool(Row.bFallback), Row.FallbackReason, Row.CancelReason, FString::FromInt(Row.FinalResumeID), Bool(Row.bOverrides),
			Bool(Row.bInputMatchVariants), Bool(Row.bInputMatchModes), FString::Printf(TEXT("%08x"), Row.VariantInputHash),
			FString::Printf(TEXT("%08x"), Row.CrossInputHash), ExpectedCandidateOrder(Row.Replicate), Bool(Row.bInputMatchOrder) };
		for (int32 Slot = 0; Slot < PlanColumns; ++Slot)
		{
			if (Row.Plans.IsValidIndex(Slot))
			{
				const FNPCPlanArbitrationPlanOutcome& Plan = Row.Plans[Slot];
				Cells.Append({ FString::FromInt(Plan.PlanID), Plan.Goal, Plan.Gate, FString::Printf(TEXT("%.2f"), Plan.Score), Plan.Local, Plan.ModelRaw, Plan.Final, Plan.Source });
			}
			else
			{
				Cells.Append({ FString(), FString(), FString(), FString(), FString(), FString(), FString(), FString() });
			}
		}
		Cells.Add(Row.CustomerUrgency);
		Cells.Add(Row.Summary);
		Cells.Add(Row.Raw);
		TArray<FString> Escaped;
		for (const FString& Cell : Cells)
		{
			Escaped.Add(Csv(Cell));
		}
		Detail += FString::Join(Escaped, TEXT(",")) + TEXT("\n");
	}

	// --- summary: scenario x mode x assigned order, retaining failures in their assigned group ---
	FString Summary = TEXT("batch_id,status,set_id,set_version,prompt_version,scenario,utterance,mode,candidate_order,rows,model_valid,fallback,cancelled,invalid_rate,local_resume,resume_none");
	for (int32 Slot = 1; Slot <= PlanColumns; ++Slot)
	{
		Summary += FString::Printf(TEXT(",p%d_id,p%d_goal,p%d_resume,p%d_keep_suspended,p%d_abandon,p%d_replan"), Slot, Slot, Slot, Slot, Slot, Slot);
	}
	Summary += TEXT(",overrides_local,input_mismatch,mean_latency_ms,mean_prompt_tokens,mean_completion_tokens\n");
	TArray<FString> GroupOrder;
	TMap<FString, TArray<const FNPCPlanArbitrationBatchRow*>> Groups;
	for (const FNPCPlanArbitrationBatchRow& Row : PlanArbitrationBatchRows)
	{
		const FString Key = Row.Scenario + TEXT("|") + Row.Mode + TEXT("|") + ExpectedCandidateOrder(Row.Replicate);
		if (!Groups.Contains(Key))
		{
			GroupOrder.Add(Key);
		}
		Groups.FindOrAdd(Key).Add(&Row);
	}
	for (const FString& Key : GroupOrder)
	{
		const TArray<const FNPCPlanArbitrationBatchRow*>& Rows = Groups[Key];
		const FNPCPlanArbitrationBatchRow* First = Rows[0];
		const bool bLocal = First->Mode == TEXT("local");
		int32 Valid = 0;
		int32 Fallback = 0;
		int32 Cancelled = 0;
		int32 ResumeNone = 0;
		int32 Overrides = 0;
		int32 Mismatch = 0;
		int32 Timed = 0;
		double LatencySum = 0.0;
		double PromptSum = 0.0;
		double CompletionSum = 0.0;
		TArray<int32> SlotIDs;
		TArray<FString> SlotGoals;
		for (const FNPCPlanArbitrationBatchRow* Row : Rows)
		{
			for (const FNPCPlanArbitrationPlanOutcome& Plan : Row->Plans)
			{
				if (!SlotIDs.Contains(Plan.PlanID) && SlotIDs.Num() < PlanColumns)
				{
					SlotIDs.Add(Plan.PlanID);
					SlotGoals.Add(Plan.Goal);
				}
			}
		}
		TArray<int32> Counts;
		Counts.SetNumZeroed(PlanColumns * 4);
		for (const FNPCPlanArbitrationBatchRow* Row : Rows)
		{
			Fallback += Row->bFallback ? 1 : 0;
			Cancelled += Row->CancelReason.IsEmpty() ? 0 : 1;
			const bool bPairedInput = Row->bInputMatchVariants && Row->bInputMatchModes && Row->bInputMatchOrder;
			Mismatch += (!bLocal && Row->CancelReason.IsEmpty() && !bPairedInput) ? 1 : 0;
			if (Row->bTransportOk)
			{
				++Timed;
				LatencySum += Row->LatencyMs;
				PromptSum += Row->PromptTokens;
				CompletionSum += Row->CompletionTokens;
			}
			Valid += Row->bModelValid ? 1 : 0;
			if (!bLocal && (!Row->bModelValid || !bPairedInput))
			{
				continue;
			}
			Overrides += Row->bOverrides ? 1 : 0;
			ResumeNone += Row->FinalResumeID == 0 ? 1 : 0;
			for (const FNPCPlanArbitrationPlanOutcome& Plan : Row->Plans)
			{
				const int32 Slot = SlotIDs.IndexOfByKey(Plan.PlanID);
				if (Slot == INDEX_NONE)
				{
					continue;
				}
				const int32 Column = Plan.Final == TEXT("resume") ? 0 : Plan.Final == TEXT("keep_suspended") ? 1 : Plan.Final == TEXT("abandon") ? 2 : 3;
				++Counts[Slot * 4 + Column];
			}
		}
		TArray<FString> Cells = {
			PlanArbitrationBatchId, Status, PlanArbitrationBatchSetId, PlanArbitrationBatchSetVersion,
			FString(ULLMClient::GetPlanArbitrationPromptVersion()), First->Scenario, First->Utterance,
			First->Mode, ExpectedCandidateOrder(First->Replicate), FString::FromInt(Rows.Num()),
			bLocal ? FString(TEXT("n/a")) : FString::FromInt(Valid), FString::FromInt(Fallback),
			FString::FromInt(Cancelled),
			bLocal ? FString(TEXT("n/a")) : FString::Printf(TEXT("%.3f"), Rows.Num() > 0 ? 1.0 - static_cast<double>(Valid) / Rows.Num() : 0.0),
			FString::FromInt(First->LocalResumeID), FString::FromInt(ResumeNone) };
		for (int32 Slot = 0; Slot < PlanColumns; ++Slot)
		{
			if (SlotIDs.IsValidIndex(Slot))
			{
				Cells.Append({ FString::FromInt(SlotIDs[Slot]), SlotGoals[Slot],
					FString::FromInt(Counts[Slot * 4]), FString::FromInt(Counts[Slot * 4 + 1]),
					FString::FromInt(Counts[Slot * 4 + 2]), FString::FromInt(Counts[Slot * 4 + 3]) });
			}
			else
			{
				Cells.Append({ FString(), FString(), FString(), FString(), FString(), FString() });
			}
		}
		Cells.Append({ bLocal ? FString(TEXT("n/a")) : FString::FromInt(Overrides), FString::FromInt(Mismatch),
			FString::Printf(TEXT("%.0f"), Timed > 0 ? LatencySum / Timed : 0.0),
			FString::Printf(TEXT("%.1f"), Timed > 0 ? PromptSum / Timed : 0.0),
			FString::Printf(TEXT("%.1f"), Timed > 0 ? CompletionSum / Timed : 0.0) });
		TArray<FString> Escaped;
		for (const FString& Cell : Cells)
		{
			Escaped.Add(Csv(Cell));
		}
		Summary += FString::Join(Escaped, TEXT(",")) + TEXT("\n");
		PlanPoolArbitration::Log(FString::Printf(
			TEXT("batch summary %s: rows=%d valid=%s fallback=%d cancelled=%d mismatch=%d"),
			*Key,
			Rows.Num(),
			bLocal ? TEXT("n/a") : *FString::FromInt(Valid),
			Fallback,
			Cancelled,
			Mismatch));
	}

	const bool bDetail = FFileHelper::SaveStringToFile(Detail, *OutDetailPath, FFileHelper::EEncodingOptions::ForceUTF8);
	const bool bSummary = FFileHelper::SaveStringToFile(Summary, *OutSummaryPath, FFileHelper::EEncodingOptions::ForceUTF8);
	return bDetail && bSummary;
}
