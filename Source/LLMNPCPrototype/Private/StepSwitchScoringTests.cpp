#include "StepSwitchScoring.h"
#include "StepSwitchReply.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStepSwitchScoringTest, "Cafe.StepSwitch.Scoring",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FStepSwitchScoringTest::RunTest(const FString& Parameters)
{
	using namespace StepSwitchScoring;
	TestEqual(TEXT("Zero remaining gets maximum convenience"), FinishBonus(0).GetValue(), 40.0f);
	TestEqual(TEXT("One second"), FinishBonus(1).GetValue(), 20.0f);
	TestEqual(TEXT("Three seconds is neutral"), FinishBonus(3).GetValue(), 0.0f);
	TestTrue(TEXT("Six seconds penalizes finishing"), FMath::IsNearlyEqual(FinishBonus(6).GetValue(), -13.333333f, 0.0001f));
	TestFalse(TEXT("Unknown is not zero"), FinishBonus(-1).IsSet());
	TestFalse(TEXT("NaN rejected"), FinishBonus(std::numeric_limits<float>::quiet_NaN()).IsSet());
	TestFalse(TEXT("Infinity rejected"), FinishBonus(std::numeric_limits<float>::infinity()).IsSet());
	TestTrue(TEXT("Large valid time is bounded"), FMath::IsNearlyEqual(FinishBonus(std::numeric_limits<float>::max()).GetValue(), -40.0f));
	float Previous = 40.0f;
	for (int32 I = 1; I <= 1000; ++I)
	{
		const float Value = FinishBonus(I * 0.01f).GetValue();
		if (!TestTrue(TEXT("Convenience strictly decreases with remaining time"), Value < Previous)) { return false; }
		Previous = Value;
	}
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStepSwitchReplyTest, "Cafe.StepSwitch.ReplyValidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FStepSwitchReplyTest::RunTest(const FString& Parameters)
{
	using namespace StepSwitchReply;
	const FResult Yield = Validate(TEXT("{\"customer_urgency\":\"urgent\",\"decision\":\"yield_now\",\"reason\":\"r\"}"));
	TestTrue(TEXT("Valid yield"), Yield.bValid && Yield.Decision == TEXT("yield_now") && Yield.Urgency == TEXT("urgent"));
	const FResult Finish = Validate(TEXT("{\"customer_urgency\":\"relaxed\",\"decision\":\"finish_step_then_yield\",\"reason\":\"r\",\"extra\":1}"));
	TestTrue(TEXT("Valid finish; extra fields ignored"), Finish.bValid && Finish.Decision == TEXT("finish_step_then_yield"));
	TestFalse(TEXT("Missing reason"), Validate(TEXT("{\"customer_urgency\":\"normal\",\"decision\":\"yield_now\"}")).bValid);
	TestFalse(TEXT("Null urgency"), Validate(TEXT("{\"customer_urgency\":null,\"decision\":\"yield_now\",\"reason\":\"r\"}")).bValid);
	TestFalse(TEXT("Numeric urgency is not coerced"), Validate(TEXT("{\"customer_urgency\":1,\"decision\":\"yield_now\",\"reason\":\"r\"}")).bValid);
	TestFalse(TEXT("Empty reason"), Validate(TEXT("{\"customer_urgency\":\"normal\",\"decision\":\"yield_now\",\"reason\":\"  \"}")).bValid);
	TestFalse(TEXT("Case-sensitive enum"), Validate(TEXT("{\"customer_urgency\":\"normal\",\"decision\":\"Yield_Now\",\"reason\":\"r\"}")).bValid);
	TestFalse(TEXT("Case-sensitive urgency"), Validate(TEXT("{\"customer_urgency\":\"Urgent\",\"decision\":\"yield_now\",\"reason\":\"r\"}")).bValid);
	const FResult Whole = Validate(TEXT("{\"customer_urgency\":\"normal\",\"decision\":\"finish_whole_plan\",\"reason\":\"r\"}"));
	TestTrue(TEXT("Invalid decision keeps raw text and valid urgency"), !Whole.bValid && Whole.RawDecision == TEXT("finish_whole_plan")
		&& Whole.Decision.IsEmpty() && Whole.Urgency == TEXT("normal"));
	TestFalse(TEXT("Bad JSON"), Validate(TEXT("{\"decision\": ")).bValid);
	TestFalse(TEXT("Array root"), Validate(TEXT("[1]")).bValid);
	// step_switch_prompt_v2 labels map to the unchanged internal decisions.
	const FResult V2Go = Validate(TEXT("{\"customer_urgency\":\"urgent\",\"reason\":\"r\",\"decision\":\"go_to_customer_now\"}"), 2);
	TestTrue(TEXT("v2 go_to_customer_now -> yield_now"), V2Go.bValid && V2Go.Decision == TEXT("yield_now") && V2Go.RawDecision == TEXT("go_to_customer_now"));
	const FResult V2Finish = Validate(TEXT("{\"customer_urgency\":\"relaxed\",\"reason\":\"r\",\"decision\":\"finish_current_step_first\"}"), 2);
	TestTrue(TEXT("v2 finish_current_step_first -> finish_step_then_yield"), V2Finish.bValid && V2Finish.Decision == TEXT("finish_step_then_yield"));
	const FResult V1UnderV2 = Validate(TEXT("{\"customer_urgency\":\"normal\",\"reason\":\"r\",\"decision\":\"yield_now\"}"), 2);
	TestTrue(TEXT("v1 label is invalid under v2"), !V1UnderV2.bValid && V1UnderV2.RawDecision == TEXT("yield_now") && V1UnderV2.Decision.IsEmpty());
	TestFalse(TEXT("v2 label is invalid under v1"), Validate(TEXT("{\"customer_urgency\":\"normal\",\"reason\":\"r\",\"decision\":\"go_to_customer_now\"}"), 1).bValid);
	TestFalse(TEXT("v2 case-sensitive"), Validate(TEXT("{\"customer_urgency\":\"normal\",\"reason\":\"r\",\"decision\":\"Go_To_Customer_Now\"}"), 2).bValid);
	// v3 reuses the v2 option ids.
	const FResult V3Finish = Validate(TEXT("{\"customer_urgency\":\"normal\",\"reason\":\"r\",\"decision\":\"finish_current_step_first\"}"), 3);
	TestTrue(TEXT("v3 accepts v2 ids"), V3Finish.bValid && V3Finish.Decision == TEXT("finish_step_then_yield"));
	TestFalse(TEXT("v1 label is invalid under v3"), Validate(TEXT("{\"customer_urgency\":\"normal\",\"reason\":\"r\",\"decision\":\"yield_now\"}"), 3).bValid);
	TestFalse(TEXT("v2 missing reason"), Validate(TEXT("{\"customer_urgency\":\"normal\",\"decision\":\"go_to_customer_now\"}"), 2).bValid);
	return true;
}
#endif
