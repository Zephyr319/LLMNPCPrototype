// D-015: division of labour between the LLM and local code for judgment 1 (when to switch) in normal play.
// By default she keeps working while the reply is generated, and the model is shown the work expected to be left when it
// arrives. Cafe.JudgmentFreeze 1 stops the step instead, for controlled comparisons. No extra LLM call is made.
#include "NPCAutonomyComponent.h"

#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "NPCActionQueueComponent.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "StepSwitchReply.h"
#include "StepSwitchScoring.h"
#include "SwitchJudgment.h"
#include "TimerManager.h"
#include "WaterablePlantActor.h"

namespace
{
	TAutoConsoleVariable<FString> CVarCafeJudgmentMode(
		TEXT("Cafe.JudgmentMode"),
		TEXT("demo"),
		TEXT("Normal play, research mode ON: who decides when to switch to the customer.\n"
			"demo = local score at reply time, step keeps running (midterm demo behaviour, default)\n"
			"A = LLM decides, dialogue only | B = LLM decides, + raw work state | C = LLM decides, + raw state + local score\n"
			"D = LLM weighs the request, local code decides | E = fixed weight, local code decides\n"
			"See also Cafe.JudgmentFreeze."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarCafeJudgmentFreeze(
		TEXT("Cafe.JudgmentFreeze"),
		0,
		TEXT("Modes A-E: 0 = she keeps working while the reply is generated (default, looks natural); "
			"1 = the current step stands still until the reply (controlled comparison, visible pause of several seconds)."),
		ECVF_Default);

	constexpr float JudgmentFreezeTimeoutSeconds = 15.0f;
	constexpr const TCHAR* JudgmentPromptVersion = TEXT("switch_judgment_prompt_v3");

	SwitchJudgment::EMode CurrentMode()
	{
		SwitchJudgment::EMode Mode = SwitchJudgment::EMode::Demo;
		const FString Text = CVarCafeJudgmentMode.GetValueOnGameThread();
		if (!SwitchJudgment::ParseMode(Text, Mode))
		{
			UE_LOG(LogTemp, Warning, TEXT("[SwitchJudgment] unknown Cafe.JudgmentMode '%s'; using demo."), *Text);
			return SwitchJudgment::EMode::Demo;
		}
		return Mode;
	}

	FString ToJson(const TSharedRef<FJsonObject>& Object)
	{
		FString Out;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
		FJsonSerializer::Serialize(Object, Writer);
		return Out;
	}

	double RoundTenth(float Value) { return FMath::RoundToDouble(static_cast<double>(Value) * 10.0) / 10.0; }

	FString BuildRules(SwitchJudgment::EMode Mode, bool bFrozen)
	{
		// Same in A-E, so the wording of the reply does not depend on who decides.
		FString Rules = TEXT("Switch timing (applies to this reply only):\n");
		Rules += bFrozen
			? TEXT("- Sumiha's current work step is paused while you answer. It is not finished.\n")
			: TEXT("- Sumiha is in the middle of a work step and keeps working while you answer. It is not finished.\n");
		Rules += TEXT("- This section never changes which actions you output. When the customer asks for something she can do, output its action in "
			"actions exactly as the action rules say, even though she is still working; the local system starts it at the right time. "
			"A request accepted in reply without its action is never carried out.\n"
			"- Wording of reply only: acknowledge the request, do not say when she will start (no \u3059\u3050\u306B or similar) and do not ask the "
			"customer to wait; the local system adds a timing line when it is needed.\n");
		if (Mode == SwitchJudgment::EMode::E) { return Rules; }

		Rules += TEXT("- Service principle: a request a customer makes to her in person normally takes priority over work she scheduled "
			"for herself, unless the customer indicates that it can wait.\n"
			"- Whenever the customer asks for something, you must also output a top-level object switch_judgment, placed right after strategy. It is separate from the top-level decision, "
			"which keeps its own allowed values. Use the customer's words and the switch context "
			"below. A value listed as not provided is unknown, not zero; do not guess it.\n"
			"- customer_urgency: judge it from what the customer said: urgent, normal or relaxed.\n"
			"- reason: one short Japanese sentence.\n");
		if (Mode == SwitchJudgment::EMode::D)
		{
			Rules += TEXT("- request_weight: a number from 0 to 85 saying how strongly this request should pull Sumiha away from her own work. "
				"Reference points: 20 = the customer says it can wait, 45 = an ordinary request, 70 = the customer is in a hurry. "
				"Use values in between when they fit better. Local code combines it with the measured work state and makes the decision.\n"
				"- Format: \"switch_judgment\": {\"customer_urgency\":\"urgent|normal|relaxed\",\"reason\":\"...\",\"request_weight\":0}\n");
			return Rules;
		}
		Rules += TEXT("- switch_choice: the option that matches your reason.\n"
			"  go_to_customer_now: she leaves the current step unfinished and starts the request immediately; the unfinished step can be resumed later.\n"
			"  finish_current_step_first: she finishes only the current step, not the rest of her plan, then starts the request.\n"
			"  Neither option cancels anything.\n");
		if (Mode == SwitchJudgment::EMode::C)
		{
			Rules += TEXT("- local_evidence is advice computed locally from the work state. It does not consider what the customer said. "
				"You may follow or overrule it.\n");
		}
		Rules += TEXT("- Format: \"switch_judgment\": {\"customer_urgency\":\"urgent|normal|relaxed\",\"reason\":\"...\","
			"\"switch_choice\":\"go_to_customer_now|finish_current_step_first\"}\n");
		return Rules;
	}
}

FString UNPCAutonomyComponent::GetSwitchJudgmentModeName()
{
	return SwitchJudgment::ModeName(CurrentMode());
}

bool UNPCAutonomyComponent::IsSwitchJudgmentBoundToCurrentStep() const
{
	return IsCurrentStepDeferrable()
		&& SwitchJudgmentState.PlanID == ActivePlanID
		&& SwitchJudgmentState.StepIndex == ActivePlan.CurrentStepIndex
		&& SwitchJudgmentState.ActivityID.Equals(CurrentActivityID, ESearchCase::IgnoreCase);
}

FString UNPCAutonomyComponent::BeginSwitchJudgment(const FString& PlayerMessage)
{
	AbandonSwitchJudgment(TEXT("new_player_request"));
	const SwitchJudgment::EMode Mode = CurrentMode();
	if (Mode == SwitchJudgment::EMode::Demo || !IsResearchModeEnabled() || !IsNormalPlayForResearchMode() || !IsCurrentStepDeferrable())
	{
		return FString();
	}

	const bool bWaterWork = CurrentActivityID.Equals(TEXT("water_flower"), ESearchCase::IgnoreCase);
	const bool bFreeze = CVarCafeJudgmentFreeze.GetValueOnGameThread() > 0;
	const float RemainingNow = ActionQueueComponent->GetWorkSecondsRemaining(bWaterWork);
	const float Remaining = RemainingNow < 0.0f ? RemainingNow
		: SwitchJudgment::RemainingAtReply(RemainingNow, SwitchJudgmentExpectedLatency, bFreeze);
	const float NeutralSeconds = GetDeferralNeutralSeconds();
	const TOptional<float> FinishBonus = StepSwitchScoring::FinishBonus(Remaining, NeutralSeconds);
	if (!FinishBonus.IsSet())
	{
		// Walking or preparing: there is no measurable work step to finish, so there is nothing to judge.
		UE_LOG(LogTemp, Log, TEXT("[SwitchJudgment] not started: remaining work unknown. Activity=%s"), *CurrentActivityID);
		return FString();
	}

	FNPCSwitchJudgmentState& S = SwitchJudgmentState;
	S = FNPCSwitchJudgmentState();
	S.bPending = true;
	S.Mode = SwitchJudgment::ModeName(Mode);
	S.PlanID = ActivePlanID;
	S.StepIndex = ActivePlan.CurrentStepIndex;
	S.ActivityID = CurrentActivityID;
	S.Remaining = Remaining;
	S.StartedRealTime = FPlatformTime::Seconds();
	const float Bonus = FinishBonus.GetValue();
	S.OldScore = ComputePlanConcern(ActivePlan, -1.0, &S.OldBreakdown, &Bonus);
	S.CustomerScore = SwitchJudgment::CustomerScore(PlanBaseConcernMedium, bResumeTaskPlansAfterService ? PlanTaskStepBonus : 0.0f);
	S.bLocalFinishFirst = S.OldScore > S.CustomerScore; // Equality gives the customer priority.

	S.bFrozeWork = bFreeze
		&& (ActionQueueComponent->IsWorkPaused() || ActionQueueComponent->SetWorkPausedForExperiment(true, bWaterWork));
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(SwitchJudgmentTimeoutHandle, this,
			&UNPCAutonomyComponent::HandleSwitchJudgmentTimeout, JudgmentFreezeTimeoutSeconds, false);
	}

	TSharedRef<FJsonObject> Context = MakeShared<FJsonObject>();
	Context->SetStringField(TEXT("current_step"), CurrentActivityID);
	TArray<TSharedPtr<FJsonValue>> NotProvided;
	if (SwitchJudgment::ModelSeesState(Mode))
	{
		TSharedRef<FJsonObject> State = MakeShared<FJsonObject>();
		State->SetNumberField(TEXT("current_step_remaining_seconds_at_reply"), RoundTenth(Remaining));
		TArray<TSharedPtr<FJsonValue>> LaterSteps;
		for (int32 Index = ActivePlan.CurrentStepIndex + 1; Index < ActivePlan.Steps.Num(); ++Index)
		{
			LaterSteps.Add(MakeShared<FJsonValueString>(ActivePlan.Steps[Index]));
		}
		State->SetArrayField(TEXT("later_steps_of_her_plan"), LaterSteps);
		if (bWaterWork && BoundWaterPlant.IsValid())
		{
			State->SetNumberField(TEXT("plant_moisture"), RoundTenth(BoundWaterPlant->GetMoisture()));
			State->SetNumberField(TEXT("plant_needs_water_below"), BoundWaterPlant->NeedsWaterEnterMoisture);
			State->SetNumberField(TEXT("plant_fully_watered_at"), BoundWaterPlant->NeedsWaterClearMoisture);
		}
		Context->SetObjectField(TEXT("work_state"), State);
	}
	else
	{
		NotProvided.Add(MakeShared<FJsonValueString>(TEXT("remaining duration of the current step")));
		NotProvided.Add(MakeShared<FJsonValueString>(TEXT("later steps of her plan and how much the work is still needed")));
	}
	NotProvided.Add(MakeShared<FJsonValueString>(TEXT("time for putting tools away and walking to the request")));
	Context->SetArrayField(TEXT("not_provided"), NotProvided);
	if (Mode == SwitchJudgment::EMode::C)
	{
		TSharedRef<FJsonObject> Evidence = MakeShared<FJsonObject>();
		Evidence->SetNumberField(TEXT("current_work_score"), RoundTenth(S.OldScore));
		Evidence->SetStringField(TEXT("current_work_score_parts"), S.OldBreakdown);
		Evidence->SetNumberField(TEXT("customer_request_score"), RoundTenth(S.CustomerScore));
		Evidence->SetStringField(TEXT("local_suggestion"),
			S.bLocalFinishFirst ? TEXT("finish_current_step_first") : TEXT("go_to_customer_now"));
		Context->SetObjectField(TEXT("local_evidence"), Evidence);
	}
	const FString ContextJson = ToJson(Context);

	TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("mode"), S.Mode);
	Payload->SetStringField(TEXT("prompt_version"), JudgmentPromptVersion);
	Payload->SetStringField(TEXT("player_message"), PlayerMessage);
	Payload->SetStringField(TEXT("activity"), S.ActivityID);
	Payload->SetNumberField(TEXT("plan_id"), S.PlanID);
	Payload->SetNumberField(TEXT("step_index"), S.StepIndex);
	Payload->SetNumberField(TEXT("remaining_seconds_at_utterance"), RemainingNow);
	Payload->SetNumberField(TEXT("remaining_seconds_expected_at_reply"), Remaining);
	Payload->SetNumberField(TEXT("neutral_seconds"), NeutralSeconds);
	Payload->SetNumberField(TEXT("old_score"), S.OldScore);
	Payload->SetNumberField(TEXT("customer_score_fixed_weight"), S.CustomerScore);
	Payload->SetBoolField(TEXT("local_finish_first"), S.bLocalFinishFirst);
	Payload->SetBoolField(TEXT("work_frozen"), S.bFrozeWork);
	Payload->SetStringField(TEXT("context"), ContextJson);
	RecordResearchEvent(TEXT("switch_judgment_started"), Payload);
	UE_LOG(LogTemp, Log, TEXT("[SwitchJudgment] started. Mode=%s Activity=%s Remaining=%.2fs ExpectedAtReply=%.2fs Old=%.1f Customer=%.1f Frozen=%s Context=%s"),
		*S.Mode, *S.ActivityID, RemainingNow, Remaining, S.OldScore, S.CustomerScore, S.bFrozeWork ? TEXT("true") : TEXT("false"), *ContextJson);
	SetResearchModeNote(FString::Printf(TEXT("判断方式 %s: 判断中（残り %.1f 秒）"), *S.Mode, RemainingNow));

