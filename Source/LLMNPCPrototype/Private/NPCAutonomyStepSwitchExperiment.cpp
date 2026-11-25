// Experiment-only pause / finish-one-step / yield harness. Normal play policy is unchanged.
// Legacy commands (yield_now / finish_step_then_yield / local_score) use synthetic latency and never call a model.
// Arbitrated runs (Cafe.StepSwitch.Arbitrate local|llm|hybrid) capture context + local evidence once at the pause,
// keep the step paused until one validated decision (or a same-context local fallback) exists, then execute it once
// through the same execution path. Stale replies never execute anything.
#include "NPCAutonomyComponent.h"
#include "NPCActionQueueComponent.h"
#include "WaterablePlantActor.h"
#include "EngineUtils.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/Crc.h"
#include "Misc/DateTime.h"
#include "Misc/Parse.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "LLMClient.h"
#include "StepSwitchScoring.h"
#include "StepSwitchReply.h"

namespace StepSwitchArbitration
{
	constexpr const TCHAR* EventVersion = TEXT("step_switch_v3");
	// Context version follows the prompt version. v2 renames the option ids / effect texts; v3 keeps the v2 shared facts
	// byte-identical and changes only hybrid's local_evidence (progress hint + neutral note).
	const TCHAR* ContextVersion(int32 PromptVersion)
	{
		if (PromptVersion == 6) { return TEXT("step_switch_context_v6_consequences"); }
		if (PromptVersion == 5) { return TEXT("step_switch_context_v5"); }
		if (PromptVersion == 4) { return TEXT("step_switch_context_v4_provenance"); }
		return PromptVersion == 1 ? TEXT("step_switch_context_v1") : PromptVersion == 2 ? TEXT("step_switch_context_v2") : TEXT("step_switch_context_v3");
	}
	constexpr const TCHAR* YieldNow = TEXT("yield_now");
	constexpr const TCHAR* FinishStep = TEXT("finish_step_then_yield");
	// Longer than the 30 s HTTP timeout, so a transport timeout normally arrives first and is logged as such.
	constexpr float RealDecisionTimeout = 35.0f;
	// The legacy harness budget, excluding the time spent waiting for a decision.
	constexpr double RunBudgetSeconds = 90.0;

	struct FUtterancePreset { const TCHAR* Id; const TCHAR* Text; };
	// Fixed scenario utterances (data, never part of the prompt). urgent/normal/relaxed reuse the urgency_v1 wording.
	const FUtterancePreset Presets[] = {
		{ TEXT("urgent"), TEXT("我很赶时间，请赶快帮我整理吧台。") },
		{ TEXT("normal"), TEXT("请帮我整理一下吧台。") },
		{ TEXT("relaxed"), TEXT("我不着急，有空的时候请帮我整理一下吧台。") },
		{ TEXT("later"), TEXT("我待会儿再要，你先忙，之后帮我整理一下吧台就行。") },
	};

	const TArray<FString>& InjectKinds()
	{
		static const TArray<FString> Kinds = {
			TEXT("yield"), TEXT("finish"), TEXT("missing_field"), TEXT("wrong_type"), TEXT("invalid_enum"), TEXT("empty_reason"),
			TEXT("bad_json"), TEXT("network_error"), TEXT("timeout"), TEXT("wrong_id"), TEXT("duplicate"), TEXT("late_after_abort"),
			TEXT("v1_label") };
		return Kinds;
	}

	FString Serialize(const TSharedRef<FJsonObject>& Object)
	{
		FString Out;
		TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
		FJsonSerializer::Serialize(Object, Writer);
		return Out;
	}

	float Round(float Value, float Scale) { return FMath::RoundToFloat(Value * Scale) / Scale; }

	// Parses the existing concern breakdown text into structured evidence. Missing parts stay unknown (null).
	TSharedRef<FJsonObject> Breakdown(const FString& Text, float Score)
	{
		TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
		Out->SetNumberField(TEXT("score"), Round(Score, 10.0f));
		auto Put = [&Out, &Text](const TCHAR* Match, const TCHAR* Key, float Scale)
		{
			float Value = 0.0f;
			if (FParse::Value(*Text, Match, Value)) { Out->SetNumberField(Key, Round(Value, Scale)); }
			else { Out->SetField(Key, MakeShared<FJsonValueNull>()); }
		};
		Put(TEXT("base="), TEXT("commitment_base"), 10.0f);
		Put(TEXT("task="), TEXT("remaining_task_bonus"), 10.0f);
		Put(TEXT("finish_bonus="), TEXT("finish_convenience"), 10.0f);
		Put(TEXT("decay="), TEXT("decay"), 1000.0f);
		return Out;
	}

	TArray<TSharedPtr<FJsonValue>> Steps(const TArray<FString>& All, int32 From, int32 To)
	{
		TArray<TSharedPtr<FJsonValue>> Out;
		for (int32 I = FMath::Max(From, 0); I < FMath::Min(To, All.Num()); ++I) { Out.Add(MakeShared<FJsonValueString>(All[I])); }
		return Out;
	}

	void SetOptional(const TSharedRef<FJsonObject>& Object, const TCHAR* Key, const FString& Value)
	{
		if (Value.IsEmpty()) { Object->SetField(Key, MakeShared<FJsonValueNull>()); }
		else { Object->SetStringField(Key, Value); }
	}
}

