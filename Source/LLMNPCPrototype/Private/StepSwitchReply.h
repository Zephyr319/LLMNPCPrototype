#pragma once

// Strict validator for the step_switch_prompt_v1 reply. Experiment only; no fields are repaired or inferred.
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace StepSwitchReply
{
	struct FResult
	{
		bool bValid = false;
		// Each field is kept only when it has the correct wire type and value; otherwise it stays empty.
		// Decision is always the INTERNAL execution decision (yield_now | finish_step_then_yield).
		FString Urgency, Decision, Reason;
		// Raw decision label as sent (if it was a string), recorded even when invalid. v2 labels differ from Decision.
		FString RawDecision;
		TArray<FString> Errors;
	};

	// FString operator== is case-insensitive in UE; enums must match exactly.
	inline bool IsExactly(const FString& Value, const TCHAR* Expected) { return Value.Equals(Expected, ESearchCase::CaseSensitive); }

	// Model-facing option label for an internal decision. v1 used the internal names directly.
	inline const TCHAR* LabelFor(const FString& InternalDecision, int32 PromptVersion)
	{
		const bool bYield = IsExactly(InternalDecision, TEXT("yield_now"));
		if (PromptVersion == 1) { return bYield ? TEXT("yield_now") : TEXT("finish_step_then_yield"); }
		return bYield ? TEXT("go_to_customer_now") : TEXT("finish_current_step_first");
	}

	// Maps a label of the given prompt version to the internal decision; empty when the label is not in that version.
	inline FString InternalFor(const FString& Label, int32 PromptVersion)
	{
		const TCHAR* Yield = PromptVersion == 1 ? TEXT("yield_now") : TEXT("go_to_customer_now");
		const TCHAR* Finish = PromptVersion == 1 ? TEXT("finish_step_then_yield") : TEXT("finish_current_step_first");
		if (IsExactly(Label, Yield)) { return TEXT("yield_now"); }
		if (IsExactly(Label, Finish)) { return TEXT("finish_step_then_yield"); }
		return FString();
	}

	inline bool IsDecision(const FString& Value, int32 PromptVersion = 1) { return !InternalFor(Value, PromptVersion).IsEmpty(); }

	// PromptVersion 1 accepts only v1 labels; 2 and 3 accept only the v2 ids (a v1 label under v2/v3 is an invalid enum).
	inline FResult Validate(const FString& Content, int32 PromptVersion = 1)
	{
		FResult Out;
		TSharedPtr<FJsonObject> Root;
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Content);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
		{
			Out.Errors.Add(TEXT("bad_json"));
			return Out;
		}
		// UE's TryGetStringField coerces numbers/bools to strings, so check the JSON wire type explicitly.
		auto ReadString = [&Root, &Out](const TCHAR* Key, FString& Value) -> bool
		{
			const TSharedPtr<FJsonValue>* Field = Root->Values.Find(Key);
			if (!Field || !Field->IsValid() || (*Field)->Type == EJson::Null) { Out.Errors.Add(FString::Printf(TEXT("missing_field:%s"), Key)); return false; }
			if ((*Field)->Type != EJson::String) { Out.Errors.Add(FString::Printf(TEXT("wrong_type:%s"), Key)); return false; }
			Value = (*Field)->AsString();
			return true;
		};
		FString Urgency, Decision, Reason;
		if (ReadString(TEXT("customer_urgency"), Urgency))
		{
			if (IsExactly(Urgency, TEXT("urgent")) || IsExactly(Urgency, TEXT("normal")) || IsExactly(Urgency, TEXT("relaxed"))) { Out.Urgency = Urgency; }
			else { Out.Errors.Add(FString::Printf(TEXT("invalid_enum:customer_urgency=%s"), *Urgency.Left(40))); }
		}
		if (ReadString(TEXT("decision"), Decision))
		{
			Out.RawDecision = Decision;
			const FString Internal = InternalFor(Decision, PromptVersion);
			if (!Internal.IsEmpty()) { Out.Decision = Internal; }
			else { Out.Errors.Add(FString::Printf(TEXT("invalid_enum:decision=%s"), *Decision.Left(40))); }
		}
		if (ReadString(TEXT("reason"), Reason))
		{
			Reason.TrimStartAndEndInline();
			if (Reason.IsEmpty()) { Out.Errors.Add(TEXT("empty_reason")); }
			else { Out.Reason = Reason; }
		}
		Out.bValid = Out.Errors.IsEmpty();
		return Out;
	}
}