	return Mode == SwitchJudgment::EMode::E
		? BuildRules(Mode, S.bFrozeWork)
		: BuildRules(Mode, S.bFrozeWork) + TEXT("\nSwitch context: ") + ContextJson;
}

void UNPCAutonomyComponent::ResolveSwitchJudgment(const FString& JudgmentJson, bool bReplyHasAction)
{
	FNPCSwitchJudgmentState& S = SwitchJudgmentState;
	if (!S.bPending)
	{
		return;
	}
	if (!IsSwitchJudgmentBoundToCurrentStep())
	{
		AbandonSwitchJudgment(TEXT("context_changed")); // Usually the step simply ended before the reply arrived.
		return;
	}
	const double Latency = FPlatformTime::Seconds() - S.StartedRealTime;
	SwitchJudgmentExpectedLatency = FMath::Clamp(FMath::Lerp(SwitchJudgmentExpectedLatency, static_cast<float>(Latency), 0.5f), 0.5f, 15.0f);
	// Local scoring (D, E and the fallback) uses the work that is really left now, not the estimate shown to the model.
	const float ActualRemaining = ActionQueueComponent->GetWorkSecondsRemaining(
		CurrentActivityID.Equals(TEXT("water_flower"), ESearchCase::IgnoreCase));
	const TOptional<float> FinishBonus = StepSwitchScoring::FinishBonus(ActualRemaining, GetDeferralNeutralSeconds());
	if (!FinishBonus.IsSet())
	{
		AbandonSwitchJudgment(TEXT("work_already_done"));
		return;
	}
	const float ExpectedRemaining = S.Remaining;
	const float Bonus = FinishBonus.GetValue();
	S.Remaining = ActualRemaining;
	S.OldScore = ComputePlanConcern(ActivePlan, -1.0, &S.OldBreakdown, &Bonus);
	S.bLocalFinishFirst = S.OldScore > S.CustomerScore;

	SwitchJudgment::EMode Mode = SwitchJudgment::EMode::Demo;
	SwitchJudgment::ParseMode(S.Mode, Mode);
	float RequestWeight = PlanBaseConcernMedium;
	FString Errors;
	S.bFinishFirst = S.bLocalFinishFirst;
	S.Source = TEXT("local_fixed_weight");
	if (!bReplyHasAction && JudgmentJson.IsEmpty())
	{
		// Small talk: there is no request to switch to, so a missing judgment is not a model failure.
		S.Source = TEXT("no_request");
	}
	else if (SwitchJudgment::ModelDecides(Mode))
	{
		const StepSwitchReply::FResult Reply = StepSwitchReply::Validate(SwitchJudgment::ToValidatorJson(JudgmentJson), 2);
		S.Urgency = Reply.Urgency;
		S.Reason = Reply.Reason;
		S.Source = Reply.bValid ? TEXT("model_decision") : TEXT("local_fallback");
		if (Reply.bValid) { S.bFinishFirst = StepSwitchReply::IsExactly(Reply.Decision, TEXT("finish_step_then_yield")); }
		Errors = FString::Join(Reply.Errors, TEXT(","));
	}
	else if (Mode == SwitchJudgment::EMode::D)
	{
		const SwitchJudgment::FWeightResult Reply = SwitchJudgment::ValidateWeight(JudgmentJson);
		S.Urgency = Reply.Urgency;
		S.Reason = Reply.Reason;
		S.Source = Reply.bValid ? TEXT("model_weight") : TEXT("local_fallback");
		if (Reply.bValid)
		{
			RequestWeight = Reply.Weight;
			S.CustomerScore = SwitchJudgment::CustomerScore(RequestWeight, bResumeTaskPlansAfterService ? PlanTaskStepBonus : 0.0f);
			S.bFinishFirst = S.OldScore > S.CustomerScore;
		}
		Errors = FString::Join(Reply.Errors, TEXT(","));
	}

	S.bPending = false;
	S.ResolvedFrame = GFrameCounter;
	ReleaseSwitchJudgmentFreeze();

	TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("mode"), S.Mode);
	Payload->SetStringField(TEXT("source"), S.Source);
	Payload->SetStringField(TEXT("raw_judgment"), JudgmentJson);
	Payload->SetStringField(TEXT("validation_errors"), Errors);
	Payload->SetStringField(TEXT("customer_urgency"), S.Urgency);
	Payload->SetStringField(TEXT("reason"), S.Reason);
	Payload->SetNumberField(TEXT("request_weight"), RequestWeight);
	Payload->SetNumberField(TEXT("remaining_seconds"), S.Remaining);
	Payload->SetNumberField(TEXT("remaining_seconds_expected"), ExpectedRemaining);
	Payload->SetNumberField(TEXT("old_score"), S.OldScore);
	Payload->SetNumberField(TEXT("customer_score"), S.CustomerScore);
	Payload->SetBoolField(TEXT("local_finish_first"), S.bLocalFinishFirst);
	Payload->SetBoolField(TEXT("finish_first"), S.bFinishFirst);
	Payload->SetNumberField(TEXT("latency_seconds"), Latency);
	RecordResearchEvent(TEXT("switch_judgment_resolved"), Payload);
	UE_LOG(LogTemp, Log, TEXT("[SwitchJudgment] resolved. Mode=%s Source=%s Urgency=%s Weight=%.0f Remaining=%.2fs Old=%.1f Customer=%.1f -> %s Latency=%.2fs Errors=%s Reason=%s"),
		*S.Mode, *S.Source, *S.Urgency, RequestWeight, S.Remaining, S.OldScore, S.CustomerScore,
		S.bFinishFirst ? TEXT("finish step first") : TEXT("customer now"), Latency, *Errors, *S.Reason);
}

