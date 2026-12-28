#include "SwitchJudgment.h"
#include "StepSwitchReply.h"
#include "StepSwitchScoring.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSwitchJudgmentTest, "Cafe.SwitchJudgment.Helpers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSwitchJudgmentTest::RunTest(const FString& Parameters)
{
	using namespace SwitchJudgment;
	EMode Mode = EMode::Demo;
	TestTrue(TEXT("a parses as A"), ParseMode(TEXT(" a "), Mode) && Mode == EMode::A);
	TestTrue(TEXT("E parses"), ParseMode(TEXT("E"), Mode) && Mode == EMode::E);
	TestTrue(TEXT("demo parses"), ParseMode(TEXT("demo"), Mode) && Mode == EMode::Demo);
	TestFalse(TEXT("F rejected"), ParseMode(TEXT("F"), Mode));
	TestFalse(TEXT("empty rejected"), ParseMode(TEXT(""), Mode));

	const FWeightResult Good = ValidateWeight(TEXT("{\"customer_urgency\":\"urgent\",\"reason\":\"r\",\"request_weight\":70}"));
	TestTrue(TEXT("Valid weight"), Good.bValid && Good.Weight == 70.0f && Good.Urgency == TEXT("urgent"));
	TestFalse(TEXT("String weight not coerced"), ValidateWeight(TEXT("{\"customer_urgency\":\"urgent\",\"reason\":\"r\",\"request_weight\":\"70\"}")).bValid);
	TestFalse(TEXT("Too large"), ValidateWeight(TEXT("{\"customer_urgency\":\"urgent\",\"reason\":\"r\",\"request_weight\":86}")).bValid);
	TestFalse(TEXT("Negative"), ValidateWeight(TEXT("{\"customer_urgency\":\"urgent\",\"reason\":\"r\",\"request_weight\":-1}")).bValid);
	TestFalse(TEXT("Missing weight"), ValidateWeight(TEXT("{\"customer_urgency\":\"urgent\",\"reason\":\"r\"}")).bValid);
	TestFalse(TEXT("Unknown urgency"), ValidateWeight(TEXT("{\"customer_urgency\":\"Urgent\",\"reason\":\"r\",\"request_weight\":70}")).bValid);
	TestFalse(TEXT("Empty content"), ValidateWeight(FString()).bValid);

	const FString Choice = ToValidatorJson(TEXT("{\"customer_urgency\":\"normal\",\"reason\":\"r\",\"switch_choice\":\"finish_current_step_first\"}"));
	const StepSwitchReply::FResult ChoiceResult = StepSwitchReply::Validate(Choice, 2);
	TestTrue(TEXT("switch_choice is validated"), ChoiceResult.bValid && ChoiceResult.Decision == TEXT("finish_step_then_yield"));
	TestFalse(TEXT("decision without switch_choice is not accepted"), StepSwitchReply::Validate(ToValidatorJson(
		TEXT("{\"customer_urgency\":\"normal\",\"reason\":\"r\",\"decision\":\"go_to_customer_now\"}")), 2).bValid);
	TestEqual(TEXT("Frozen step keeps its remaining time"), RemainingAtReply(8.0f, 5.0f, true), 8.0f);
	TestEqual(TEXT("Running step loses the reply time"), RemainingAtReply(8.0f, 5.0f, false), 3.0f);
	TestEqual(TEXT("Never negative"), RemainingAtReply(3.0f, 5.0f, false), 0.0f);

	TestTrue(TEXT("Tidy request (ja)"), IsDirectTidyRequest(TEXT("テーブルを片付けてください")));
	TestTrue(TEXT("Tidy request (zh)"), IsDirectTidyRequest(TEXT("打扫一下桌子")));
	TestFalse(TEXT("Tidy refusal"), IsDirectTidyRequest(TEXT("テーブルは片付けなくていいです")));
	TestFalse(TEXT("Tidy thanks"), IsDirectTidyRequest(TEXT("片付けてくれてありがとう")));
	TestFalse(TEXT("Small talk"), IsDirectTidyRequest(TEXT("いい天気ですね")));

	// Medium-commitment plan (45) with task bonus (15), zero point 6 s: how the weight moves the switching point.
	auto FinishFirst = [](float Seconds, float Weight)
	{
		return FMath::Clamp(60.0f + StepSwitchScoring::FinishBonus(Seconds, 6.0f).GetValue(), 0.0f, 100.0f) > CustomerScore(Weight, 15.0f);
	};
	TestTrue(TEXT("Weight 45 behaves like the fixed weight below 6 s"), FinishFirst(5.0f, 45.0f));
	TestFalse(TEXT("Weight 45 behaves like the fixed weight above 6 s"), FinishFirst(7.0f, 45.0f));
	TestFalse(TEXT("Urgent request cuts a 3 s step"), FinishFirst(3.0f, 70.0f));
	TestTrue(TEXT("Relaxed request waits for a 20 s step"), FinishFirst(20.0f, 20.0f));
	return true;
}
#endif