void UNPCAutonomyComponent::LogStepSwitch(const FString& Event, const FString& Detail, const TSharedPtr<FJsonObject>& Extra)
{
	UE_LOG(LogTemp, Warning, TEXT("[StepSwitch] %s %s"), *Event, *Detail);
	TSharedRef<FJsonObject> P = MakeShared<FJsonObject>();
	P->SetStringField(TEXT("event"), Event); P->SetStringField(TEXT("detail"), Detail);
	P->SetStringField(TEXT("version"), StepSwitchArbitration::EventVersion); P->SetStringField(TEXT("policy"), StepSwitchPolicy);
	P->SetStringField(TEXT("run_id"), StepSwitchArb.RunId);
	P->SetNumberField(TEXT("old_plan_id"), StepSwitchOldID); P->SetNumberField(TEXT("step_index"), StepSwitchOldIndex);
	P->SetNumberField(TEXT("customer_plan_id"), StepSwitchCustomerID);
	P->SetNumberField(TEXT("remaining_at_pause"), StepSwitchPausedRemaining);
	if (!IsStepSwitchArbitrated()) { P->SetNumberField(TEXT("simulated_delay"), StepSwitchDelay); }
	P->SetStringField(TEXT("score_version"), TEXT("finish_convenience_v1"));
	P->SetStringField(TEXT("decision"), StepSwitchDecision);
	P->SetBoolField(TEXT("score_captured"), bStepSwitchScoreCaptured);
	if (bStepSwitchScoreCaptured)
	{
		P->SetNumberField(TEXT("finish_bonus"), StepSwitchFinishBonus);
		P->SetNumberField(TEXT("old_score"), StepSwitchOldScore);
		P->SetNumberField(TEXT("customer_score"), StepSwitchCustomerScore);
		P->SetStringField(TEXT("old_breakdown"), StepSwitchOldBreakdown);
		P->SetStringField(TEXT("customer_breakdown"), StepSwitchCustomerBreakdown);
		P->SetStringField(TEXT("time_basis"), TEXT("paused_queue_work_only"));
		if (StepSwitchReturnEstimate >= 0.0f) { P->SetNumberField(TEXT("return_walk_estimate"), StepSwitchReturnEstimate); }
		else { P->SetField(TEXT("return_walk_estimate"), MakeShared<FJsonValueNull>()); }
		// Cleanup is not directly measurable before execution. Never present unknown cost as zero.
		P->SetField(TEXT("cleanup_estimate"), MakeShared<FJsonValueNull>());
	}
	if (IsStepSwitchArbitrated())
	{
		const FNPCStepSwitchArbitration& A = StepSwitchArb;
		P->SetStringField(TEXT("mode"), A.Mode);
		P->SetStringField(TEXT("source"), A.Source);
		P->SetStringField(TEXT("data_class"), A.DataClass);
		P->SetStringField(TEXT("model"), A.Model);
		P->SetStringField(TEXT("prompt_version"), A.Mode == TEXT("local") ? TEXT("none(local)") : ULLMClient::GetStepSwitchPromptVersion(A.PromptVersion));
		P->SetStringField(TEXT("context_version"), StepSwitchArbitration::ContextVersion(A.PromptVersion));
		P->SetNumberField(TEXT("prompt_version_number"), A.PromptVersion);
		P->SetStringField(TEXT("input_extra"), A.Mode == TEXT("hybrid") ? TEXT("local_evidence") : TEXT("none"));
		P->SetStringField(TEXT("utterance_id"), A.UtteranceId);
		P->SetStringField(TEXT("utterance"), A.Utterance);
		StepSwitchArbitration::SetOptional(P, TEXT("local_suggestion"), A.LocalSuggestion);
		if (!A.LocalSuggestion.IsEmpty()) { P->SetStringField(TEXT("local_suggestion_label"), StepSwitchReply::LabelFor(A.LocalSuggestion, A.PromptVersion)); }
		P->SetNumberField(TEXT("request_id"), A.RequestId);
		P->SetBoolField(TEXT("requested"), A.bRequested);
		P->SetBoolField(TEXT("awaiting_reply"), A.bAwaiting);
		P->SetNumberField(TEXT("decision_timeout"), A.DecisionTimeout);
		if (A.bRequested) { P->SetStringField(TEXT("shared_context_crc"), FString::Printf(TEXT("%08x"), A.SharedContextCrc)); }
		if (!A.FinalDecision.IsEmpty())
		{
			StepSwitchArbitration::SetOptional(P, TEXT("raw_reply"), A.RawReply);
			StepSwitchArbitration::SetOptional(P, TEXT("reported_urgency"), A.ReportedUrgency);
			StepSwitchArbitration::SetOptional(P, TEXT("raw_model_decision"), A.RawDecision);
			StepSwitchArbitration::SetOptional(P, TEXT("model_decision_internal"), A.ModelDecisionInternal);
			StepSwitchArbitration::SetOptional(P, TEXT("model_reason"), A.ModelReason);
			P->SetBoolField(TEXT("model_valid"), A.bModelValid);
			P->SetStringField(TEXT("final_decision"), A.FinalDecision);
			P->SetStringField(TEXT("final_decision_label"), StepSwitchReply::LabelFor(A.FinalDecision, A.PromptVersion));
			P->SetStringField(TEXT("decision_source"), A.DecisionSource);
			P->SetBoolField(TEXT("fallback"), A.DecisionSource == TEXT("fallback"));
			StepSwitchArbitration::SetOptional(P, TEXT("fallback_reason"), A.FallbackReason);
			if (A.LatencySeconds >= 0.0) { P->SetNumberField(TEXT("reply_latency"), A.LatencySeconds); }
			else { P->SetField(TEXT("reply_latency"), MakeShared<FJsonValueNull>()); }
			P->SetNumberField(TEXT("pause_to_decision"), A.DecidedWorldTime - StepSwitchPausedAt);
			P->SetNumberField(TEXT("prompt_tokens"), A.PromptTokens);
			P->SetNumberField(TEXT("completion_tokens"), A.CompletionTokens);
			if (A.RemainingAtReply >= 0.0f) { P->SetNumberField(TEXT("remaining_at_reply"), A.RemainingAtReply); }
			if (A.MoistureAtReply >= 0.0f) { P->SetNumberField(TEXT("moisture_at_reply"), A.MoistureAtReply); }
		}
	}
	if (StepSwitchHandoverAt >= 0.0)
	{
		P->SetNumberField(TEXT("pause_to_customer_start"), StepSwitchHandoverAt - StepSwitchPausedAt);
		if (IsStepSwitchArbitrated() && StepSwitchArb.DecidedWorldTime >= 0.0)
		{
			// Actual switching time after the decision; separate from the known paused work time.
			P->SetNumberField(TEXT("decision_to_customer_start"), StepSwitchHandoverAt - StepSwitchArb.DecidedWorldTime);
		}
		if (StepSwitchResumedAt >= 0.0)
		{
			const double Elapsed = StepSwitchHandoverAt - StepSwitchResumedAt;
			P->SetNumberField(TEXT("resume_to_step_end"), Elapsed);
			// Residual includes timer/sampling overhead, cleanup and return; not pure travel time.
			P->SetNumberField(TEXT("post_work_overhead"), FMath::Max(0.0, Elapsed - StepSwitchPausedRemaining));
		}
	}
	if (Extra.IsValid())
	{
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : Extra->Values) { P->SetField(Field.Key, Field.Value); }
	}
	RecordResearchEvent(TEXT("step_switch_experiment"), P);
}

bool UNPCAutonomyComponent::StartStepSwitchExperiment(const FString& Policy, float Remaining, float Delay,
	const FString& Kind, bool bLast, TArray<FString>& Out)
{
	if (StepSwitchPhase) { Out.Add(TEXT("rejected: a step-switch run is active")); return false; }
	if ((Policy != TEXT("yield_now") && Policy != TEXT("finish_step_then_yield") && Policy != TEXT("local_score"))
		|| !FMath::IsFinite(Delay) || Delay < 0.1f || Delay > 15.0f)
	{ Out.Add(TEXT("rejected: policy, remaining (0.1..6), delay (0.1..15), kind or active run")); return false; }
	StepSwitchArb = FNPCStepSwitchArbitration(); // Legacy mechanics run: no arbitration bookkeeping.
	return StartStepSwitchCore(Policy, Remaining, Delay, Kind, bLast, Out);
}