bool UNPCAutonomyComponent::TryUseSwitchJudgment(const FString& RequestKind, bool& bOutFinishFirst, float& OutRemaining)
{
	const FNPCSwitchJudgmentState& S = SwitchJudgmentState;
	// Valid only while the reply that carried it is being handled (same frame, same step).
	if (S.bPending || S.ResolvedFrame == 0 || S.ResolvedFrame != GFrameCounter || !IsSwitchJudgmentBoundToCurrentStep())
	{
		return false;
	}
	bOutFinishFirst = S.bFinishFirst;
	OutRemaining = S.Remaining;

	TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("mode"), S.Mode);
	Payload->SetStringField(TEXT("source"), S.Source);
	Payload->SetStringField(TEXT("action_type"), RequestKind);
	Payload->SetBoolField(TEXT("finish_first"), S.bFinishFirst);
	RecordResearchEvent(TEXT("switch_judgment_applied"), Payload);
	if (S.Source == TEXT("no_request")) { return true; } // Nothing was requested, so there is no judgment 1 to show.
	SetResearchModeNote(FString::Printf(TEXT("判断1（方式 %s%s）: %s（残り %.1f 秒）%s"),
		*S.Mode,
		S.Source == TEXT("local_fallback") ? TEXT("・代替判断") : TEXT(""),
		S.bFinishFirst ? TEXT("このステップを終えてから対応") : TEXT("今すぐ切り替え"),
		S.Remaining,
		*S.Reason));
	return true;
}

