// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "CafeServiceManagerActor.h"
#include "Components/ActorComponent.h"
#include "NPCAutonomyTypes.h"
#include "NPCMemoryTypes.h"
#include "NPCEmotionTypes.h"
#include "NPCAutonomyComponent.generated.h"

class ULLMClient;
class FJsonObject;
class UNPCActionQueueComponent;
class UNPCAutonomyActionSet;
class UNPCEmotionComponent;
class UNPCMemoryComponent;
class UNPCResearchLoggerComponent;
class UAnimSequenceBase;
class UAnimMontage;
class AWaterablePlantActor;
struct FCafeWorldSnapshot;

enum class EPlanPoolValidationRun : uint8
{
	Regression,
	Continuity,
	SimulatedInterruptions,
	PlayerInterruptions,
	Comparison
};

enum class ENPCAutonomyRuntimePhase : uint8
{
	None,
	EmotionReaction,
	BuiltInQueue,
	SocialSeatEntering,
	SocialSeatSession,
	SocialSeatExiting,
	BlueprintPreMove,
	BlueprintExecuting,
	BlueprintReturnMove
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(
	FNPCAutonomyDecisionMadeSignature,
	const FString&,
	ActivityID,
	const FString&,
	Reason);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(
	FNPCAutonomyActivityFinishedSignature,
	const FString&,
	ActivityID,
	bool,
	bInterrupted);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(
	FNPCAutonomyBlueprintActivityRequestedSignature,
	const FString&,
	ActivityID,
	const FString&,
	TargetSceneTag);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(
	FNPCAutonomyBlueprintActivityAbortedSignature,
	const FString&,
	ActivityID,
	const FString&,
	Reason);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(
	FNPCExpressionIntentChangedSignature,
	const FString&,
	ExpressionIntent,
	const FString&,
	EmotionLabel);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(
	FNPCAutonomyEmbodiedGestureRequestedSignature,
	const FString&,
	BodyChannel,
	const FString&,
	GestureTag);

// One thing the NPC "has on her mind", with a 0-100 strength. Computed on demand from the real state
// (plants, motives, unfinished plan); it is never stored as a second source of truth.
struct FNPCConcern
{
	FString Id;
	FString Kind;
	FString Detail;
	float Score = 0.0f;
	bool bUnfinished = false;
};

struct FNPCSuspendedPlanPanelData
{
	int32 PlanID = 0;
	FString Goal;
	FString CurrentStep;
	FString InterruptionReason;
	ENPCPlanGate Gate = ENPCPlanGate::Blocked;
	FString GateReason;
	float ConcernScore = 0.0f;
	FString ConcernBreakdown;
	ENPCPlanOutcome LastOutcome = ENPCPlanOutcome::KeepSuspended;
	bool bReleased = false;
	int32 ResumeCount = 0;
	int32 ResumeFailureCount = 0;
	float RetrySecondsRemaining = 0.0f;
	bool bInjectedByExperiment = false;
};

// One pool entry as judged by the local resolver. Produced by ComputePlanPoolLocalDecision (read-only).
struct FNPCPlanPoolCandidateResult
{
	int32 PlanID = 0;
	FString Goal;
	FString CurrentStep;
	ENPCPlanGate Gate = ENPCPlanGate::Blocked;
	FString GateReason;
	float Score = 0.0f;
	FString ScoreBreakdown;
	ENPCPlanOutcome Recommendation = ENPCPlanOutcome::KeepSuspended;
	FString RecommendationReason;
};

// The local default decision for the whole pool. The same object is used for a dry-run and for execution.
struct FNPCPlanPoolLocalDecision
{
	// 0 = nothing to resume.
	int32 SelectedPlanID = 0;
	// Best Ready plan that lost to a stronger rival concern (0 = none).
	int32 OutcompetedPlanID = 0;
	FString RivalId;
	float RivalScore = 0.0f;
	FString Recommendation;
	TArray<FNPCPlanPoolCandidateResult> Candidates;
};

// Everything captured when a plan-pool arbitration request is sent (D-009 research dry-run). The response is only
// accepted if the scenario, the pool fingerprint and every candidate gate are still the same.
struct FNPCPlanArbitrationRequest
{
	int32 RequestId = 0;
	// "llm" (gates only) or "hybrid" (gates + scores + local default).
	FString Mode;
	// false = research dry-run, true = apply the validated whole-pool result to the loaded experiment scenario.
	bool bExecute = false;
	bool bScoresProvided = false;
	// "llm_api" or "injected:<kind>" (synthetic response for validation tests, no network).
	FString Source;
	FString ScenarioId;
	FString ScenarioVersion;
	int32 Seed = 0;
	double ScenarioLoadedWorldTime = -1.0;
	FString PoolFingerprint;
	TArray<int32> CandidateOrder;
	TMap<int32, ENPCPlanGate> Gates;
	TMap<int32, float> Scores;
	FNPCPlanPoolLocalDecision LocalDecision;
	double SentPlatformSeconds = 0.0;
	double SentWorldTime = 0.0;
	FString Model;
	FString ContextJson;
};

// One arbitrated step-switch run (experiment only; NPCAutonomyStepSwitchExperiment.cpp). Bookkeeping and logging only:
// the plan, queue and pool remain the single execution state. At most one decision request per run.
// D-015: one "when to switch" judgment in normal play, bound to the step that was running when the player spoke.
struct FNPCSwitchJudgmentState
{
	bool bPending = false;
	bool bFrozeWork = false;
	bool bLocalFinishFirst = false; // Fixed-weight local result; also the fallback for an invalid model reply.
	bool bFinishFirst = false;
	FString Mode, ActivityID, OldBreakdown, Source, Urgency, Reason;
	int32 PlanID = 0;
	int32 StepIndex = -1;
	float Remaining = -1.0f;
	float OldScore = 0.0f;
	float CustomerScore = 0.0f;
	double StartedRealTime = 0.0;
	uint64 ResolvedFrame = 0;
};

struct FNPCStepSwitchArbitration
{
	// local | llm | hybrid. Empty = legacy forced / local_score command.
	FString Mode;
	FString RunId;
	int32 RunSerial = 0;
	FString UtteranceId;
	FString Utterance;
	// Offline synthetic reply kind; empty = real request (llm / hybrid) or none (local).
	FString InjectKind;
	float InjectDelay = 0.0f;
	// 3 = step_switch_prompt_v3 + context_v3 (default); 2 / 1 = frozen v2 / v1 pairs for reproduction.
	int32 PromptVersion = 3;
	float DecisionTimeout = 0.0f;
	// llm_api | injected:<kind> | local
	FString Source;
	// model_trial | engineering_injection | local_reference
	FString DataClass;
	FString Model;
	// Local suggestion frozen at the pause; the only allowed fallback.
	FString LocalSuggestion;
	FString SharedContextJson;
	FString ContextJson;
	uint32 SharedContextCrc = 0;
	int32 RequestId = 0;
	bool bRequested = false;
	bool bAwaiting = false;
	bool bDecisionReady = false;
	double SentWorldTime = -1.0;
	double SentPlatformSeconds = 0.0;
	double DecidedWorldTime = -1.0;
	double ScenarioLoadedWorldTime = -1.0;
	double LatencySeconds = -1.0;
	FString RawReply;
	FString ReportedUrgency;
	FString RawDecision;
	// Internal decision the valid model label maps to (v1 labels map to themselves).
	FString ModelDecisionInternal;
	FString ModelReason;
	bool bModelValid = false;
	FString FinalDecision;
	// model | fallback | local
	FString DecisionSource;
	FString FallbackReason;
	int32 PromptTokens = 0;
	int32 CompletionTokens = 0;
	float RemainingAtReply = -1.0f;
	float MoistureAtReply = -1.0f;
};

// One validated final outcome. This is built only after transport / JSON / gate validation and is then either
// logged (dry-run) or passed as a complete set to the experiment-only execute preflight.
struct FNPCPlanArbitrationFinalDecision
{
	int32 PlanID = 0;
	ENPCPlanGate Gate = ENPCPlanGate::Blocked;
	ENPCPlanOutcome Outcome = ENPCPlanOutcome::KeepSuspended;
	FString Source;
	FString Reason;
};

// Result of applying a complete arbitration answer. Preflight cancellation never mutates the pool.
struct FNPCPlanArbitrationExecutionResult
{
	bool bApplied = false;
	bool bCancelled = false;
	FString Reason;
	int32 ResumePlanID = 0;
	bool bResumeStarted = false;
	bool bResumeFailed = false;
	int32 AbandonedCount = 0;
	int32 KeptCount = 0;
};

// Outcome of the last processed arbitration (read by the automated test run; logging only).
// Per-plan result of one processed arbitration (local default, what the model said, what was finally used).
struct FNPCPlanArbitrationPlanOutcome
{
	int32 PlanID = 0;
	FString Goal;
	FString Gate;
	float Score = 0.0f;
	FString Local;
	// Outcome parsed from the model answer even when the whole answer was rejected; "-" if none.
	FString ModelRaw;
	FString Final;
	FString Source;
};

struct FNPCPlanArbitrationResult
{
	int32 RequestId = 0;
	FString ScenarioId;
	int32 Seed = 0;
	FString Model;
	// The exact context JSON that was sent (or would have been sent) and the raw model content / error.
	FString ContextJson;
	FString RawContent;
	bool bTransportOk = false;
	TArray<FNPCPlanArbitrationPlanOutcome> PlanOutcomes;
	FString Mode;
	FString Source;
	bool bFallback = false;
	FString FallbackReason;
	int32 LocalResumeID = 0;
	int32 FinalResumeID = 0;
	bool bOverrides = false;
	FString OverrideText;
	bool bPoolUnchanged = false;
	int32 PlansTotal = 0;
	int32 PlansWithFinal = 0;
	bool bInvalidAllAbandoned = true;
	bool bFinalResumeIsReady = true;
	// A final outcome outside its gate's allowed set (must never happen; fallback restores the local default).
	bool bFinalOutsideGate = false;
	int32 PromptTokens = 0;
	int32 CompletionTokens = 0;
	double LatencyMs = 0.0;
	FString CustomerUrgency; // Valid model enum only; never a local/fallback inference.
	FString Summary;
	bool bExecuteRequested = false;
	bool bExecutionApplied = false;
	bool bExecutionCancelled = false;
	FString ExecutionReason;
	int32 AppliedResumeID = 0;
	bool bResumeStarted = false;
	bool bResumeFailed = false;
	int32 AppliedAbandonCount = 0;
	int32 AppliedKeepCount = 0;
};

// Context values that are not part of the plan pool (world / NPC). An arbitration batch captures them once so every
// request of the batch carries identical values; otherwise they are read live.
struct FNPCPlanArbitrationContextBasis
{
	bool bValid = false;
	FString ServicePhase = TEXT("unknown");
	FString PlayerPose = TEXT("unknown");
	FString Emotion;
	bool bEmotionValues = false;
	float Valence = 0.0f;
	float Arousal = 0.0f;
	float Mood = 0.0f;
	int32 Energy = 0;
	int32 Boredom = 0;
	int32 TaskPressure = 0;
};

// One step of Cafe.PlanPool.Arbitration.Batch: 0 load, 1 local record, 2 model dry-run, 3 reset.
struct FNPCPlanArbitrationBatchStep
{
	int32 Kind = 0;
	FString Scenario;
	int32 Replicate = 0;
	bool bHybrid = false;
	bool bInjectOfflineFallback = false;
};

// One row of the batch detail CSV (one model request, or one local reference per scenario).
struct FNPCPlanArbitrationBatchRow
{
	int32 Replicate = 0;
	FString Scenario;
	FString Utterance;
	FString Mode;
	int32 Seed = 0;
	FString CandidateOrder;
	FString Model;
	FString Source;
	int32 RequestId = 0;
	double LatencyMs = 0.0;
	int32 PromptTokens = 0;
	int32 CompletionTokens = 0;
	int32 LocalResumeID = 0;
	bool bTransportOk = false;
	// true only when the model answer itself passed validation and was used (never for a fallback).
	bool bModelValid = false;
	bool bFallback = false;
	FString FallbackReason;
	// Batch-level reason when no result could be recorded normally (wait timeout, abort).
	FString CancelReason;
	int32 FinalResumeID = 0;
	bool bOverrides = false;
	bool bInputMatchVariants = false;
	bool bInputMatchModes = false;
	bool bInputMatchOrder = false;
	uint32 VariantInputHash = 0;
	uint32 CrossInputHash = 0;
	TArray<FNPCPlanArbitrationPlanOutcome> Plans;
	FString Raw;
	FString CustomerUrgency; // Valid model enum only; never a local/fallback inference.
	FString Summary;
};

// One step of Cafe.PlanPool.Arbitration.RunAll.
struct FNPCPlanArbitrationAutoStep
{
	// 0 load, 1 local dry-run, 2 model dry-run, 3 inject, 5 check unchanged,
	// 6 stale test (resets the scenario), 7 reset, 8 allowed-outcomes check of the real context JSON.
	int32 Kind = 0;
	FString Scenario;
	FString Arg;
	bool bHybrid = false;
	bool bExpectFallback = false;
};

// One isolated mutating check in Cafe.PlanPool.Arbitration.RunExecuteAll.
struct FNPCPlanArbitrationExecuteAutoStep
{
	FString Name;
	FString Scenario;
	FString InjectKind;
	bool bHybrid = false;
	bool bArmResumeFailure = false;
	bool bExpectFallback = false;
	bool bExpectReplanCancel = false;
	bool bExpectStaleCancel = false;
	bool bExpectResumeFailure = false;
	bool bExpectResume = false;
	int32 ExpectedAbandonCount = -1;
	int32 ExpectedKeepCount = -1;
};

// Read-only view of the plan state for the hotkey UI panel (see UCafePlanPanelWidget).
struct FNPCPlanPanelData
{
	ENPCAutonomyPlanStatus Status = ENPCAutonomyPlanStatus::None;
	FString Goal;
	FString Trigger;
	FString Commitment;
	TArray<FString> Steps;
	int32 CurrentStepIndex = 0;
	FString CurrentActivity;
	bool bDecisionPending = false;
	FString ServiceState;
	bool bWaitingForRelease = false;
	double OrderWaitSilenceSeconds = 0.0;
	bool bHasPlanConcern = false;
	float PlanConcern = 0.0f;
	float PlanKeepThreshold = 0.0f;
	FString PlanConcernBreakdown;
	TArray<FNPCConcern> Concerns;
	float Pressure = 0.0f;
	float TriggerPressure = 0.0f;
	FString LastFailureReason;
	FString Condition;
	int32 MaxSuspendedPlans = 0;
	TArray<FNPCSuspendedPlanPanelData> SuspendedPlans;
	TArray<FString> History;
	// Plan-pool experiment (empty ScenarioId = none loaded).
	FString ExperimentScenarioId;
	int32 ExperimentSeed = 0;
	bool bExperimentFrozen = false;
	int32 ExperimentInjectedPlanCount = 0;
	bool bExperimentExecuted = false;
};

UCLASS(ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class LLMNPCPROTOTYPE_API UNPCAutonomyComponent : public UActorComponent
{
	GENERATED_BODY()

	// Read-only access for the on-demand world snapshot; it must never write component state.
	friend class UCafeWorldSnapshotSubsystem;

public:
	UNPCAutonomyComponent();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy")
	bool bAutonomyEnabled;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Decision")
	ENPCAutonomyDecisionMode DecisionMode;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Validation")
	bool bFastValidationMode;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Validation", meta = (ClampMin = "1.0"))
	float FastValidationMotiveTimeScale;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Validation")
	bool bShowFastValidationDebug;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Validation")
	bool bForceFirstPhoneActivityForValidation;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Validation")
	bool bEnableMultiStepPlanValidationScenario;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Validation")
	FName MultiStepPlanValidationWorldTag;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Validation")
	bool bAutoInterruptMultiStepValidationPlan;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Validation", meta = (ClampMin = "0.1"))
	float MultiStepValidationInterruptDelaySeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Timing", meta = (ClampMin = "0.1"))
	float EvaluationIntervalSeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Timing", meta = (ClampMin = "0.0"))
	float InitialIdleDelaySeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Timing", meta = (ClampMin = "0.0"))
	float DelayAfterActivitySeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Timing", meta = (ClampMin = "0.0"))
	float PostPlanFreeActivitySeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Timing", meta = (ClampMin = "0.0"))
	float DelayAfterPlayerInteractionSeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Timing", meta = (ClampMin = "0.0"))
	float DecisionErrorRetrySeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Timing", meta = (ClampMin = "0.0"))
	float MinimumSecondsBetweenLLMDecisions;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Timing", meta = (ClampMin = "0.0"))
	float DelayBetweenPlanStepsSeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Timing", meta = (ClampMin = "0.0"))
	float WaitDecisionCooldownSeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|State")
	FNPCAutonomyMotiveState MotiveState;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|State")
	FNPCAutonomyResourceState ResourceState;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|State", meta = (ClampMin = "0.0"))
	float BoredomIncreasePerIdleSecond;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|State", meta = (ClampMin = "0.0", ClampMax = "100.0"))
	float BoredomDecisionThresholdMin;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|State", meta = (ClampMin = "0.0", ClampMax = "100.0"))
	float BoredomDecisionThresholdMax;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|State", meta = (ClampMin = "0.0", ClampMax = "100.0"))
	float DutyDecisionThreshold;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|State", meta = (ClampMin = "0.0"))
	float DutyIncreasePerSecondWithTask;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|State", meta = (ClampMin = "0.0"))
	float DutyDecayPerSecond;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|State", meta = (ClampMin = "0.0"))
	float ServiceTransitionEnergyCost;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|State", meta = (ClampMin = "0.0"))
	float IdleEnergyRecoveryPerSecond;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Plan", meta = (ClampMin = "1", ClampMax = "6"))
	int32 MaxPlanSteps;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Plan")
	bool bResumeTaskPlansAfterService;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Ambient")
	bool bEnableAmbientBehaviorLayer;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Ambient", meta = (ClampMin = "0.0"))
	float AmbientOpportunitiesPerMinute;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Ambient", meta = (ClampMin = "0.0"))
	float MinimumSecondsBetweenAmbientActivities;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Ambient", meta = (ClampMin = "1.0"))
	float MaximumQuietIdleSecondsBeforeAmbient;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Seat", meta = (ClampMin = "0.0", ClampMax = "100.0"))
	float SofaRestEnergyThreshold;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Seat", meta = (ClampMin = "1", ClampMax = "10"))
	int32 SeatedIdleLoopCount;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Seat", meta = (ClampMin = "1", ClampMax = "20"))
	int32 SocialSeatedIdleLoopCount;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Seat")
	bool bRequireServedStateForNaturalSocialSit;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Seat", meta = (ClampMin = "5.0", ClampMax = "120.0"))
	float SeatInvitationTimeoutSeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Seat", meta = (ClampMin = "0.0"))
	float SeatInvitationDeclineCooldownSeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Seat")
	FString SeatInvitationText;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Seat")
	TSoftObjectPtr<UAnimSequenceBase> SitDownAnimation;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Seat")
	TSoftObjectPtr<UAnimSequenceBase> SeatedIdleAnimation;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Seat")
	TSoftObjectPtr<UAnimSequenceBase> SeatedConversationAnimation;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Seat")
	TSoftObjectPtr<UAnimSequenceBase> StandUpAnimation;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Seat", meta = (ClampMin = "0.0", ClampMax = "10.0"))
	float SeatedConversationOpeningDelaySeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Seat", meta = (ClampMin = "15.0", ClampMax = "600.0"))
	float SeatedConversationInactivityTimeoutSeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Seat", meta = (ClampMin = "1", ClampMax = "4"))
	int32 SeatedConversationIdleLoopsPerCycle;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|LLM")
	FString AutonomyModelName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Memory")
	bool bEnableMemoryEmotionCycle;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Memory|Spontaneous Recall")
	bool bEnableSpontaneousRecall;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Memory|Spontaneous Recall", meta = (ClampMin = "0.0"))
	float BaseSpontaneousRecallOpportunitiesPerMinute;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Memory|Spontaneous Recall", meta = (ClampMin = "0.0"))
	float MinimumSecondsBetweenRecallAppraisals;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Memory|Spontaneous Recall", meta = (ClampMin = "0.0"))
	float PostPlanRecallBoostDurationSeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Memory|Spontaneous Recall", meta = (ClampMin = "1.0"))
	float PostPlanRecallOpportunityMultiplier;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Memory|Validation",
		meta = (DisplayName = "Seed Demo Memories For Validation",
			ToolTip = "Adds several context-sensitive demo memories once, without duplicating existing entries."))
	bool bSeedPositiveMemoryForValidation;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Memory|Validation",
		meta = (ToolTip = "Forces the first eligible demo recall to pass its probability check."))
	bool bForceFirstValidationRecall;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Memory|Validation",
		meta = (ToolTip = "Prevents demo memories from appearing before the NPC has encountered the player."))
	bool bWaitForPlayerEncounterBeforeValidation;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Emotion|Performance")
	bool bPlayVisibleMemoryReaction;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Emotion|Performance")
	bool bEnableConcurrentExpressionOverlay;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Emotion|Performance")
	bool bAllowBlockingStrongMemoryReactions;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Emotion|Performance")
	TSoftObjectPtr<UAnimSequenceBase> PositiveMemoryReactionAnimation;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Emotion|Performance")
	TSoftObjectPtr<UAnimSequenceBase> NegativeMemoryReactionAnimation;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Emotion|Performance")
	TSoftObjectPtr<UAnimSequenceBase> HighArousalNegativeMemoryReactionAnimation;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Emotion|Performance", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float HighArousalNegativeReactionThreshold;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Emotion|Performance")
	TSoftObjectPtr<UAnimSequenceBase> NeutralMemoryReactionAnimation;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Emotion|Performance", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float ExpressionMorphStrength;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Emotion|Performance", meta = (ClampMin = "0.1"))
	float ExpressionMorphDurationSeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Emotion|Performance", meta = (ClampMin = "0.1"))
	float ConcurrentExpressionLeadDurationSeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Emotion|Performance", meta = (ClampMin = "0.0", ClampMax = "2.0"))
	float ExpressionFadeInDurationSeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Emotion|Performance", meta = (ClampMin = "0.0", ClampMax = "3.0"))
	float ExpressionFadeOutDurationSeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Emotion|Performance")
	bool bShowPlanSurfaceThoughts;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Emotion|Performance", meta = (ClampMin = "0.0", ClampMax = "15.0"))
	float PlanThoughtDelayAfterMemorySeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Expression|Blink")
	bool bEnableAutomaticBlinking;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Expression|Blink", meta = (ClampMin = "0.1"))
	float BlinkIntervalMinSeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Expression|Blink", meta = (ClampMin = "0.1"))
	float BlinkIntervalMaxSeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Expression|Blink", meta = (ClampMin = "0.02", ClampMax = "0.5"))
	float BlinkClosedDurationSeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Expression|Blink", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float BlinkStrength;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Expression|Blink", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float DoubleBlinkChance;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Embodied Response")
	bool bEnableEmbodiedResponseCoordination;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Embodied Response")
	bool bPreservePhoneActivityUntilLLMResponse;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Embodied Response")
	bool bPreserveAutonomyActivityUntilLLMResponse;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Embodied Response", meta = (ClampMin = "1.0", ClampMax = "30.0"))
	float EmbodiedResponseResumeFallbackSeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Embodied Response", meta = (ClampMin = "1.0", ClampMax = "30.0"))
	float InteractiveFacingFallbackSeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Embodied Response")
	bool bEnableInternalEmbodiedGestureAnimations;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Embodied Response")
	TSoftObjectPtr<UAnimSequenceBase> StartledReactionAnimation;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Embodied Response")
	TSoftObjectPtr<UAnimSequenceBase> ShushGestureAnimation;

	// D-014 research mode ON: gesture played when she thanks the player for watering (existing greeting montage).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Research Mode")
	TSoftObjectPtr<UAnimMontage> ResearchThanksGestureMontage;

	// Minimum time she stays in place for the thanks before autonomy may start the next step.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Research Mode", meta = (ClampMin = "0.5", ClampMax = "10.0"))
	float ResearchThanksHoldSeconds;

	// Face the player only when they are this close (cm); otherwise face the watered plant.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Research Mode", meta = (ClampMin = "100.0"))
	float ResearchThanksFacePlayerMaxDistance;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Embodied Response|Startle")
	bool bEnablePlayerSpeechStartle;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Embodied Response|Startle", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float PlayerSpeechStartleBaseChance;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Embodied Response|Startle", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float PlayerSpeechStartleFocusWeight;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Embodied Response|Startle", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float PlayerSpeechStartleUnexpectednessWeight;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Embodied Response|Startle", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float PlayerSpeechStartleRearWeight;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Embodied Response|Startle", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float PlayerSpeechStartleExpectedConversationPenalty;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Embodied Response|Startle", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float PlayerSpeechStartleMaximumChance;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Embodied Response|Startle", meta = (ClampMin = "0.0"))
	float PlayerSpeechStartleCooldownSeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Embodied Response|Startle", meta = (ClampMin = "1.0"))
	float PlayerSpeechStartleMaximumDistance;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Embodied Response|Startle", meta = (ClampMin = "0.1"))
	float PlayerSpeechStartleFullUnexpectednessSeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Embodied Response|Startle", meta = (ClampMin = "0.1"))
	float PlayerSpeechStartleExpressionSeconds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Validation")
	bool bForceNextPlayerSpeechStartle;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Memory")
	FString CharacterDescription;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Activities")
	TSoftObjectPtr<UNPCAutonomyActionSet> ActionSet;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Activities|Fallback")
	TArray<FNPCAutonomyActivityDefinition> Activities;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Context")
	FNPCAutonomyPlayerContext PlayerContext;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Context")
	TMap<FName, bool> WorldStateTags;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Runtime")
	FString CurrentActivityID;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Runtime")
	FString LastDecisionReason;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Runtime")
	FString LastDecisionContextJson;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Runtime")
	FString LastDecisionTrigger;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Runtime")
	float CurrentBoredomDecisionThreshold;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Runtime")
	FNPCAutonomyPlan ActivePlan;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Plan Pool")
	TArray<FNPCSuspendedPlan> SuspendedPlans;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Plan Pool", meta = (ClampMin = "1", ClampMax = "8"))
	int32 MaxSuspendedPlans = 3;

	// Fixed wait before a suspended plan whose resume failed to start may compete for resumption again.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Plan Pool", meta = (ClampMin = "0.0"))
	float SuspendedPlanResumeRetrySeconds = 5.0f;

	// How long the customer's own invitation to sit with them stays valid as consent, so that a sit_with_player
	// step started within this time does not ask for permission again.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Seat", meta = (ClampMin = "0.0"))
	float PlayerSeatConsentValidSeconds = 90.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Memory")
	FString LastAppraisedMemorySummary;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Memory")
	FString LastAppraisalInterpretation;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Memory")
	float LastSpontaneousRecallOpportunityProbability;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Emotion")
	FString CurrentEmotionLabel;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Emotion")
	FString CurrentExpressionIntent;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Metrics")
	int32 TotalDecisionRequests;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Metrics")
	int32 TotalContextCharactersSent;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Metrics")
	int32 TotalPlansCreated;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Metrics")
	int32 TotalPlanStepsStarted;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Metrics")
	int32 TotalPlanInterruptions;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Metrics")
	int32 TotalPlansResumed;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Metrics")
	int32 TotalAmbientActivitiesStarted;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Metrics")
	int64 TotalAutonomyPromptTokens;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Metrics")
	int64 TotalAutonomyCompletionTokens;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Metrics")
	int64 TotalAutonomyCachedPromptTokens;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Metrics")
	int32 TotalAppraisalRequests;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Metrics")
	int64 TotalAppraisalPromptTokens;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NPC Autonomy|Metrics")
	int64 TotalAppraisalCompletionTokens;

	UPROPERTY(BlueprintAssignable, Category = "NPC Autonomy")
	FNPCAutonomyDecisionMadeSignature OnAutonomyDecisionMade;

	UPROPERTY(BlueprintAssignable, Category = "NPC Autonomy")
	FNPCAutonomyDecisionMadeSignature OnAutonomyActivityStarted;

	UPROPERTY(BlueprintAssignable, Category = "NPC Autonomy")
	FNPCAutonomyActivityFinishedSignature OnAutonomyActivityFinished;

	UPROPERTY(BlueprintAssignable, Category = "NPC Autonomy|Blueprint Activities")
	FNPCAutonomyBlueprintActivityRequestedSignature OnBlueprintActivityRequested;

	UPROPERTY(BlueprintAssignable, Category = "NPC Autonomy|Blueprint Activities")
	FNPCAutonomyBlueprintActivityAbortedSignature OnBlueprintActivityAborted;

	UPROPERTY(BlueprintAssignable, Category = "NPC Autonomy|Emotion")
	FNPCExpressionIntentChangedSignature OnNPCExpressionIntentChanged;

	UPROPERTY(BlueprintAssignable, Category = "NPC Autonomy|Embodied Response")
	FNPCAutonomyEmbodiedGestureRequestedSignature OnEmbodiedGestureRequested;

	UFUNCTION(BlueprintCallable, Category = "NPC Autonomy")
	void SetAutonomyEnabled(bool bEnabled);

	UFUNCTION(BlueprintCallable, Category = "NPC Autonomy")
	void EvaluateAutonomyNow();

	UFUNCTION(BlueprintCallable, Category = "NPC Autonomy")
	void ForceAutonomyDecisionNow(const FString& Trigger = TEXT("manual_debug"));

	UFUNCTION(BlueprintCallable, Category = "NPC Autonomy|Validation")
	void ActivateMultiStepPlanValidationScenario();

	UFUNCTION(BlueprintCallable, Category = "NPC Autonomy|Seat|Validation")
	bool ForceSeatActivityForValidation(const FString& FurnitureID = TEXT("sofa01"));

	UFUNCTION(BlueprintCallable, Category = "NPC Autonomy|Seat|Validation")
	bool ForceSitOppositePlayerForValidation();

	// Moisture added to the bound plant per second while the watering animation actually plays.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Watering", meta = (ClampMin = "0.1"))
	float WateringMoisturePerSecond = 5.0f;

	// Upper bound on animation loops queued for one watering pass.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Watering", meta = (ClampMin = "1"))
	int32 MaxWateringAnimationLoops = 8;

	// --- Suspended plan while the customer is choosing (service state WaitingForOrder) ---
	// A suspended plan stays parked in WaitingForOrder until the player releases the NPC ("go ahead, I'll
	// call you") or the player has been silent long enough for her to excuse herself.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Order Wait")
	bool bEnablePlayerReleaseResume = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Order Wait")
	bool bEnableOrderWaitSilencePrompt = true;

	// Upper cap: after this much player silence she excuses herself even if her concern is weak.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Order Wait", meta = (ClampMin = "5.0"))
	float OrderWaitSelfReleaseSilenceSeconds = 90.0f;

	// She excuses herself when (strongest plant concern + silence seconds * this rate) reaches ReleasePressure.
	// A drier plant, or one she already started on, therefore makes her ask to leave sooner.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Order Wait", meta = (ClampMin = "0.0"))
	float OrderWaitSilencePressurePerSecond = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Order Wait", meta = (ClampMin = "1.0"))
	float OrderWaitReleasePressure = 110.0f;

	// Never excuse herself within this many seconds of the customer's last words or her own last reply.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Order Wait", meta = (ClampMin = "0.0"))
	float OrderWaitMinSilenceSeconds = 8.0f;

	// Seconds of player silence before she gently asks about the order when she has no suspended plan.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Order Wait", meta = (ClampMin = "5.0"))
	float OrderWaitNudgeSilenceSeconds = 60.0f;

	// Delay between the release (player's or her own line) and the plan actually resuming.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Order Wait", meta = (ClampMin = "0.0"))
	float ReleaseResumeDelaySeconds = 5.0f;

	// When true the two spontaneous order-wait utterances (excuse herself / gentle nudge) are worded by the
	// model from an intent description. The fixed lines below are only a fallback when the request fails.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Order Wait")
	bool bGenerateOrderWaitLinesWithLLM = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Order Wait")
	FString OrderWaitSelfReleaseLine;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Order Wait")
	FString OrderWaitNudgeLine;

	// --- Experiment condition ---
	// Baseline / Full overwrite the individual mechanism switches at BeginPlay (and via Cafe.Condition /
	// Cafe.Trial.Begin). Custom leaves them as set in the editor.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Experiment")
	ENPCExperimentCondition ExperimentCondition = ENPCExperimentCondition::Custom;

	// While the customer's utterance is being answered, do not start a new plan step or planning request.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Experiment")
	bool bHoldNewStepsWhileReplyPending = true;

	// A "let me show you to your seat" reply that arrives after the customer already sat is replaced.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Experiment")
	bool bReplaceStaleGuideReply = true;

	UFUNCTION(BlueprintCallable, Category = "NPC Autonomy|Experiment")
	void ApplyExperimentCondition(ENPCExperimentCondition Condition);

	FString GetExperimentConditionName() const;

	// Fills the read-only data behind the P-key plan panel. Never writes component state, never logs.
	void GetPlanPanelData(FNPCPlanPanelData& OutData) const;
	FString DescribeExperimentSwitchesJson() const;

	// --- Concerns: things on her mind, each with a 0-100 strength ---
	// Plants no longer trigger planning the moment they cross a line. Their strength grows as they dry out,
	// and planning is requested only when the strongest plant concern plus weighted boredom is high enough.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Concerns")
	bool bEnableConcernPressureTrigger = true;

	// Baseline switch: true restores the old behaviour (a moisture reminder marks the context as changed and
	// requests planning on the next evaluation).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Concerns")
	bool bPlantReminderTriggersPlanning = false;

	// Strength added per moisture point below the needs-water line (60 -> 0, 40 -> 40, 20 -> 80 at 2.0).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Concerns", meta = (ClampMin = "0.1"))
	float PlantConcernScorePerMoisturePoint = 2.0f;

	// Planning is requested when the strongest plant concern + ConcernBoredomWeight * boredom reaches this.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Concerns", meta = (ClampMin = "1.0"))
	float ConcernTriggerPressure = 50.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Concerns", meta = (ClampMin = "0.0"))
	float ConcernBoredomWeight = 0.5f;

	// After a concern-pressure planning request, wait this long before another one (she may decline to act).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Concerns", meta = (ClampMin = "0.0"))
	float ConcernTriggerCooldownSeconds = 60.0f;

	// An interrupted watering counts for more than a fresh dry plant; the bonus halves every HalfLife seconds.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Concerns", meta = (ClampMin = "0.0"))
	float UnfinishedConcernBonus = 30.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Concerns", meta = (ClampMin = "1.0"))
	float UnfinishedConcernHalfLifeSeconds = 180.0f;

	// --- Concern competition (step 2): an unfinished plan competes with other concerns by score ---
	// On: whether an interrupted plan is kept, and whether it is resumed, depends on its concern score.
	// Off: the fixed rules (commitment level / remaining task steps; always resume when allowed).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Concern Competition")
	bool bEnableConcernCompetition = true;

	// A plan whose score is below this is dropped (at interruption, or when it has faded before resuming).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Concern Competition", meta = (ClampMin = "0.0"))
	float PlanKeepThreshold = 30.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Concern Competition", meta = (ClampMin = "0.0"))
	float PlanBaseConcernMedium = 45.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Concern Competition", meta = (ClampMin = "0.0"))
	float PlanBaseConcernLow = 20.0f;

	// Added when a Task-category step remains (only if bResumeTaskPlansAfterService).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Concern Competition", meta = (ClampMin = "0.0"))
	float PlanTaskStepBonus = 15.0f;

	// Retained for existing Blueprint references; no longer used for plan scoring.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Concern Competition", meta = (DeprecatedProperty, DeprecationMessage = "Plan concern now uses action progress. This weight has no effect."))
	float PlanWaterConcernWeight = 0.5f;

	// Maximum bonus for the recorded progress of the interrupted step.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Concern Competition", meta = (ClampMin = "0.0"))
	float PlanProgressBonus = 20.0f;

	// The entire plan concern score halves every this many seconds spent suspended.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Concern Competition", meta = (ClampMin = "1.0"))
	float PlanConcernHalfLifeSeconds = 300.0f;

	// Another concern must beat the plan by this much to replace it (prevents flip-flopping).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Concern Competition", meta = (ClampMin = "0.0"))
	float ConcernCompetitionMargin = 10.0f;

	// Human-readable dump of the current concerns and pressure (also logged). Used by Cafe.Concerns.
	FString DescribeConcerns() const;

	// Off by default: the model alone decides whether the player let her go. When on, a clear release phrase that
	// the model missed is treated as a release (a local safety net, for experiment conditions that want it).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Autonomy|Order Wait")
	bool bInferReleaseLocally = false;

	// True while an interrupted plan is parked and waiting for the player to let her go (or for her own excuse).
	bool IsSuspendedPlanWaitingForRelease() const;

	// Called by plants when moisture crosses a reminder line (60/40/20). Only marks the context as changed so
	// the next planning round can see it; it never interrupts the current activity.
	void NotifyPlantMoistureReminder(const FString& PlantID, float Moisture, int32 Threshold);

	// Debug: start the water_flower activity bound to the given plant right now.
	bool ForceWaterPlantForValidation(const FString& PlantID);

	UFUNCTION(BlueprintCallable, Category = "NPC Autonomy|Seat")
	bool RequestSitOppositePlayer();

	// Structured consent signal from the dialogue layer: the customer asked her to sit with them. It is recorded
	// even when the seat action cannot start right now, and is consumed when she actually takes the seat.
	UFUNCTION(BlueprintCallable, Category = "NPC Autonomy|Seat")
	void GrantPlayerSeatConsent(const FString& Source);

	// --- Plan-pool experiment scenarios (research only; driven by Cafe.PlanPool.Scenario.* commands) ---
	// Scenarios only construct inputs (pool records, plant moisture, cooldowns); gates, scores and the local
	// resolver are the production functions. Implemented in NPCAutonomyPlanPoolExperiment.cpp.
	void ListPlanPoolExperimentScenarios(TArray<FString>& OutLines) const;
	bool LoadPlanPoolExperimentScenario(const FString& ScenarioId, int32 Seed, bool bSeedGiven, TArray<FString>& OutLines);
	void ShowPlanPoolExperiment(TArray<FString>& OutLines) const;
	bool ResolvePlanPoolExperimentLocal(bool bExecute, TArray<FString>& OutLines);
	bool ResetPlanPoolExperiment(TArray<FString>& OutLines);
	bool IsPlanPoolExperimentFrozen() const { return bPlanPoolExperimentFrozen; }

	// --- Research-only validation helpers (NPCAutonomyPlanPoolExperiment.cpp). They only construct inputs and
	// then call the production paths; no scoring, gate, classification or resume rule is changed. ---
	bool ArmValidationFailNextResumeStart(TArray<FString>& OutLines);
	bool RunValidationInterruptFixture(const FString& Kind, TArray<FString>& OutLines);
	bool ResetPlanPoolValidation(TArray<FString>& OutLines);
	bool IsPlanPoolValidationFrozen() const { return bPlanPoolValidationFrozen; }
	// LLM / hybrid arbitration of the loaded experiment pool (NPCAutonomyPlanPoolArbitration.cpp).
	// InjectKind empty = real model request; otherwise a synthetic response goes through the same validation.
	bool StartPlanPoolArbitration(bool bHybrid, bool bExecute, const FString& InjectKind, TArray<FString>& OutLines);
	// Cafe.PlanPool.Arbitration.Batch / AbortBatch (research set only, dry-run, serial).
	bool StartPlanPoolArbitrationBatch(const FString& Target, int32 Replicates, const FString& ModeArg, bool bOffline, TArray<FString>& OutLines);
	void AbortPlanPoolArbitrationBatch(const TCHAR* Reason);
	bool IsPlanArbitrationBatchRunning() const { return bPlanArbitrationBatchRunning; }
	bool StartPlanPoolArbitrationDryRun(bool bHybrid, const FString& InjectKind, TArray<FString>& OutLines);
	// Automated run of every arbitration dry-run check over all scenarios (Cafe.PlanPool.Arbitration.RunAll / AbortAuto).
	bool StartPlanPoolArbitrationAuto(TArray<FString>& OutLines);
	void AbortPlanPoolArbitrationAuto(const TCHAR* Reason);
	// Independent mutating regression. Every check reloads its scenario before executing.
	bool StartPlanPoolArbitrationExecuteAuto(TArray<FString>& OutLines);
	void AbortPlanPoolArbitrationExecuteAuto(const TCHAR* Reason);
	// Automated run of the whole validation sequence (Cafe.PlanPool.Validation.RunAll / AbortAuto).
	bool StartPlanPoolValidationAuto(TArray<FString>& OutLines, EPlanPoolValidationRun Run = EPlanPoolValidationRun::Regression);
	bool StartPlanPoolContinuityComparison(
		const FString& Method, bool bCompareSupplies, bool bCancel, int32 FormalReplicate,
		const FString& Injection, TArray<FString>& OutLines);
	void AbortPlanPoolValidationAuto(const TCHAR* Reason);
	bool IsPlanPoolContinuityValidationRunning() const { return bPlanPoolValidationAutoRunning && PlanPoolValidationRun != EPlanPoolValidationRun::Regression; }

	UFUNCTION(BlueprintCallable, Category = "NPC Autonomy|Seat|Validation")
	bool ForceSeatInvitationForValidation();

	UFUNCTION(BlueprintCallable, Category = "NPC Autonomy|Seat")
	bool ResolveSeatInvitation(bool bAccepted);

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "NPC Autonomy|Seat")
	bool IsSeatInvitationPending() const;

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "NPC Autonomy|Seat")
	bool IsSeatedConversationActive() const;

	UFUNCTION(BlueprintCallable, Category = "NPC Autonomy|Seat")
	bool RequestEndSeatedConversation(const FString& Reason = TEXT("player_requested_end"));

	void NotifyNPCEnteredSeat(const FString& SeatID);

	UFUNCTION(BlueprintCallable, Category = "NPC Autonomy")
	void InterruptAutonomy(const FString& Reason = TEXT("external_interrupt"));

	UFUNCTION(BlueprintCallable, Category = "NPC Autonomy|Context")
	void SetPlayerContext(const FNPCAutonomyPlayerContext& NewContext, bool bMeaningfulChange = true);

	UFUNCTION(BlueprintCallable, Category = "NPC Autonomy|Context")
	void SetWorldStateTag(FName Tag, bool bValue, bool bMeaningfulChange = true);

	UFUNCTION(BlueprintCallable, Category = "NPC Autonomy|Plan")
	bool RequestDiningAreaCleanup(const FString& TableID = TEXT("current_table"));

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "NPC Autonomy|Context")
	bool GetWorldStateTag(FName Tag) const;

	UFUNCTION(BlueprintCallable, Category = "NPC Autonomy")
	void NotifyPlayerInteraction();

	// Normal-play customer deferral (D-012). Called by the LLM client just before it dispatches a customer
	// action. Uses the step-switch local score (old plan with G(t) vs a not-started medium customer task);
	// when finishing the current step wins, the action is held until that step ends. Returns true if held.
	bool TryDeferCustomerActionUntilStepBoundary(
		const FString& ActionType, const FString& Timing, const FString& Item, int32 Quantity);
	// Drops a held customer action (a newer player request replaces it).
	void CancelDeferredCustomerAction(const FString& Reason);
	bool HasDeferredCustomerAction() const { return bCustomerActionDeferred; }

	// D-013: a task the customer explicitly asked for (water_plant | tidy_area) becomes the active plan.
	// Returns false with a machine-readable reason when local state makes it impossible.
	bool RequestPlayerTask(const FString& TaskName, FString& OutRejection, bool bResearchDemo = false);

	// Demo comparison switch (D-014, console Cafe.ResearchMode, F9). ON (default) = this study's two judgments
	// (finish-this-step deferral D-012, plan-pool target gate D-009). OFF = control: customer always first, and a
	// suspended plan is resumed as it was without re-checking its goal. Experiments are never affected.
	static bool IsResearchModeEnabled();
	static void SetResearchModeEnabled(bool bEnabled);
	// D-015 (console Cafe.JudgmentMode demo|A|B|C|D|E): who decides when to switch. Called by the LLM client.
	// Begin freezes the current step and returns extra prompt text (empty = no judgment for this request).
	FString BeginSwitchJudgment(const FString& PlayerMessage);
	void ResolveSwitchJudgment(const FString& JudgmentJson, bool bReplyHasAction);
	void AbandonSwitchJudgment(const FString& Reason);
	bool IsSwitchJudgmentPending() const { return SwitchJudgmentState.bPending; }
	static FString GetSwitchJudgmentModeName();
	// Demo helper: a self-initiated one-step watering plan on PlantID (empty = normal plant choice).
	bool StartResearchDemoWatering(const FString& PlantID, FString& OutRejection);
	// On-screen status for the research-mode badge: current task step + remaining seconds, and the latest
	// judgment note (empty when stale).
	FString GetResearchModeStepStatus() const;
	FString GetResearchModeRecentNote() const;

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "NPC Autonomy")
	bool IsAutonomyActivityRunning() const;

	// Empty means that speech may turn the standing actor without disrupting its activity.
	FString GetSpeechBodyRotationBlockReason() const;

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "NPC Autonomy")
	bool HasProtectedTaskInProgress() const;

	FString BuildInteractiveDialogueContext(const FCafeWorldSnapshot* ExistingSnapshot = nullptr);

	static UNPCAutonomyComponent* GetPrimaryAutonomyComponent();

	UFUNCTION(BlueprintCallable, Category = "NPC Autonomy|Blueprint Activities")
	void CompleteBlueprintActivity(const FString& ActivityID, bool bSuccess = true);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	UPROPERTY(Transient)
	ACafeServiceManagerActor* ServiceManager;

	UPROPERTY(Transient)
	AActor* MaidNPCActor;

	UPROPERTY(Transient)
	UNPCActionQueueComponent* ActionQueueComponent;

	UPROPERTY(Transient)
	ULLMClient* AutonomyLLMClient;

	UPROPERTY(Transient)
	UAnimSequenceBase* ActiveActivityAnimation;

	UPROPERTY(Transient)
	UNPCAutonomyActionSet* LoadedActionSet;

	UPROPERTY(Transient)
	TArray<FNPCAutonomyActivityDefinition> RuntimeActivities;

	UPROPERTY(Transient)
	UNPCMemoryComponent* MemoryComponent;

	UPROPERTY(Transient)
	UNPCEmotionComponent* EmotionComponent;

	UPROPERTY(Transient)
	UNPCResearchLoggerComponent* ResearchLoggerComponent;

	FTimerHandle EvaluationTimerHandle;
	FTimerHandle BlueprintActivityTimeoutTimerHandle;
	FTimerHandle MultiStepValidationInterruptTimerHandle;
	FTimerHandle ExpressionMorphResetTimerHandle;
	FTimerHandle ExpressionMorphBlendTimerHandle;
	FTimerHandle PlanThoughtDisplayTimerHandle;
	FTimerHandle BlinkStartTimerHandle;
	FTimerHandle BlinkFinishTimerHandle;
	FTimerHandle EmbodiedResponseResumeTimerHandle;
	FTimerHandle InteractiveFacingFallbackTimerHandle;
	FTimerHandle SeatInvitationTimeoutTimerHandle;
	FTimerHandle SeatedConversationOpeningTimerHandle;
	FTimerHandle SeatedConversationInactivityTimerHandle;
	bool bDecisionPending;
	bool bAppraisalPending;
	bool bActivityRunning;
	bool bInterruptingActivity;
	bool bMeaningfulContextChangePending;
	bool bMultiStepValidationInterruptConsumed;
	bool bValidationRecallConsumed;
	bool bPhoneValidationActivityConsumed;
	bool bHasEncounteredPlayer;
	bool bCurrentActivityIsAmbient;
	bool bExpressionOverlayActive;
	bool bExpressionOverlayHeldByPlan;
	bool bAwaitingEmbodiedResponse;
	bool bResumePausedActivityAfterReply;
	bool bInteractiveFacingPlayer;
	bool bStartlePreparedForCurrentInteraction;
	bool bPendingPlayerSpeechStartle;
	bool bSeatInvitationApproachInProgress;
	bool bSeatInvitationPending;
	bool bSeatInvitationAcceptedForStart;
	bool bSeatedConversationPerformancePending;
	bool bSeatedConversationExitWasInterrupted;
	// True once she has really sat down and the seated session began (not merely approaching or asking).
	bool bSeatedConversationSessionStarted = false;
	// World time of the customer's latest invitation to sit with them (-1 = none).
	double PlayerSeatConsentGrantedWorldTime = -1.0;
	bool HasFreshPlayerSeatConsent() const;
	int32 SeatedConversationOpeningAttempts;
	FString PendingInteractiveActivityID;
	FString PendingSeatInvitationSeatID;
	FString SeatedConversationExitReason;
	bool bBlinkFollowUpPending;
	int32 PendingDecisionRequestId;
	int32 PendingAppraisalRequestId;
	double NextDecisionEarliestWorldTime;
	double LastStateUpdateWorldTime;
	double LastDecisionRequestWorldTime;
	double LastRecallAppraisalWorldTime;
	double PostPlanRecallBoostUntilWorldTime;
	double NextIdleStatusLogWorldTime;
	double LastActivityEndWorldTime;
	double PlanningSuppressedUntilWorldTime;
	double LastPlayerSpeechWorldTime;
	double LastPlayerSpeechStartleWorldTime;
	double SeatedConversationStartedWorldTime;
	double ExpressionBlendStartWorldTime;
	float ExpressionBlendDurationSeconds;
	float PendingStartleFocus;
	float PendingStartleUnexpectedness;
	float PendingStartleRearFactor;
	float PendingStartleExpectedConversation;
	float PendingStartleProbability;
	float PendingStartleRoll;
	float PendingStartleIntensity;
	float PendingStartlePlayerDistance;
	FString LastKnownNPCZone;
	FString PendingPlanSurfaceThought;
	FString PendingDecisionTrigger;
	FString PendingPlanningTriggerAfterAppraisal;
	FNPCMemoryEntry PendingAppraisalMemory;
	FNPCRecallScore PendingRecallScore;
	TArray<FString> LastRequestedAvailableActions;
	TArray<FString> RecentActions;
	TArray<double> RecentActionCompletedWorldTimes;
	TMap<FString, double> ActivityCooldownUntil;
	FString ForcedSeatID;
	TArray<FName> AppliedExpressionMorphs;
	TMap<FName, float> CurrentExpressionMorphWeights;
	TMap<FName, float> ExpressionBlendStartWeights;
	TMap<FName, float> ExpressionBlendTargetWeights;
	TArray<FName> BlinkMorphNames;
	ENPCAutonomyRuntimePhase RuntimePhase;

	void ResolveReferences();
	void BindActionQueue(UNPCActionQueueComponent* NewActionQueue);
	void BuildRuntimeActivityLibrary();
	const TArray<FNPCAutonomyActivityDefinition>& GetConfiguredActivities() const;
	void UpdateInternalState(float DeltaSeconds);
	bool HasOutstandingTask() const;
	bool ShouldRequestNewDecision(FString& OutTrigger) const;
	void RequestNewDecision(const FString& Trigger);
	void MarkMeaningfulContextChange(const FString& Trigger);

	void RecordPlanEvent(const TCHAR* EventType, const FString& Reason) const;

	// Last plan lifecycle events, oldest first, for the plan panel (capped).
	mutable TArray<FString> PlanHistoryLog;

	// --- Concerns ---
	void BuildConcerns(TArray<FNPCConcern>& OutConcerns) const;
	float ComputeConcernPressure(const TArray<FNPCConcern>& Concerns, FString* OutTopPlantId, float* OutPlantScore) const;
	void AppendConcernsToDecisionContext(const TSharedPtr<FJsonObject>& Root) const;
	double LastConcernTriggerWorldTime = -1000000.0;
	double UnfinishedWaterSinceWorldTime = -1.0;
	double PlanSuspendedWorldTime = -1.0;
	FString LastPlanStepFailureReason;
	float ComputePlanConcern(FString* OutBreakdown) const;
	float ComputePlanConcern(
		const FNPCAutonomyPlan& Plan,
		double SuspendedAtWorldTime,
		FString* OutBreakdown,
		const float* ExperimentalFinishBonus = nullptr) const;
	void CaptureInterruptedStepProgress(FNPCAutonomyPlan& Plan) const;
	float ComputeSuspendedPlanConcern(const FNPCSuspendedPlan& SuspendedPlan, FString* OutBreakdown) const;
	FString GetPlanPlantID(const FNPCAutonomyPlan& Plan, const FString& PlanUnfinishedWaterPlantID) const;
	bool ResolvePlanCompetition(FString& OutDropReason) const;
	FString GetActivityUnavailableReason(const FNPCAutonomyActivityDefinition& Activity) const;
	// bEmitLog = false for read-only callers (P panel, snapshot, prompt context): they must not write diagnostics.
	ENPCPlanGate EvaluateSuspendedPlanGate(
		const FNPCSuspendedPlan& SuspendedPlan,
		FString& OutReason,
		bool bEmitLog = true) const;
	// Stores score and breakdown from one computation on the plan record.
	void RefreshSuspendedPlanScore(FNPCSuspendedPlan& SuspendedPlan) const;
	void GetRemainingPlanStepCategories(
		const FNPCAutonomyPlan& Plan,
		bool& bOutHasTask,
		bool& bOutHasPreference) const;
	void ReturnPlanToPoolAfterResumeFailure(FNPCSuspendedPlan FailedPlan, const FString& FailureReason);
	bool TryResumeBestSuspendedPlan();
	// D-014 research mode OFF: resume the most recent suspended plan as it was (no concern score, no goal re-check).
	bool TryResumeSuspendedPlanWithoutResearchJudgment();
	// True only in normal play (no step-switch / plan-pool experiment running).
	bool IsNormalPlayForResearchMode() const;
	void SetResearchModeNote(const FString& Note);
	// D-014: when the research gate abandons a watering plan because the player watered that plant, say thanks.
	// Returns true when a thanks performance (stop, face, gesture, line, short hold) was started.
	bool MaybeThankPlayerForWatering(const FNPCSuspendedPlan& Plan, const FString& GateReason);
	// Stop, face the player (or the plant), play the thanks gesture and smile, speak the line, then hold through the
	// action queue so no new autonomy step starts until it ends. Returns false (caller only speaks) when she is busy.
	bool StartResearchThanksPerformance(const AWaterablePlantActor* Plant, FString& OutSkipReason);
	// Set only while the OFF-mode resume evaluates / starts a stale watering plan: lets the water step pass the
	// "needs water" world-state, target and binding checks.
	bool bIgnoreWaterNeedForResume = false;
	FString ResearchModeNote;
	double ResearchModeNoteWorldTime = -1.0;
	// Shared local resolver: ComputePlanPoolLocalDecision is read-only (used by the resume path and by the
	// experiment dry-run); ApplyPlanPoolLocalDecision executes one computed decision through the production path.
	void ComputePlanPoolLocalDecision(FNPCPlanPoolLocalDecision& OutDecision) const;
	bool ApplyPlanPoolLocalDecision(const FNPCPlanPoolLocalDecision& Decision);
	bool ResumeSuspendedPlanByID(int32 PlanID, const TCHAR* SelectionReason, FString& OutFailureReason);
	int32 FindSuspendedPlanIndexByID(int32 PlanID) const;

	// --- Plan-pool experiment state (not a second world-state table: only bookkeeping of what was injected and
	// what to restore) ---
	bool bPlanPoolExperimentFrozen = false;
	bool bPlanPoolExperimentExecuted = false;
	FString PlanPoolExperimentScenarioId;
	FString PlanPoolExperimentScenarioVersion;
	FString PlanPoolExperimentContextNote;
	int32 PlanPoolExperimentSeed = 0;
	double PlanPoolExperimentLoadedWorldTime = -1.0;
	TSet<int32> PlanPoolExperimentInjectedPlanIDs;
	TArray<int32> PlanPoolExperimentCandidateOrder;
	TArray<TPair<FString, float>> PlanPoolExperimentPlantRestore;
	TMap<FString, double> PlanPoolExperimentCooldownRestore;
	TArray<FString> PlanPoolExperimentClearedCooldownIDs;
	float PlanPoolExperimentSavedDecayScale = 1.0f;
	bool bPlanPoolExperimentChangedDecayScale = false;
	bool bPlanPoolContinuityProfileActive = false;
	FNPCAutonomyMotiveState PlanPoolContinuitySavedMotives;
	FNPCAutonomyResourceState PlanPoolContinuitySavedResources;
	FNPCEmotionState PlanPoolContinuitySavedEmotion;
	TMap<int32, FString> PlanPoolExperimentCompletedGoals;
	void ApplyPlanPoolContinuityProfile();
	void RestorePlanPoolExperimentWorldChanges(TArray<FString>& OutLines);
	void ClearPlanPoolExperimentState();
	// Research scenario sets (NPCAutonomyPlanPoolExperiment.cpp).
	void GetPlanPoolScenarioSet(const FString& SetId, TArray<FString>& OutScenarioIds, FString& OutSetVersion) const;
	bool GetPlanPoolScenarioInfo(const FString& ScenarioId, FString& OutSetId, FString& OutSetVersion, FString& OutUtterance) const;
	// Time used for suspended-plan concern scores: the world time, or the load instant during an arbitration batch.
	double PlanPoolScoringPinnedWorldTime = -1.0;
	double GetPlanPoolScoringWorldTime() const;
	void CapturePlanArbitrationContextBasis(FNPCPlanArbitrationContextBasis& OutBasis, FCafeWorldSnapshot* OutSnapshot = nullptr) const;

	// --- Arbitration batch (research, dry-run only; NPCAutonomyPlanPoolArbitration.cpp) ---
	FTimerHandle PlanArbitrationBatchTimer;
	bool bPlanArbitrationBatchRunning = false;
	bool bPlanArbitrationBatchOffline = false;
	FString PlanArbitrationBatchId;
	FString PlanArbitrationBatchSetId;
	FString PlanArbitrationBatchSetVersion;
	FString PlanArbitrationBatchModeArg;
	int32 PlanArbitrationBatchReplicates = 0;
	int32 PlanArbitrationBatchExpectedModelRows = 0;
	TArray<FNPCPlanArbitrationBatchStep> PlanArbitrationBatchSteps;
	int32 PlanArbitrationBatchIndex = 0;
	int32 PlanArbitrationBatchPhase = 0;
	double PlanArbitrationBatchStepStart = 0.0;
	int32 PlanArbitrationBatchExpectedRequestId = 0;
	int32 PlanArbitrationBatchExpectedSerial = 0;
	FNPCPlanArbitrationContextBasis PlanArbitrationBatchBasis;
	TArray<FNPCPlanArbitrationBatchRow> PlanArbitrationBatchRows;
	TMap<FString, FString> PlanArbitrationBatchReferenceKeys;
	void TickPlanArbitrationBatch();
	void FinishPlanArbitrationBatch(const FString& Status);
	void RecordPlanArbitrationBatchModelRow(const FNPCPlanArbitrationBatchStep& Step, const FString& CancelReason);
	bool WritePlanArbitrationBatchFiles(const FString& Status, FString& OutDetailPath, FString& OutSummaryPath) const;

	// One-shot validation flag: the next resume start of an injected plan fails once, inside
	// TryStartCurrentPlanStep, so the failure travels the real ReturnPlanToPoolAfterResumeFailure path.
	// Cleared on consumption, Scenario.Reset, Validation.Reset and EndPlay.
	bool bValidationFailNextResumeStart = false;
	// Set by Validation.InterruptFixture: pool stays exactly as the fixture left it (no auto resume, no new
	// planning) until Validation.Reset.
	bool bPlanPoolValidationFrozen = false;
	TSet<int32> PlanPoolValidationPlanIDs;
	int32 PlanPoolValidationSerial = 0;
	void ClearPlanPoolValidationState(const TCHAR* Reason);

	// --- Plan-pool arbitration (experiment dry-run / execute) ---
	bool bPlanPoolArbitrationPending = false;
	FNPCPlanArbitrationRequest PendingPlanArbitration;
	int32 PlanArbitrationInjectedCounter = 0;
	static constexpr double PlanArbitrationExpirySeconds = 45.0;
	FString BuildPlanPoolFingerprint() const;
	// Estimates current-step work plus straight-line return travel; negative means unknown.
	// Isolated step-switch experiment. State belongs to this component; the queue owns playback.
	int32 StepSwitchPhase = 0;
	int32 StepSwitchOldID = 0;
	int32 StepSwitchOldIndex = 0;
	int32 StepSwitchCustomerID = 0;
	float StepSwitchThreshold = 0.0f, StepSwitchDelay = 0.0f, StepSwitchPausedRemaining = 0.0f;
	float StepSwitchPausedMoisture = -1.0f;
	double StepSwitchStarted = 0.0, StepSwitchPausedAt = 0.0;
	FString StepSwitchPolicy, StepSwitchDecision;
	bool bStepSwitchScoreCaptured = false;
	float StepSwitchFinishBonus = 0.0f, StepSwitchOldScore = 0.0f, StepSwitchCustomerScore = 0.0f;
	float StepSwitchReturnEstimate = -1.0f;
	double StepSwitchResumedAt = -1.0, StepSwitchHandoverAt = -1.0;
	FString StepSwitchOldBreakdown, StepSwitchCustomerBreakdown;
	bool CaptureStepSwitchScore();
	FTimerHandle StepSwitchTimer;
	void TickStepSwitchExperiment();
	void SwitchExperimentToCustomer(bool bStepCompleted);
	void LogStepSwitch(const FString& Event, const FString& Detail, const TSharedPtr<FJsonObject>& Extra = nullptr);
	// Arbitrated runs (local / llm / hybrid). Context and evidence are captured once at the pause.
	FNPCStepSwitchArbitration StepSwitchArb;
	int32 StepSwitchRunCounter = 0;
	int32 StepSwitchInjectedCounter = 0;
	bool StartStepSwitchCore(const FString& Policy, float Remaining, float Delay, const FString& Kind, bool bLast, TArray<FString>& Out);
	bool IsStepSwitchArbitrated() const { return !StepSwitchArb.Mode.IsEmpty(); }
	void BeginStepSwitchArbitration();
	void BuildStepSwitchContext();
	void ScheduleStepSwitchInjection();
	void HandleStepSwitchReply(int32 RequestId, bool bSuccess, const FString& ContentOrError, int32 PromptTokens,
		int32 CompletionTokens, int32 RunSerial);
	bool CheckStepSwitchReplyContext(FString& OutReason) const;
	void FinalizeStepSwitchDecision(const FString& Decision, const TCHAR* DecisionSource, const FString& FallbackReason);
	void ExecuteStepSwitchDecision(double Now);