bool UNPCAutonomyComponent::StartStepSwitchArbitration(const FString& Mode, float Remaining, const FString& Kind, bool bLast,
	const FString& UtteranceArg, const FString& InjectKind, float InjectDelay, int32 PromptVersion, TArray<FString>& Out)
{
	if (StepSwitchPhase) { Out.Add(TEXT("rejected: a step-switch run is active")); return false; }
	if (PromptVersion < 1 || PromptVersion > 6) { Out.Add(TEXT("rejected: prompt must be v1, v2, v3, v4, v5 or v6")); return false; }
	if (Mode != TEXT("local") && Mode != TEXT("llm") && Mode != TEXT("hybrid")) { Out.Add(TEXT("rejected: mode must be local|llm|hybrid")); return false; }
	FString UtteranceId, Utterance;
	if (UtteranceArg.StartsWith(TEXT("say="))) { UtteranceId = TEXT("custom"); Utterance = UtteranceArg.Mid(4).TrimStartAndEnd(); }
	else
	{
		for (const StepSwitchArbitration::FUtterancePreset& Preset : StepSwitchArbitration::Presets) { if (UtteranceArg == Preset.Id) { UtteranceId = Preset.Id; Utterance = Preset.Text; } }
	}
	if (Utterance.IsEmpty()) { Out.Add(TEXT("rejected: utterance must be urgent|normal|relaxed|later or say=<text without spaces>")); return false; }
	const bool bInjected = !InjectKind.IsEmpty();
	if (bInjected && Mode == TEXT("local")) { Out.Add(TEXT("rejected: inject= applies only to llm|hybrid")); return false; }
	if (bInjected && !StepSwitchArbitration::InjectKinds().Contains(InjectKind))
	{ Out.Add(FString::Printf(TEXT("rejected: unknown inject kind (%s)"), *FString::Join(StepSwitchArbitration::InjectKinds(), TEXT(", ")))); return false; }
	if (bInjected && (!FMath::IsFinite(InjectDelay) || InjectDelay < 0.1f || InjectDelay > 10.0f))
	{ Out.Add(TEXT("rejected: inject_delay must be 0.1..10")); return false; }
	if (Mode != TEXT("local") && !bInjected && !AutonomyLLMClient) { Out.Add(TEXT("rejected: autonomy LLM client missing")); return false; }
	if (bPlanPoolArbitrationPending) { Out.Add(TEXT("rejected: a plan-pool arbitration request is pending")); return false; }

	StepSwitchArb = FNPCStepSwitchArbitration();
	FNPCStepSwitchArbitration& A = StepSwitchArb;
	A.Mode = Mode; A.UtteranceId = UtteranceId; A.Utterance = Utterance;
	A.InjectKind = InjectKind; A.InjectDelay = bInjected ? InjectDelay : 0.0f;
	A.PromptVersion = PromptVersion;
	if (Mode == TEXT("local")) { A.Source = TEXT("local"); A.DataClass = TEXT("local_reference"); A.Model = TEXT("none(local)"); }
	else if (bInjected) { A.Source = TEXT("injected:") + InjectKind; A.DataClass = TEXT("engineering_injection"); A.Model = TEXT("none(injected)"); }
	else { A.Source = TEXT("llm_api"); A.DataClass = TEXT("model_trial"); A.Model = AutonomyLLMClient->OpenAIModelName; }
	// Injected runs use a short timeout so offline checks stay fast; real requests outlast the HTTP timeout.
	A.DecisionTimeout = Mode == TEXT("local") ? 0.0f : bInjected ? InjectDelay + 3.0f : StepSwitchArbitration::RealDecisionTimeout;
	return StartStepSwitchCore(TEXT("arbitrate"), Remaining, 0.0f, Kind, bLast, Out);
}