void UNPCAutonomyComponent::AbandonSwitchJudgment(const FString& Reason)
{
	if (SwitchJudgmentState.bPending)
	{
		TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
		Payload->SetStringField(TEXT("mode"), SwitchJudgmentState.Mode);
		Payload->SetStringField(TEXT("reason"), Reason);
		RecordResearchEvent(TEXT("switch_judgment_abandoned"), Payload);
		UE_LOG(LogTemp, Warning, TEXT("[SwitchJudgment] abandoned. Mode=%s Reason=%s"), *SwitchJudgmentState.Mode, *Reason);
	}
	ReleaseSwitchJudgmentFreeze();
	SwitchJudgmentState = FNPCSwitchJudgmentState();
}

void UNPCAutonomyComponent::ReleaseSwitchJudgmentFreeze()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(SwitchJudgmentTimeoutHandle);
	}
	if (SwitchJudgmentState.bFrozeWork)
	{
		SwitchJudgmentState.bFrozeWork = false;
		if (ActionQueueComponent)
		{
			ActionQueueComponent->SetWorkPausedForExperiment(
				false, SwitchJudgmentState.ActivityID.Equals(TEXT("water_flower"), ESearchCase::IgnoreCase));
		}
	}
}

void UNPCAutonomyComponent::HandleSwitchJudgmentTimeout()
{
	// The step moves on; if the reply still arrives, the demo rule (local score at reply time) applies.
	AbandonSwitchJudgment(TEXT("freeze_timeout"));
}