public:
	bool StartStepSwitchExperiment(const FString& Policy, float Remaining, float Delay, const FString& Kind, bool bLast, TArray<FString>& Out);
	// Mode local|llm|hybrid. Utterance is fixed scenario data. InjectKind empty = real request for llm/hybrid.
	bool StartStepSwitchArbitration(const FString& Mode, float Remaining, const FString& Kind, bool bLast,
		const FString& UtteranceArg, const FString& InjectKind, float InjectDelay, int32 PromptVersion, TArray<FString>& Out);
	void AbortStepSwitchExperiment(const FString& Reason);
	bool IsStepSwitchFixtureLoaded() const { return PlanPoolExperimentScenarioId == TEXT("step_switch_work"); }
private:
	float EstimatePlanArbitrationRemainingTime(const FNPCSuspendedPlan& Record, float& OutWork, float& OutWalk) const;
	TOptional<TArray<FNPCAutonomyActivityDefinition>> PlanPoolUrgencySavedActivities;
	void BuildPlanArbitrationContext(FNPCPlanArbitrationRequest& InOutRequest);
	void HandlePlanArbitrationHttpResult(int32 RequestId, bool bSuccess, const FString& ContentOrError, int32 PromptTokens, int32 CompletionTokens);
	void ProcessPlanArbitrationResponse(
		const FNPCPlanArbitrationRequest& Request,
		bool bTransportOk,
		const FString& ContentOrError,
		int32 PromptTokens,
		int32 CompletionTokens);
	bool ValidatePlanArbitrationResponse(
		const FNPCPlanArbitrationRequest& Request,
		const FString& Content,
		TMap<int32, TPair<ENPCPlanOutcome, FString>>& OutDecisions,
		FString& OutSummary,
		FString& OutCustomerUrgency,
		TArray<FString>& OutErrors) const;
	bool CheckPlanArbitrationStale(const FNPCPlanArbitrationRequest& Request, FString& OutReason) const;
	bool ApplyPlanArbitrationOutcomes(
		const FNPCPlanArbitrationRequest& Request,
		const TArray<FNPCPlanArbitrationFinalDecision>& Decisions,
		FNPCPlanArbitrationExecutionResult& OutResult);
	static TArray<ENPCPlanOutcome> GetAllowedArbitrationOutcomes(ENPCPlanGate Gate);
	FNPCPlanArbitrationResult LastPlanArbitrationResult;
	int32 PlanArbitrationResultSerial = 0;
	FTimerHandle PlanArbitrationAutoTimer;
	bool bPlanArbitrationAutoRunning = false;
	TArray<FNPCPlanArbitrationAutoStep> PlanArbitrationAutoSteps;
	int32 PlanArbitrationAutoIndex = 0;
	int32 PlanArbitrationAutoPhase = 0;
	double PlanArbitrationAutoStepStart = 0.0;
	int32 PlanArbitrationAutoExpectedSerial = 0;
	FString PlanArbitrationAutoLoadedScenario;
	FString PlanArbitrationAutoFingerprint;
	TArray<FString> PlanArbitrationAutoResults;
	int32 PlanArbitrationAutoFailCount = 0;
	int32 PlanArbitrationAutoWarnCount = 0;
	int32 PlanArbitrationAutoSkipCount = 0;
	void TickPlanArbitrationAuto();
	FTimerHandle PlanArbitrationExecuteAutoTimer;
	bool bPlanArbitrationExecuteAutoRunning = false;
	TArray<FNPCPlanArbitrationExecuteAutoStep> PlanArbitrationExecuteAutoSteps;
	int32 PlanArbitrationExecuteAutoIndex = 0;
	int32 PlanArbitrationExecuteAutoPhase = 0;
	double PlanArbitrationExecuteAutoPhaseStart = 0.0;
	int32 PlanArbitrationExecuteAutoExpectedSerial = 0;
	FString PlanArbitrationExecuteAutoInitialFingerprint;
	TArray<FString> PlanArbitrationExecuteAutoResults;
	int32 PlanArbitrationExecuteAutoFailCount = 0;
	void TickPlanArbitrationExecuteAuto();
	FTimerHandle PlanPoolValidationAutoTimer;
	bool bPlanPoolValidationAutoRunning = false;
	EPlanPoolValidationRun PlanPoolValidationRun = EPlanPoolValidationRun::Regression;
	FString PlanPoolComparisonMethod;
	FString PlanPoolComparisonInjection;
	FString PlanPoolComparisonScenarioId;
	bool bPlanPoolComparisonCancel = false;
	int32 PlanPoolComparisonFormalReplicate = 0;
	static bool IsPlanPoolContinuityComparisonScenario(const FString& ScenarioId);
	int32 GetLoadedFormalComparisonReplicate() const;
	int32 PlanPoolTrialConversationPlanID = 0;
	bool StartPlanPoolInterruptTrialActivity(int32 Slot, TArray<FString>& OutLines);
	int32 PlanPoolValidationAutoStage = 0;
	double PlanPoolValidationAutoStageStart = 0.0;
	double PlanPoolValidationAutoWake = 0.0;
	TArray<FString> PlanPoolValidationAutoResults;
	bool bPlanPoolValidationAutoFailed = false;
	void TickPlanPoolValidationAuto();
	void TickPlanPoolContinuityComparison(double Now);
	void GetPlanPoolValidationIdleBlockers(bool bNeedServiceAllowed, TArray<FString>& OutBlockers, bool bNeedEmptyPool = true) const;
	void RecordPlanPoolValidationEvent(const TCHAR* EventType, const FString& Detail) const;
	void AppendPlanPoolDecisionLines(
		const FNPCPlanPoolLocalDecision& Decision,
		const TCHAR* Mode,
		double ComputeMilliseconds,
		TArray<FString>& OutLines) const;
	void RecordPlanPoolExperimentEvent(
		const TCHAR* EventType,
		const FNPCPlanPoolLocalDecision* Decision,
		const FString& Mode,
		const FString& Result,
		double ComputeMilliseconds) const;
	void RestoreSuspendedPlan(int32 PlanIndex, const TCHAR* SelectionReason = TEXT("local_highest_ready"));
	void AbandonSuspendedPlan(int32 PlanIndex, const FString& Reason);
	void EnforceSuspendedPlanCapacity();
	bool HasRemainingTaskStep(const FNPCAutonomyPlan& Plan) const;
	bool ShouldPersistActivePlan(const FString& InterruptionReason) const;
	void ResetActivePlanAfterPooling();
	void RecordSuspendedPlanEvent(
		const TCHAR* EventType,
		const FNPCSuspendedPlan& SuspendedPlan,
		const FString& Reason,
		ENPCPlanGate Gate,
		float Score,
		const FString& ScoreBreakdown) const;
	static FString GetPlanGateName(ENPCPlanGate Gate);
	static FString GetPlanOutcomeName(ENPCPlanOutcome Outcome);
	bool HasReleasedSuspendedPlan() const;
	int32 ActivePlanID = 0;
	int32 ActivePlanResumeCount = 0;
	int32 ActivePlanResumeAttemptCount = 0;
	int32 ActivePlanResumeFailureCount = 0;
	int32 NextSuspendedPlanID = 1;
	bool bActivePlanPendingResumeStart = false;

	// --- Suspended plan release during WaitingForOrder ---
	bool ReleaseSuspendedPlan(const TCHAR* Source, float ResumeDelaySeconds);
	void UpdateOrderWaitSilence(double Now, bool bPlanSuspended);
	double GetOrderWaitSilenceSeconds(double Now) const;
	void SpeakAutonomyLine(const FString& Line) const;
	void SpeakAutonomyIntent(const FString& Intent, const FString& FallbackLine, double SilenceSeconds);

	bool bOrderWaitActive = false;
	bool bOrderWaitNudgeSpoken = false;
	double OrderWaitStartWorldTime = -1.0;
	// Player speech time reuses the existing LastPlayerSpeechWorldTime (set by PreparePlayerSpeechStartle).
	double LastInteractiveReplyFinishedWorldTime = -1.0;
	// While the customer's utterance is being answered, no new plan step or planning request is started.
	double InteractiveRequestPendingUntilWorldTime = -1.0;

	// --- Watering (continuous plant moisture) ---
	bool IsWaterActivity(const FNPCAutonomyActivityDefinition& Activity) const;
	AWaterablePlantActor* BindWaterTarget(const FNPCAutonomyActivityDefinition& Activity);
	void ReleaseWaterBinding(const TCHAR* Reason, bool bCompleted);
	void HandleWateringProgressTick();
	bool IsMaidNearPlant(const AWaterablePlantActor& Plant) const;
	bool ValidateWaterStepForResume(FString& OutReason) const;
	bool ValidateWaterStepForResume(const FString& PlantID, FString& OutReason, bool bEmitLog = true) const;
	void AppendPlantsToDecisionContext(const TSharedPtr<FJsonObject>& Root) const;

	TWeakObjectPtr<AWaterablePlantActor> BoundWaterPlant;
	FString UnfinishedWaterPlantID;
	FString ForcedWaterPlantID;
	float WateringStartMoisture = 0.0f;
	float WateringAddedMoisture = 0.0f;
	double LastWateringProgressWorldTime = -1.0;
	FTimerHandle WateringProgressTimerHandle;
	void RollNextBoredomThreshold();
	void UpdateFastValidationDebugMessage();
	bool CanRunAutonomy() const;
	bool IsServiceStateAutonomyAllowed(ECafeServiceState State) const;
	TArray<FString> BuildAvailableActivityIDs() const;
	bool IsActivityAvailable(const FNPCAutonomyActivityDefinition& Activity) const;
	FString FindAvailableRestSeatID() const;
	FString FindAvailableSeatOppositePlayerID() const;
	bool StartSeatActivitySequence(const FNPCAutonomyActivityDefinition& Activity, const FString& SeatID);
	bool BeginSeatInvitation(
		const FNPCAutonomyActivityDefinition& Activity,
		const FString& SeatID,
		const FString& Reason);
	void PresentSeatInvitation();
	void HandleSeatInvitationTimeout();
	void BeginSeatedConversationOpening();
	void BeginSeatedConversationSession();
	void QueueSeatedConversationAnimation(bool bConversationPerformance);
	void PlaySeatedConversationPerformance();
	void RefreshSeatedConversationInactivityTimeout();
	void HandleSeatedConversationInactivityTimeout();
	void BeginSeatedConversationExit(const FString& Reason, bool bInterrupted);
	void CompleteSeatedConversationExit(bool bSuccess);
	void ResetSeatedConversationState();
	void CancelSeatInvitation(
		const FString& Reason,
		bool bClearPlan,
		bool bReturnToCounter);
	void ReturnToCounterAfterSeatInvitation();
	bool HasSceneTargetTag(const FString& TargetTag) const;
	bool IsMaidNearSceneTargetTag(const FString& TargetTag, float AcceptanceRadius = 180.0f) const;
	FString BuildDecisionContextJson(const TArray<FString>& AvailableActivityIDs) const;
	FString BuildMemoryAppraisalContextJson(const FNPCMemoryEntry& Memory, const FNPCRecallScore& Score) const;
	TArray<FName> BuildRecallCueTags() const;
	float CalculateRecallAttentionAvailability() const;
	bool TryBeginSpontaneousRecall(float DeltaSeconds);
	bool TryStartAmbientBehavior(float DeltaSeconds);
	const FNPCAutonomyActivityDefinition* SelectAmbientActivity(FString& OutScoreSummary) const;
	bool TryBeginMemoryAppraisal(const FString& PlanningTrigger);
	void SeedPositiveValidationMemory();
	bool TryStartVisibleMemoryReaction();
	bool IsAnimationCompatibleWithMaid(const UAnimSequenceBase* Animation) const;
	void ContinuePlanningAfterAppraisal();
	void SchedulePlanSurfaceThought(const FString& SurfaceThought, float DelaySeconds);
	void DisplayPendingPlanSurfaceThought();
	FString BuildFallbackPlanSurfaceThought(const TArray<FString>& Steps) const;
	void ApplyExpressionMorphs(
		const FString& ExpressionIntent,
		bool bHoldUntilPlanEnds = false,
		float DurationSecondsOverride = -1.0f);
	void ResetExpressionMorphs();
	void StartExpressionMorphBlend(const TMap<FName, float>& TargetWeights, float BlendDurationSeconds);
	void UpdateExpressionMorphBlend();
	void SetExpressionMorphWeight(FName MorphName, float Weight);
	void ClearExpressionMorphsImmediately();
	void InitializeAutomaticBlinking();
	void ScheduleNextAutomaticBlink(float DelayOverrideSeconds = -1.0f);
	void StartAutomaticBlink();
	void FinishAutomaticBlink();
	void SetBlinkMorphWeight(float Weight);
	FString ResolvePlayerActivity() const;
	FString ResolvePlayerZone() const;
	FString GetServiceStateName() const;
	FString ResolveCurrentPerformanceTone() const;
	const FNPCAutonomyActivityDefinition* FindActivityDefinition(const FString& ActivityID) const;
	bool IsActionOffered(const FString& ActivityID) const;
	bool ValidateTaskPlanStructure(const TArray<FString>& Steps, FString& OutError) const;
	bool ParsePlanDecision(
		const FString& SelectedAction,
		const FString& RawJson,
		FString& OutDecision,
		FString& OutGoal,
		TArray<FString>& OutSteps,
		FString& OutCommitment,
		FString& OutSurfaceThought) const;
	bool TryStartCurrentPlanStep(bool bIsResume = false);
	void AdvanceOrFinishPlan();
	void ClearActivePlan(const FString& Reason);
	bool ShouldSuspendActivePlan(const FString& InterruptionReason) const;
	void SuspendOrDiscardPlan(const FString& InterruptionReason);
	bool StartActivity(const FNPCAutonomyActivityDefinition& Activity, const FString& Reason, bool bIsAmbient = false);
	void BeginBlueprintActivityExecution(const FNPCAutonomyActivityDefinition& Activity);
	void HandleBlueprintActivityTimeout();
	void ApplyActivitySuccess(const FNPCAutonomyActivityDefinition& Activity);
	void FinishActivity(bool bInterrupted);
	void ScheduleNextDecision(float DelaySeconds);
	void RememberActivity(const FString& ActivityID);
	static FString GetCategoryName(ENPCAutonomyActivityCategory Category);
	void HandleInteractiveLLMRequestStarted();
	void HandleEmbodiedResponseRequested(const FNPCEmbodiedResponseSignal& Signal);
	void HandleInteractiveReplyFinished();
	void ResumePausedActivityAfterInteraction();
	bool ShouldFinishCurrentStepFirst(const FString& RequestKind, float& OutRemaining);
	bool IsCurrentStepDeferrable() const;
	static float GetDeferralNeutralSeconds();
	bool IsSwitchJudgmentBoundToCurrentStep() const;
	bool TryUseSwitchJudgment(const FString& RequestKind, bool& bOutFinishFirst, float& OutRemaining);
	void ReleaseSwitchJudgmentFreeze();
	void HandleSwitchJudgmentTimeout();
	FNPCSwitchJudgmentState SwitchJudgmentState;
	float SwitchJudgmentExpectedLatency = 5.0f; // Running average of the reply time, seconds.
	FTimerHandle SwitchJudgmentTimeoutHandle;
	void FlushDeferredCustomerAction(const FString& Reason);
	void HandleDeferredCustomerActionTimeout();
	bool bCustomerActionDeferred = false;
	FString DeferredCustomerActionType;
	FString DeferredCustomerActionTiming;
	FString DeferredCustomerActionItem;
	int32 DeferredCustomerActionQuantity = 0;
	int32 DeferredCustomerPlanID = 0;
	int32 DeferredCustomerStepIndex = -1;
	FTimerHandle DeferredCustomerTimeoutHandle;
	void StopInteractiveFacingPlayer();
	bool CanPreserveActivityForEmbodiedResponse() const;
	void PreparePlayerSpeechStartle();
	float CalculateCurrentActivityFocus() const;
	float CalculateExpectedConversationLevel() const;
	float CalculatePlayerRearFactor(AActor*& OutPlayerActor, float& OutDistance) const;
	void ApplyEmbodiedGazeIntent(const FString& GazeIntent, bool bAllowBodyRotation);
	bool TryExecuteStandaloneStartleReaction();
	bool HasInternalEmbodiedGestureExecutor() const;
	bool TryExecuteInternalEmbodiedGesture(
		const FNPCEmbodiedResponseSignal& Signal,
		const FString& AppliedPolicy);
	void HandleInteractionMemoryExtracted(const FNPCInteractionMemorySignal& Signal);
	void HandleSocialExpressionRequested(
		const FString& ExpressionIntent,
		const FString& ExpressionDescription,
		float DurationSeconds);
	void HandleMultiStepValidationAutoInterrupt();
	void RecordResearchEvent(const FString& EventType, const TSharedRef<FJsonObject>& Payload) const;

	UFUNCTION()
	void HandleServiceStateChanged(ECafeServiceState NewState);

	UFUNCTION()
	void HandleActionQueueFinished(bool bSuccess);

	UFUNCTION()
	void HandleAutonomyDecisionReceived(int32 RequestId, const FString& SelectedAction, const FString& Reason, const FString& RawJson);

	UFUNCTION()
	void HandleAutonomyDecisionError(int32 RequestId, const FString& ErrorMessage);

	UFUNCTION()
	void HandleMemoryAppraisalReceived(int32 RequestId, const FString& RawJson);

	UFUNCTION()
	void HandleMemoryAppraisalError(int32 RequestId, const FString& ErrorMessage);
};