bool UNPCAutonomyComponent::StartStepSwitchCore(const FString& Policy, float Remaining, float Delay,
	const FString& Kind, bool bLast, TArray<FString>& Out)
{
	if (!FMath::IsFinite(Remaining) || Remaining < 0.1f || Remaining > 20.0f
		|| (Remaining > 6.0f && Kind != TEXT("wait"))
		|| (Kind != TEXT("wait") && Kind != TEXT("animation") && Kind != TEXT("water")))
	{ Out.Add(TEXT("rejected: remaining 0.1..6 for animation/water, 0.1..20 for wait")); return false; }
	if (!LoadPlanPoolExperimentScenario(TEXT("step_switch_work"), 1, true, Out)) { return false; }
	StepSwitchArb.RunSerial = ++StepSwitchRunCounter;
	StepSwitchArb.RunId = FString::Printf(TEXT("ss_%s_%03d"), *FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S")), StepSwitchArb.RunSerial);
	StepSwitchDecision.Reset(); bStepSwitchScoreCaptured = false;
	StepSwitchPausedRemaining = 0.0f; StepSwitchPausedMoisture = -1.0f;
	StepSwitchResumedAt = -1.0; StepSwitchHandoverAt = -1.0;
	StepSwitchPolicy = Policy; StepSwitchThreshold = Remaining; StepSwitchDelay = Delay;
	StepSwitchOldID = 9001; StepSwitchCustomerID = 9002; StepSwitchOldIndex = 0;
	const int32 Index = FindSuspendedPlanIndexByID(StepSwitchOldID);
	if (!SuspendedPlans.IsValidIndex(Index)) { ResetPlanPoolExperiment(Out); return false; }
	FNPCSuspendedPlan& Old = SuspendedPlans[Index];
	Old.Plan.InterruptedStepProgress = 0.0f;
	if (!bLast) { Old.Plan.Steps.Add(TEXT("inspect_cafe_placeholder")); }
	for (FNPCAutonomyActivityDefinition& A : RuntimeActivities)
	{
		if (A.ActivityID == TEXT("check_supplies"))
		{
			// Long-duration diagnostic uses a real queue wait; never mislabels a shorter animation as 20 seconds.
			A.AnimationFallbackSeconds = Remaining > 6.0f ? Remaining + 4.0f : 9.0f;
			if (Kind == TEXT("animation"))
			{ A.Animation = TSoftObjectPtr<UAnimSequenceBase>(FSoftObjectPath(TEXT("/Game/Characters/OriginalCafeMaid/Animations/Anim_Searching_Files_High_OCM.Anim_Searching_Files_High_OCM"))); }
		}
	}
	if (Kind == TEXT("water"))
	{
		Old.Plan.Steps[0] = TEXT("water_flower"); Old.UnfinishedWaterPlantID = TEXT("Plant_03");
		for (TActorIterator<AWaterablePlantActor> It(GetWorld()); It; ++It)
		{ if (It->PlantID == TEXT("Plant_03")) { It->SetWaterNeed(65.0f, false); } }
	}
	if (IsStepSwitchArbitrated())
	{
		// Model-readable goals for the arbitrated runs only; legacy mechanics runs keep their fixture labels.
		Old.Plan.Goal = Kind == TEXT("water") ? TEXT("给 Plant_03 浇水") : TEXT("完成手头的备品检查");
		const int32 CustomerIndex = FindSuspendedPlanIndexByID(StepSwitchCustomerID);
		if (SuspendedPlans.IsValidIndex(CustomerIndex)) { SuspendedPlans[CustomerIndex].Plan.Goal = TEXT("按顾客要求整理吧台"); }
	}
	FString Failure;
	if (!ResumeSuspendedPlanByID(StepSwitchOldID, TEXT("step_switch_fixture"), Failure))
	{ Out.Add(Failure); ResetPlanPoolExperiment(Out); return false; }
	bPlanPoolExperimentExecuted = true;
	Out.Reset();
	StepSwitchPhase = 1; StepSwitchStarted = GetWorld()->GetTimeSeconds();
	GetWorld()->GetTimerManager().SetTimer(StepSwitchTimer, this, &UNPCAutonomyComponent::TickStepSwitchExperiment, 0.02f, true);
	LogStepSwitch(TEXT("started"), FString::Printf(TEXT("kind=%s threshold=%.2f last=%d run=%s mode=%s source=%s utterance=%s"),
		*Kind, Remaining, bLast, *StepSwitchArb.RunId, IsStepSwitchArbitrated() ? *StepSwitchArb.Mode : TEXT("legacy"),
		IsStepSwitchArbitrated() ? *StepSwitchArb.Source : TEXT("synthetic"), IsStepSwitchArbitrated() ? *StepSwitchArb.UtteranceId : TEXT("none")));
	if (IsStepSwitchArbitrated())
	{
		UE_LOG(LogTemp, Warning, TEXT("[StepSwitch] versions prompt=%s context=%s"),
			ULLMClient::GetStepSwitchPromptVersion(StepSwitchArb.PromptVersion), StepSwitchArbitration::ContextVersion(StepSwitchArb.PromptVersion));
	}
	Out.Add(FString::Printf(TEXT("started run %s; see [StepSwitch] lines"), *StepSwitchArb.RunId));
	return true;
}

void UNPCAutonomyComponent::AbortStepSwitchExperiment(const FString& Reason)
{
	if (!StepSwitchPhase) { return; }
	const bool bOwnedPause = StepSwitchPhase == 2 && ActivePlanID == StepSwitchOldID && ActivePlan.CurrentStepIndex == StepSwitchOldIndex;
	StepSwitchPhase = 0;
	// Invalidate any outstanding decision: a reply arriving after this is discarded and never falls back.
	const bool bCancelledPending = StepSwitchArb.bAwaiting;
	StepSwitchArb.bAwaiting = false;
	if (GetWorld()) { GetWorld()->GetTimerManager().ClearTimer(StepSwitchTimer); }
	if (bOwnedPause && ActionQueueComponent) { ActionQueueComponent->SetWorkPausedForExperiment(false, CurrentActivityID == TEXT("water_flower")); }
	TSharedPtr<FJsonObject> Extra = MakeShared<FJsonObject>();
	Extra->SetBoolField(TEXT("pending_request_cancelled"), bCancelledPending);
	LogStepSwitch(TEXT("aborted"), Reason + (bCancelledPending ? TEXT(" (pending request invalidated)") : TEXT("")), Extra);
}

void UNPCAutonomyComponent::SwitchExperimentToCustomer(bool bStepCompleted)
{
	StepSwitchHandoverAt = GetWorld()->GetTimeSeconds();
	StepSwitchPhase = 4; // Disarm the completion interception before invoking existing lifecycle methods.
	if (bStepCompleted)
	{
		LogStepSwitch(TEXT("step_completed"), FString::Printf(TEXT("next_index=%d resume_to_finish=%.3f"), ActivePlan.CurrentStepIndex,
			GetWorld()->GetTimeSeconds() - StepSwitchResumedAt));
		if (ActivePlan.Steps.IsValidIndex(ActivePlan.CurrentStepIndex)) { SuspendOrDiscardPlan(TEXT("step_boundary_yield")); }
		else { RecordPlanEvent(TEXT("plan_completed"), TEXT("step_switch_last_step")); ClearActivePlan(TEXT("completed")); }
	}
	else { InterruptAutonomy(TEXT("step_switch_yield_now")); }
	TSharedPtr<FJsonObject> Parked = MakeShared<FJsonObject>();
	const int32 OldIndex = FindSuspendedPlanIndexByID(StepSwitchOldID);
	Parked->SetBoolField(TEXT("old_plan_suspended"), SuspendedPlans.IsValidIndex(OldIndex));
	if (SuspendedPlans.IsValidIndex(OldIndex))
	{
		const FNPCAutonomyPlan& OldPlan = SuspendedPlans[OldIndex].Plan;
		Parked->SetNumberField(TEXT("suspended_at_step_index"), OldPlan.CurrentStepIndex);
		Parked->SetStringField(TEXT("suspended_at_step"), OldPlan.Steps.IsValidIndex(OldPlan.CurrentStepIndex) ? OldPlan.Steps[OldPlan.CurrentStepIndex] : FString());
	}
	FString Failure;
	if (!ResumeSuspendedPlanByID(StepSwitchCustomerID, TEXT("step_switch_customer"), Failure))
	{ AbortStepSwitchExperiment(TEXT("customer_start_failed:") + Failure); return; }
	LogStepSwitch(TEXT("customer_started"), FString::Printf(TEXT("wait_since_pause=%.3f pool=%d"),
		GetWorld()->GetTimeSeconds() - StepSwitchPausedAt, SuspendedPlans.Num()), Parked);
}

void UNPCAutonomyComponent::ExecuteStepSwitchDecision(double Now)
{
	// Single execution point for legacy and arbitrated runs. Leaves phase 2, so it cannot run twice.
	StepSwitchArb.bDecisionReady = false;
	if (StepSwitchDecision == StepSwitchArbitration::YieldNow) { SwitchExperimentToCustomer(false); }
	else if (StepSwitchDecision == StepSwitchArbitration::FinishStep)
	{
		if (!ActionQueueComponent->SetWorkPausedForExperiment(false, CurrentActivityID == TEXT("water_flower"))) { AbortStepSwitchExperiment(TEXT("resume_failed")); return; }
		StepSwitchResumedAt = Now;
		StepSwitchPhase = 3;
		LogStepSwitch(TEXT("step_resumed"), TEXT("finishing the current step only"));
	}
	else { AbortStepSwitchExperiment(TEXT("no_executable_decision")); }
}

void UNPCAutonomyComponent::TickStepSwitchExperiment()
{
	if (!GetWorld() || !StepSwitchPhase) { return; }
	const double Now = GetWorld()->GetTimeSeconds();
	const double Budget = StepSwitchArbitration::RunBudgetSeconds + (IsStepSwitchArbitrated() ? StepSwitchArb.DecisionTimeout : 0.0f);
	if (Now - StepSwitchStarted > Budget) { AbortStepSwitchExperiment(TEXT("timeout")); return; }
	if (PlanPoolExperimentScenarioId.IsEmpty() || !ActionQueueComponent)
	{ AbortStepSwitchExperiment(TEXT("context_invalid")); return; }
	if (StepSwitchPhase == 4)
	{
		if (ActivePlanID != StepSwitchCustomerID && !bActivityRunning)
		{
			const bool bCompleted = PlanPoolExperimentCompletedGoals.Contains(StepSwitchCustomerID);
			LogStepSwitch(bCompleted ? TEXT("completed") : TEXT("failed"), TEXT("customer terminal; inspect remaining pool; Scenario.Reset restores fixture"));
			StepSwitchPhase = 0; GetWorld()->GetTimerManager().ClearTimer(StepSwitchTimer);
		}
		return;
	}
	if (ActivePlanID != StepSwitchOldID || ActivePlan.CurrentStepIndex != StepSwitchOldIndex || !bActivityRunning)
	{ AbortStepSwitchExperiment(TEXT("stale_or_failed_step")); return; }
	const float Remaining = ActionQueueComponent->GetWorkSecondsRemaining(CurrentActivityID == TEXT("water_flower"));
	if (StepSwitchPhase == 1 && Remaining > 0.0f && Remaining <= StepSwitchThreshold)
	{
		if (!ActionQueueComponent->SetWorkPausedForExperiment(true, CurrentActivityID == TEXT("water_flower"))) { AbortStepSwitchExperiment(TEXT("pause_failed")); return; }
		StepSwitchPausedRemaining = ActionQueueComponent->GetWorkSecondsRemaining(CurrentActivityID == TEXT("water_flower")); StepSwitchPausedAt = Now;
		StepSwitchPausedMoisture = BoundWaterPlant.IsValid() ? BoundWaterPlant->GetMoisture() : -1.0f;
		StepSwitchPhase = 2;
		if (!CaptureStepSwitchScore()) { AbortStepSwitchExperiment(TEXT("score_context_invalid")); return; }
		LogStepSwitch(TEXT("paused"), FString::Printf(TEXT("remaining=%.3f moisture=%.3f"), StepSwitchPausedRemaining, StepSwitchPausedMoisture));
		if (IsStepSwitchArbitrated()) { BeginStepSwitchArbitration(); }
	}
	else if (StepSwitchPhase == 2)
	{
		if (!FMath::IsNearlyEqual(Remaining, StepSwitchPausedRemaining, 0.06f)
			|| (BoundWaterPlant.IsValid() && !FMath::IsNearlyEqual(BoundWaterPlant->GetMoisture(), StepSwitchPausedMoisture, 0.01f)))
		{ AbortStepSwitchExperiment(TEXT("pause_invariant_failed")); return; }
		if (IsStepSwitchArbitrated())
		{
			FNPCStepSwitchArbitration& A = StepSwitchArb;
			if (A.bAwaiting && Now - A.SentWorldTime > A.DecisionTimeout)
			{
				// Same context (checked above every tick): use the local suggestion frozen at the pause.
				A.bAwaiting = false;
				FinalizeStepSwitchDecision(A.LocalSuggestion, TEXT("fallback"), FString::Printf(TEXT("decision_timeout:%.1fs"), A.DecisionTimeout));
			}
			if (A.bDecisionReady && !A.bAwaiting) { ExecuteStepSwitchDecision(Now); }
			return;
		}
		if (Now - StepSwitchPausedAt < StepSwitchDelay) { return; }
		LogStepSwitch(TEXT("mock_reply"), FString::Printf(TEXT("actual_delay=%.3f"), Now - StepSwitchPausedAt));
		ExecuteStepSwitchDecision(Now);
	}
}

// Capture once while paused: reply latency cannot change scores or the local suggestion.
bool UNPCAutonomyComponent::CaptureStepSwitchScore()
{
	if (!IsStepSwitchFixtureLoaded() || StepSwitchPhase != 2) { return false; }
	const int32 Index = FindSuspendedPlanIndexByID(StepSwitchCustomerID);
	const TOptional<float> Bonus = StepSwitchScoring::FinishBonus(StepSwitchPausedRemaining);
	if (!SuspendedPlans.IsValidIndex(Index) || !Bonus.IsSet()) { return false; }
	StepSwitchFinishBonus = Bonus.GetValue();
	StepSwitchOldScore = ComputePlanConcern(ActivePlan, -1.0, &StepSwitchOldBreakdown, &StepSwitchFinishBonus);
	const float NoFinishBonus = 0.0f; // Customer work has not started; never credit it as zero seconds from completion.
	const FNPCSuspendedPlan& Customer = SuspendedPlans[Index];
	StepSwitchCustomerScore = ComputePlanConcern(Customer.Plan, Customer.SuspendedAtWorldTime,
		&StepSwitchCustomerBreakdown, &NoFinishBonus);
	// The pool estimator measures travel TO the work target, not post-work return travel.
	// Do not relabel that estimate as handover cost; keep return/cleanup unknown here.
	StepSwitchReturnEstimate = -1.0f;
	bStepSwitchScoreCaptured = true;
	// This is only a local experimental recommendation. Equality gives the customer priority.
	const FString Local = StepSwitchOldScore > StepSwitchCustomerScore ? StepSwitchArbitration::FinishStep : StepSwitchArbitration::YieldNow;
	if (IsStepSwitchArbitrated()) { StepSwitchArb.LocalSuggestion = Local; StepSwitchDecision.Reset(); }
	else { StepSwitchDecision = StepSwitchPolicy == TEXT("local_score") ? Local : StepSwitchPolicy; }
	LogStepSwitch(TEXT("scored"), FString::Printf(TEXT("remaining=%.3f bonus=%.3f old=%.3f customer=%.3f decision=%s local_suggestion=%s return_estimate=%.3f"),
		StepSwitchPausedRemaining, StepSwitchFinishBonus, StepSwitchOldScore, StepSwitchCustomerScore,
		StepSwitchDecision.IsEmpty() ? TEXT("pending") : *StepSwitchDecision, *Local, StepSwitchReturnEstimate));
	return true;
}

// ----------------------------------------------------------------------------------------------------------------
// Arbitrated runs
// ----------------------------------------------------------------------------------------------------------------

void UNPCAutonomyComponent::BuildStepSwitchContext()
{
	FNPCStepSwitchArbitration& A = StepSwitchArb;
	const FNPCAutonomyPlan& Plan = ActivePlan;
	const int32 Current = Plan.CurrentStepIndex;
	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("situation"), TEXT("Sumiha was carrying out the current step of her own plan when the customer spoke to her. "
		"The current step is paused while this decision is made; it is not finished."));
	Root->SetStringField(TEXT("customer_utterance"), A.Utterance);

	TSharedRef<FJsonObject> PlanObject = MakeShared<FJsonObject>();
	PlanObject->SetStringField(TEXT("goal"), Plan.Goal);
	PlanObject->SetArrayField(TEXT("completed_steps"), StepSwitchArbitration::Steps(Plan.Steps, 0, Current));
	TSharedRef<FJsonObject> Step = MakeShared<FJsonObject>();
	Step->SetStringField(TEXT("activity"), Plan.Steps.IsValidIndex(Current) ? Plan.Steps[Current] : FString());
	Step->SetStringField(TEXT("position"), FString::Printf(TEXT("%d/%d"), Current + 1, Plan.Steps.Num()));
	Step->SetStringField(TEXT("state"), TEXT("paused_awaiting_decision"));
	Step->SetBoolField(TEXT("finished"), false);
	PlanObject->SetObjectField(TEXT("current_step"), Step);
	PlanObject->SetArrayField(TEXT("later_steps"), StepSwitchArbitration::Steps(Plan.Steps, Current + 1, Plan.Steps.Num()));
	PlanObject->SetBoolField(TEXT("goal_valid"), true);
	PlanObject->SetStringField(TEXT("validity_basis"), TEXT("checked locally at the pause: the current step is still running with its target held"));
	Root->SetObjectField(TEXT("current_plan"), PlanObject);

	TSharedRef<FJsonObject> Customer = MakeShared<FJsonObject>();
	const int32 CustomerIndex = FindSuspendedPlanIndexByID(StepSwitchCustomerID);
	if (SuspendedPlans.IsValidIndex(CustomerIndex))
	{
		const FNPCSuspendedPlan& Record = SuspendedPlans[CustomerIndex];
		FString GateReason;
		const ENPCPlanGate Gate = EvaluateSuspendedPlanGate(Record, GateReason, false);
		Customer->SetStringField(TEXT("goal"), Record.Plan.Goal);
		Customer->SetArrayField(TEXT("steps"), StepSwitchArbitration::Steps(Record.Plan.Steps, Record.Plan.CurrentStepIndex, Record.Plan.Steps.Num()));
		Customer->SetBoolField(TEXT("started"), false);
		Customer->SetStringField(TEXT("local_gate"), GetPlanGateName(Gate));
		Customer->SetStringField(TEXT("gate_reason"), GateReason);
	}
	Root->SetObjectField(TEXT("customer_request"), Customer);

	TArray<TSharedPtr<FJsonValue>> Options;
	auto AddOption = [&Options](const TCHAR* Decision, const TCHAR* Effect)
	{
		TSharedRef<FJsonObject> Option = MakeShared<FJsonObject>();
		Option->SetStringField(TEXT("decision"), Decision);
		Option->SetStringField(TEXT("effect"), Effect);
		Option->SetBoolField(TEXT("executable"), true);
		Options.Add(MakeShared<FJsonValueObject>(Option));
	};
	if (A.PromptVersion == 1)
	{
		// step_switch_context_v1 (frozen).
		AddOption(StepSwitchArbitration::YieldNow, TEXT("The current step stays unfinished. The current plan, including the unfinished current step and its later steps, "
			"is kept suspended and can be resumed later. She starts the customer's request now."));
		AddOption(StepSwitchArbitration::FinishStep, TEXT("She completes only the current step. Before any later step starts, the remaining later steps (if any) are kept "
			"suspended and can be resumed later. Then she starts the customer's request. This does not complete the whole current plan."));
	}
	else
	{
		// step_switch_context_v2: unambiguous ids; same effects as v1, stated from Sumiha's side.
		AddOption(TEXT("go_to_customer_now"), TEXT("Sumiha leaves her current step unfinished and starts the customer's request immediately. "
			"The whole current plan, including the unfinished current step and its later steps, is kept suspended and can be resumed later."));
		AddOption(TEXT("finish_current_step_first"), TEXT("Sumiha first completes only her current step. Before any later step starts, the remaining "
			"later steps (if any) are kept suspended and can be resumed later. Then she starts the customer's request. "
			"This does not complete the whole current plan."));
	}
	Root->SetArrayField(TEXT("options"), Options);
	TArray<TSharedPtr<FJsonValue>> NotProvided;
	NotProvided.Add(MakeShared<FJsonValueString>(TEXT("exact remaining duration of the current step")));
	NotProvided.Add(MakeShared<FJsonValueString>(TEXT("time needed for cleanup, return and travel before the customer's request can start")));
	Root->SetArrayField(TEXT("not_provided"), NotProvided);

	A.SharedContextJson = StepSwitchArbitration::Serialize(Root);
	A.SharedContextCrc = FCrc::StrCrc32(*A.SharedContextJson);
	if (A.Mode == TEXT("hybrid"))
	{
		// The only input difference between llm and hybrid: the local evidence pack (scores, parts, suggestion).
		TSharedRef<FJsonObject> Evidence = MakeShared<FJsonObject>();
		Evidence->SetStringField(TEXT("score_version"), TEXT("finish_convenience_v1"));
		Evidence->SetObjectField(TEXT("current_plan"), StepSwitchArbitration::Breakdown(StepSwitchOldBreakdown, StepSwitchOldScore));
		Evidence->SetObjectField(TEXT("customer_request"), StepSwitchArbitration::Breakdown(StepSwitchCustomerBreakdown, StepSwitchCustomerScore));
		// The suggestion uses the same option ids as this context version's options.
		const FString FinishLabel = StepSwitchReply::LabelFor(StepSwitchArbitration::FinishStep, A.PromptVersion);
		const FString YieldLabel = StepSwitchReply::LabelFor(StepSwitchArbitration::YieldNow, A.PromptVersion);
		Evidence->SetStringField(TEXT("local_suggestion"), StepSwitchReply::LabelFor(A.LocalSuggestion, A.PromptVersion));
		Evidence->SetStringField(TEXT("suggestion_rule"), FString::Printf(TEXT("%s only when the current plan's score is higher than "
			"the customer request's score; otherwise %s"), *FinishLabel, *YieldLabel));
		if (A.PromptVersion >= 3)
		{
			// Qualitative hint from the SIGN of the current plan's finish convenience G(t) only: no new threshold, no seconds.
			const TCHAR* Hint = StepSwitchFinishBonus > 0.0f ? TEXT("the current step is close to completion")
				: StepSwitchFinishBonus < 0.0f ? TEXT("the current step still has a fair amount of work left")
				: TEXT("the current step is neither close to completion nor far from it");
			Evidence->SetStringField(TEXT("current_step_progress_hint"), Hint);
			Evidence->SetStringField(TEXT("note"), TEXT("Scores are 0-100 and reflect task state only: commitment, remaining task steps, "
				"time decay and how close the current step is to completion. They do not judge how urgent the customer is. "
				"finish_convenience is based on the current step's remaining work time measured when it paused (positive when little "
				"work remains, negative when much remains). It excludes cleanup, return and travel, so the full switching cost is "
				"unknown. The customer request has not started, so it gets no finish convenience. This is advisory evidence, not a rule."));
		}
		else
		{
			// v1 / v2 note (frozen).
			Evidence->SetStringField(TEXT("note"), TEXT("Scores are 0-100 and computed locally from commitment, remaining task steps, time decay "
				"and finish convenience; the customer's words are not used. finish_convenience is based on the current step's remaining work time "
				"measured when it paused (positive when little work remains, negative when much remains). It excludes cleanup, return and travel, "
				"so the full switching cost is uncertain. The customer request has not started, so it gets no finish convenience. "
				"This is advisory evidence, not a rule."));
		}
		if (A.PromptVersion >= 4)
		{
			// Provenance-only intervention. All v3 evidence and shared/system text stay unchanged.
			Evidence->SetStringField(TEXT("provenance"), TEXT("This evidence is generated by the game program from the current in-game state. "
				"The remaining work of the current action is measured from its actual execution state at the pause, not estimated by a language model. "
				"The scores summarize those observations using preset scoring rules, and the local suggestion is produced by comparing the scores. "
				"The observations are measurements; the scoring rules and suggestion are designed heuristics, not an objectively correct decision."));
		}
		if (A.PromptVersion >= 5)
		{
			Evidence->SetStringField(TEXT("score_meaning"), TEXT("These scores support the immediate execution-order decision at this pause, "
				"not a ranking of the overall importance of the two plans. The current_plan score expresses the local tendency to finish "
				"only the current step before starting the customer's request. The customer_request score expresses the competing tendency "
				"to start that request now and suspend the unfinished current step. A higher current_plan score supports finishing this step first; "
				"a higher customer_request score supports going to the customer now. This is local evidence for the choice, not a binding decision; "
				"it does not establish the customer's willingness to wait."));
		}
		if (A.PromptVersion == 6)
		{
			// Describe the aggregate preference and actual execution consequences, not inferred customer reactions.
			const bool bSuggestFinish = A.LocalSuggestion == StepSwitchArbitration::FinishStep;
			Evidence->SetStringField(TEXT("suggestion_explanation"), bSuggestFinish
				? TEXT("The local aggregate score favors finishing the current step before responding to the customer. "
					"If Sumiha instead goes to the customer now, the current step remains unfinished and is suspended with the old plan for later resumption.")
				: TEXT("The local aggregate-score comparison favors responding to the customer now (ties also favor the customer). "
					"If Sumiha instead finishes the current step first, the customer's task will not start until that step has completed."));
			Evidence->SetStringField(TEXT("interpretation_limits"), TEXT("The aggregate score difference expresses a relative preference under preset weighted rules. "
				"It does not establish the customer's willingness to wait, predict anger or dissatisfaction, or by itself indicate how much work remains. "
				"Execution consequences follow from the selected option, not from the score difference. The recommendation remains advisory."));
		}
		Root->SetObjectField(TEXT("local_evidence"), Evidence);
	}
	A.ContextJson = StepSwitchArbitration::Serialize(Root);
}

