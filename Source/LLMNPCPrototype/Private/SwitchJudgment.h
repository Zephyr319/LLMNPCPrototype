#pragma once

// D-015: who decides "when to switch" in normal play. Pure helpers only (no world access), so they can be unit tested.
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace SwitchJudgment
{
	// A = LLM decides from the dialogue only; B = + raw work state; C = + raw state + local score;
	// D = LLM only weighs the request, local code decides; E = no LLM, fixed weight, local code decides.
	// Demo = the behaviour used for the midterm demo (local score measured when the reply arrives, nothing frozen).
	enum class EMode : uint8 { Demo, A, B, C, D, E };

	inline bool ParseMode(const FString& Text, EMode& Out)
	{
		const FString Value = Text.TrimStartAndEnd().ToUpper();
		if (Value == TEXT("DEMO")) { Out = EMode::Demo; return true; }
		if (Value.Len() != 1 || Value[0] < TEXT('A') || Value[0] > TEXT('E')) { return false; }
		Out = static_cast<EMode>(static_cast<uint8>(EMode::A) + static_cast<uint8>(Value[0] - TEXT('A')));
		return true;
	}

	inline const TCHAR* ModeName(EMode Mode)
	{
		switch (Mode)
		{
		case EMode::A: return TEXT("A");
		case EMode::B: return TEXT("B");
		case EMode::C: return TEXT("C");
		case EMode::D: return TEXT("D");
		case EMode::E: return TEXT("E");
		default: return TEXT("demo");
		}
	}

	inline bool ModelDecides(EMode Mode) { return Mode == EMode::A || Mode == EMode::B || Mode == EMode::C; }
	inline bool ModelSeesState(EMode Mode) { return Mode == EMode::B || Mode == EMode::C; }

	// D: the model's weight replaces the fixed commitment of the customer's request (45 = the fixed value used by E).
	// 85 is the maximum so that weight + task bonus (15) stays within the 0..100 score range.
	constexpr float MaxRequestWeight = 85.0f;

	inline float CustomerScore(float RequestWeight, float TaskBonus)
	{
		return FMath::Clamp(RequestWeight + TaskBonus, 0.0f, 100.0f);
	}

	// While she keeps working during the reply, the model is shown the work left when the reply is expected to arrive.
	inline float RemainingAtReply(float RemainingNow, float ExpectedLatency, bool bFrozen)
	{
		return bFrozen ? RemainingNow : FMath::Max(RemainingNow - FMath::Max(ExpectedLatency, 0.0f), 0.0f);
	}

	// The reply JSON already has a top-level "decision", so the judgment uses "switch_choice". The strict step-switch
	// validator expects "decision"; rename the key without touching its value.
	inline FString ToValidatorJson(const FString& Content)
	{
		TSharedPtr<FJsonObject> Root;
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Content);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid()) { return Content; }
		const TSharedPtr<FJsonValue> Choice = Root->TryGetField(TEXT("switch_choice"));
		Root->RemoveField(TEXT("decision"));
		if (Choice.IsValid()) { Root->SetField(TEXT("decision"), Choice); }
		FString Out;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
		FJsonSerializer::Serialize(Root.ToSharedRef(), Writer);
		return Out;
	}

	// A clear request to tidy or clean (not a refusal, a thank-you or a question about work already done).
	// Safety net only: used when the model accepts such a request but outputs no action.
	inline bool IsDirectTidyRequest(const FString& Message)
	{
		const TCHAR* const Excluded[] = {
			TEXT("片付けなく"), TEXT("片づけなく"), TEXT("掃除しなく"), TEXT("ありがと"), TEXT("てくれた"), TEXT("ている"), TEXT("てる"), TEXT("ていた"),
			TEXT("不用"), TEXT("不要"), TEXT("别"), TEXT("谢谢"), TEXT("了吗"), TEXT("don't"), TEXT("thank") };
		for (const TCHAR* Term : Excluded)
		{
			if (Message.Contains(Term, ESearchCase::IgnoreCase)) { return false; }
		}
		const TCHAR* const Requests[] = {
			TEXT("片付けて"), TEXT("片づけて"), TEXT("かたづけて"), TEXT("掃除して"), TEXT("片付けをお願い"), TEXT("片付けお願い"), TEXT("掃除をお願い"), TEXT("掃除お願い"),
			TEXT("打扫"), TEXT("收拾"), TEXT("清理"), TEXT("整理一下"), TEXT("clean the table"), TEXT("clean up"), TEXT("tidy") };
		for (const TCHAR* Term : Requests)
		{
			if (Message.Contains(Term, ESearchCase::IgnoreCase)) { return true; }
		}
		return false;
	}

	struct FWeightResult
	{
		bool bValid = false;
		float Weight = 0.0f;
		FString Urgency, Reason;
		TArray<FString> Errors;
	};

	// Strict: wrong types, unknown enums and out-of-range weights are rejected, never repaired.
	inline FWeightResult ValidateWeight(const FString& Content)
	{
		FWeightResult Out;
		TSharedPtr<FJsonObject> Root;
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Content);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
		{
			Out.Errors.Add(TEXT("bad_json"));
			return Out;
		}
		auto Find = [&Root, &Out](const TCHAR* Key, EJson Type) -> TSharedPtr<FJsonValue>
		{
			const TSharedPtr<FJsonValue>* Field = Root->Values.Find(Key);
			if (!Field || !Field->IsValid() || (*Field)->Type == EJson::Null)
			{ Out.Errors.Add(FString::Printf(TEXT("missing_field:%s"), Key)); return nullptr; }
			if ((*Field)->Type != Type)
			{ Out.Errors.Add(FString::Printf(TEXT("wrong_type:%s"), Key)); return nullptr; }
			return *Field;
		};
		if (const TSharedPtr<FJsonValue> Urgency = Find(TEXT("customer_urgency"), EJson::String))
		{
			const FString Value = Urgency->AsString();
			if (Value.Equals(TEXT("urgent"), ESearchCase::CaseSensitive) || Value.Equals(TEXT("normal"), ESearchCase::CaseSensitive)
				|| Value.Equals(TEXT("relaxed"), ESearchCase::CaseSensitive)) { Out.Urgency = Value; }
			else { Out.Errors.Add(TEXT("invalid_enum:customer_urgency")); }
		}
		if (const TSharedPtr<FJsonValue> Reason = Find(TEXT("reason"), EJson::String))
		{
			Out.Reason = Reason->AsString().TrimStartAndEnd();
			if (Out.Reason.IsEmpty()) { Out.Errors.Add(TEXT("empty_reason")); }
		}
		if (const TSharedPtr<FJsonValue> Weight = Find(TEXT("request_weight"), EJson::Number))
		{
			const double Value = Weight->AsNumber();
			if (FMath::IsFinite(Value) && Value >= 0.0 && Value <= MaxRequestWeight) { Out.Weight = static_cast<float>(Value); }
			else { Out.Errors.Add(TEXT("out_of_range:request_weight")); }
		}
		Out.bValid = Out.Errors.IsEmpty();
		return Out;
	}
}