void UNPCAutonomyComponent::BeginStepSwitchArbitration()
{
	FNPCStepSwitchArbitration& A = StepSwitchArb;
	// Local feasibility first: only ask when both options can actually execute.
	const int32 CustomerIndex = FindSuspendedPlanIndexByID(StepSwitchCustomerID);
	FString GateReason;
	if (!SuspendedPlans.IsValidIndex(CustomerIndex)
		|| EvaluateSuspendedPlanGate(SuspendedPlans[CustomerIndex], GateReason, false) != ENPCPlanGate::Ready)
	{ AbortStepSwitchExperiment(TEXT("customer_not_executable:") + GateReason); return; }
	BuildStepSwitchContext();
	A.bRequested = true;
	A.SentWorldTime = GetWorld()->GetTimeSeconds();
	A.SentPlatformSeconds = FPlatformTime::Seconds();
	A.ScenarioLoadedWorldTime = PlanPoolExperimentLoadedWorldTime;
	const bool bInjected = !A.InjectKind.IsEmpty();
	if (A.Mode == TEXT("local")) { A.RequestId = 0; }
	else if (bInjected) { A.RequestId = -(++StepSwitchInjectedCounter); A.bAwaiting = true; }
	else
	{
		A.bAwaiting = true;
		A.RequestId = AutonomyLLMClient ? AutonomyLLMClient->SendStepSwitchMessage(A.ContextJson, A.PromptVersion,
			FOnPlanArbitrationCompleteNative::CreateUObject(this, &UNPCAutonomyComponent::HandleStepSwitchReply, A.RunSerial)) : 0;
	}
	TSharedPtr<FJsonObject> Extra = MakeShared<FJsonObject>();
	Extra->SetStringField(TEXT("shared_context_json"), A.SharedContextJson);
	Extra->SetStringField(TEXT("context_json"), A.ContextJson);
	if (bInjected) { Extra->SetNumberField(TEXT("inject_delay"), A.InjectDelay); }
	LogStepSwitch(TEXT("arbitration_requested"), FString::Printf(TEXT("mode=%s source=%s request=%d local_suggestion=%s timeout=%.1f"),
		*A.Mode, *A.Source, A.RequestId, *A.LocalSuggestion, A.DecisionTimeout), Extra);
	if (A.Mode == TEXT("local")) { FinalizeStepSwitchDecision(A.LocalSuggestion, TEXT("local"), FString()); return; }
	if (bInjected) { ScheduleStepSwitchInjection(); return; }
	if (A.RequestId == 0)
	{
		A.bAwaiting = false;
		FinalizeStepSwitchDecision(A.LocalSuggestion, TEXT("fallback"), TEXT("not_sent:api_key_or_client_missing"));
	}
}

void UNPCAutonomyComponent::ScheduleStepSwitchInjection()
{
	const FNPCStepSwitchArbitration& A = StepSwitchArb;
	const FString Kind = A.InjectKind;
	const int32 Serial = A.RunSerial;
	const int32 Id = A.RequestId;
	const float Delay = A.InjectDelay;
	// Invalid replies propose the opposite of the local suggestion, so a fallback is visible in the outcome.
	const FString Opposite = A.LocalSuggestion == StepSwitchArbitration::YieldNow ? StepSwitchArbitration::FinishStep : StepSwitchArbitration::YieldNow;
	// Injected replies use the model-facing labels of this run's prompt version (Opposite stays an internal decision).
	const int32 Version = A.PromptVersion;
	auto Label = [Version](const FString& Internal) { return FString(StepSwitchReply::LabelFor(Internal, Version)); };
	auto Reply = [Label](const FString& Decision)
	{
		return FString::Printf(TEXT("{\"customer_urgency\":\"normal\",\"reason\":\"injected test reply\",\"decision\":\"%s\"}"), *Label(Decision));
	};
	auto Deliver = [this, Serial](float At, int32 RequestId, bool bOk, const FString& Content)
	{
		FTimerHandle Handle;
		// Not tied to StepSwitchTimer: late deliveries must still arrive after Abort / Reset to prove they are discarded.
		GetWorld()->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(this, [this, Serial, RequestId, bOk, Content]()
		{
			HandleStepSwitchReply(RequestId, bOk, Content, 0, 0, Serial);
		}), At, false);
	};
	if (Kind == TEXT("yield")) { Deliver(Delay, Id, true, Reply(StepSwitchArbitration::YieldNow)); }
	else if (Kind == TEXT("finish")) { Deliver(Delay, Id, true, Reply(StepSwitchArbitration::FinishStep)); }
	else if (Kind == TEXT("missing_field"))
	{ Deliver(Delay, Id, true, FString::Printf(TEXT("{\"customer_urgency\":\"normal\",\"decision\":\"%s\"}"), *Label(Opposite))); }
	else if (Kind == TEXT("wrong_type"))
	{ Deliver(Delay, Id, true, FString::Printf(TEXT("{\"customer_urgency\":2,\"decision\":\"%s\",\"reason\":\"injected\"}"), *Label(Opposite))); }
	else if (Kind == TEXT("invalid_enum"))
	{ Deliver(Delay, Id, true, TEXT("{\"customer_urgency\":\"normal\",\"decision\":\"finish_whole_plan\",\"reason\":\"injected\"}")); }
	else if (Kind == TEXT("empty_reason"))
	{ Deliver(Delay, Id, true, FString::Printf(TEXT("{\"customer_urgency\":\"normal\",\"decision\":\"%s\",\"reason\":\"\"}"), *Label(Opposite))); }
	else if (Kind == TEXT("v1_label"))
	{
		// A frozen-v1 label (opposite of the local suggestion): an invalid enum under v2, so it must fall back.
		Deliver(Delay, Id, true, FString::Printf(TEXT("{\"customer_urgency\":\"normal\",\"reason\":\"injected\",\"decision\":\"%s\"}"),
			StepSwitchReply::LabelFor(Opposite, 1)));
	}
	else if (Kind == TEXT("bad_json")) { Deliver(Delay, Id, true, TEXT("{\"customer_urgency\":\"normal\",\"decision\":")); }
	else if (Kind == TEXT("network_error")) { Deliver(Delay, Id, false, TEXT("network_error_or_timeout(injected)")); }
	else if (Kind == TEXT("timeout")) { Deliver(A.DecisionTimeout + 1.0f, Id, true, Reply(Opposite)); } // Arrives after the timeout fallback.
	else if (Kind == TEXT("wrong_id")) { Deliver(Delay, Id - 1000, true, Reply(Opposite)); } // Then the timeout fallback applies.
	else if (Kind == TEXT("duplicate")) { Deliver(Delay, Id, true, Reply(Opposite)); Deliver(Delay + 0.25f, Id, true, Reply(Opposite)); }
	else if (Kind == TEXT("late_after_abort"))
	{
		FTimerHandle Handle;
		GetWorld()->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(this, [this, Serial]()
		{
			if (StepSwitchArb.RunSerial != Serial || !StepSwitchPhase) { return; }
			AbortStepSwitchExperiment(TEXT("injected_abort_reset"));
			TArray<FString> Lines; ResetPlanPoolExperiment(Lines);
		}), Delay * 0.5f, false);
		Deliver(Delay, Id, true, Reply(Opposite));
	}
}

bool UNPCAutonomyComponent::CheckStepSwitchReplyContext(FString& OutReason) const
{
	if (StepSwitchPhase != 2) { OutReason = FString::Printf(TEXT("phase_%d"), StepSwitchPhase); return false; }
	if (!IsStepSwitchFixtureLoaded()) { OutReason = TEXT("fixture_unloaded"); return false; }
	if (!FMath::IsNearlyEqual(PlanPoolExperimentLoadedWorldTime, StepSwitchArb.ScenarioLoadedWorldTime)) { OutReason = TEXT("scenario_reloaded"); return false; }
	if (ActivePlanID != StepSwitchOldID || ActivePlan.CurrentStepIndex != StepSwitchOldIndex || !bActivityRunning)
	{ OutReason = TEXT("step_changed"); return false; }
	if (FindSuspendedPlanIndexByID(StepSwitchCustomerID) == INDEX_NONE) { OutReason = TEXT("customer_plan_missing"); return false; }
	if (!ActionQueueComponent
		|| !FMath::IsNearlyEqual(ActionQueueComponent->GetWorkSecondsRemaining(CurrentActivityID == TEXT("water_flower")), StepSwitchPausedRemaining, 0.06f))
	{ OutReason = TEXT("pause_not_held"); return false; }
	return true;
}

void UNPCAutonomyComponent::HandleStepSwitchReply(int32 RequestId, bool bSuccess, const FString& ContentOrError,
	int32 PromptTokens, int32 CompletionTokens, int32 RunSerial)
{
	FNPCStepSwitchArbitration& A = StepSwitchArb;
	auto Discard = [&](const FString& Why)
	{
		TSharedPtr<FJsonObject> Extra = MakeShared<FJsonObject>();
		Extra->SetNumberField(TEXT("discarded_request_id"), RequestId);
		Extra->SetNumberField(TEXT("discarded_run_serial"), RunSerial);
		Extra->SetBoolField(TEXT("discarded_transport_ok"), bSuccess);
		Extra->SetStringField(TEXT("discarded_reply"), ContentOrError.Left(2000));
		Extra->SetStringField(TEXT("discard_reason"), Why);
		LogStepSwitch(TEXT("reply_discarded"), FString::Printf(TEXT("request=%d reason=%s (not executed, no fallback)"), RequestId, *Why), Extra);
	};
	if (RunSerial != A.RunSerial) { Discard(TEXT("run_mismatch")); return; }
	if (!A.bAwaiting)
	{
		Discard(A.FinalDecision.IsEmpty() ? (StepSwitchPhase == 0 ? TEXT("late:run_ended") : TEXT("late:not_awaiting"))
			: TEXT("duplicate_or_late:decision_already_made"));
		return;
	}
	if (RequestId != A.RequestId) { Discard(TEXT("request_mismatch")); return; }
	FString Why;
	if (!CheckStepSwitchReplyContext(Why))
	{
		A.bAwaiting = false;
		Discard(TEXT("stale_context:") + Why);
		AbortStepSwitchExperiment(TEXT("stale_reply_context:") + Why);
		return;
	}
	A.bAwaiting = false;
	A.LatencySeconds = FPlatformTime::Seconds() - A.SentPlatformSeconds;
	A.RawReply = ContentOrError.Left(4000);
	A.PromptTokens = PromptTokens; A.CompletionTokens = CompletionTokens;
	A.RemainingAtReply = ActionQueueComponent->GetWorkSecondsRemaining(CurrentActivityID == TEXT("water_flower"));
	A.MoistureAtReply = BoundWaterPlant.IsValid() ? BoundWaterPlant->GetMoisture() : -1.0f;
	if (!bSuccess)
	{
		FinalizeStepSwitchDecision(A.LocalSuggestion, TEXT("fallback"), TEXT("transport:") + ContentOrError.Left(200));
		return;
	}
	const StepSwitchReply::FResult Result = StepSwitchReply::Validate(ContentOrError, A.PromptVersion);
	A.ModelDecisionInternal = Result.Decision;
	A.ReportedUrgency = Result.Urgency; A.RawDecision = Result.RawDecision; A.ModelReason = Result.Reason;
	A.bModelValid = Result.bValid;
	if (Result.bValid) { FinalizeStepSwitchDecision(Result.Decision, TEXT("model"), FString()); }
	else { FinalizeStepSwitchDecision(A.LocalSuggestion, TEXT("fallback"), TEXT("invalid_reply:") + FString::Join(Result.Errors, TEXT(","))); }
}

void UNPCAutonomyComponent::FinalizeStepSwitchDecision(const FString& Decision, const TCHAR* DecisionSource, const FString& FallbackReason)
{
	FNPCStepSwitchArbitration& A = StepSwitchArb;
	if (A.bDecisionReady || !A.FinalDecision.IsEmpty() || StepSwitchPhase != 2) { return; } // Exactly once per run.
	A.FinalDecision = Decision;
	A.DecisionSource = DecisionSource;
	A.FallbackReason = FallbackReason;
	A.DecidedWorldTime = GetWorld()->GetTimeSeconds();
	A.bDecisionReady = true;
	StepSwitchDecision = Decision;
	LogStepSwitch(TEXT("decision"), FString::Printf(TEXT("final=%s source=%s model_decision=%s urgency=%s valid=%d fallback=%s latency=%.3f"),
		*Decision, DecisionSource, A.RawDecision.IsEmpty() ? TEXT("-") : *A.RawDecision, A.ReportedUrgency.IsEmpty() ? TEXT("-") : *A.ReportedUrgency,
		A.bModelValid, FallbackReason.IsEmpty() ? TEXT("-") : *FallbackReason, A.LatencySeconds));
}
