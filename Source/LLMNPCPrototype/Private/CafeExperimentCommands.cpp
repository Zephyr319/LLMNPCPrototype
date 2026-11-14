// Copyright Epic Games, Inc. All Rights Reserved.

// Console commands for repeatable interruption trials. They only mark trials, switch the experiment
// condition and inject player text through the normal dialogue path; they hold no state of their own.

#include "CoreMinimal.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "NPCAutonomyComponent.h"
#include "NPCDialogueUIControllerComponent.h"
#include "NPCResearchLoggerComponent.h"
#include "UObject/UObjectIterator.h"

namespace
{
	void PrintExperimentLine(const FString& Line)
	{
		UE_LOG(LogTemp, Warning, TEXT("[Experiment] %s"), *Line);
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(-1, 8.0f, FColor::Orange, Line);
		}
	}

	bool ParseExperimentCondition(const FString& Text, ENPCExperimentCondition& OutCondition)
	{
		const FString Lower = Text.TrimStartAndEnd().ToLower();
		if (Lower == TEXT("baseline"))
		{
			OutCondition = ENPCExperimentCondition::Baseline;
			return true;
		}
		if (Lower == TEXT("full"))
		{
			OutCondition = ENPCExperimentCondition::Full;
			return true;
		}
		if (Lower == TEXT("custom"))
		{
			OutCondition = ENPCExperimentCondition::Custom;
			return true;
		}
		return false;
	}

	// Plan-pool experiment output: one prefix for every line, printed only when a command runs (never per tick).
	void PrintPlanPoolLines(const TArray<FString>& Lines, const TCHAR* Prefix = TEXT("PlanPoolExperiment"))
	{
		for (const FString& Line : Lines)
		{
			UE_LOG(LogTemp, Warning, TEXT("[%s] %s"), Prefix, *Line);
		}
		if (GEngine && !Lines.IsEmpty())
		{
			GEngine->AddOnScreenDebugMessage(-1, 10.0f, FColor::Cyan, FString::Printf(TEXT("[%s] %s"), Prefix, *Lines[0]));
		}
	}

	UNPCAutonomyComponent* FindAutonomyForPlanPool()
	{
		UNPCAutonomyComponent* Autonomy = UNPCAutonomyComponent::GetPrimaryAutonomyComponent();
		if (!Autonomy)
		{
			PrintPlanPoolLines({ TEXT("autonomy component not found (start PIE first)") });
		}
		return Autonomy;
	}

	UNPCDialogueUIControllerComponent* FindDialogueController(UWorld* World)
	{
		for (TObjectIterator<UNPCDialogueUIControllerComponent> It; It; ++It)
		{
			UNPCDialogueUIControllerComponent* Controller = *It;
			if (Controller && Controller->GetWorld() == World && !Controller->IsTemplate())
			{
				return Controller;
			}
		}
		return nullptr;
	}
}

static FAutoConsoleCommandWithWorldAndArgs GCafeConditionCommand(
	TEXT("Cafe.Condition"),
	TEXT("Cafe.Condition <baseline|full|custom> : switch the experiment condition (no argument prints the current switches)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UNPCAutonomyComponent* Autonomy = UNPCAutonomyComponent::GetPrimaryAutonomyComponent();
		if (!Autonomy)
		{
			PrintExperimentLine(TEXT("autonomy component not found (start PIE first)"));
			return;
		}
		if (Args.Num() >= 1)
		{
			ENPCExperimentCondition Condition = ENPCExperimentCondition::Custom;
			if (!ParseExperimentCondition(Args[0], Condition))
			{
				PrintExperimentLine(TEXT("usage: Cafe.Condition <baseline|full|custom>"));
				return;
			}
			Autonomy->ApplyExperimentCondition(Condition);
		}
		PrintExperimentLine(Autonomy->DescribeExperimentSwitchesJson());
	}));

static FAutoConsoleCommandWithWorldAndArgs GCafeTrialBeginCommand(
	TEXT("Cafe.Trial.Begin"),
	TEXT("Cafe.Trial.Begin <TrialID> [baseline|full|custom] : mark the start of a trial; later log events carry this id."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UNPCAutonomyComponent* Autonomy = UNPCAutonomyComponent::GetPrimaryAutonomyComponent();
		UNPCResearchLoggerComponent* Logger = UNPCResearchLoggerComponent::GetActiveLogger();
		if (!Autonomy || !Logger || Args.Num() < 1)
		{
			PrintExperimentLine(TEXT("usage: Cafe.Trial.Begin <TrialID> [baseline|full|custom] (PIE must be running)"));
			return;
		}
		ENPCExperimentCondition Condition = Autonomy->ExperimentCondition;
		if (Args.Num() >= 2 && !ParseExperimentCondition(Args[1], Condition))
		{
			PrintExperimentLine(TEXT("unknown condition; use baseline, full or custom"));
			return;
		}
		Autonomy->ExperimentCondition = Condition;
		Logger->BeginTrial(Args[0], Autonomy->GetExperimentConditionName());
		// Applied after the trial id is set so the switch values are logged inside the trial.
		Autonomy->ApplyExperimentCondition(Condition);
		PrintExperimentLine(FString::Printf(TEXT("trial %s started, condition=%s"), *Args[0], *Autonomy->GetExperimentConditionName()));
	}));

static FAutoConsoleCommandWithWorldAndArgs GCafeTrialEndCommand(
	TEXT("Cafe.Trial.End"),
	TEXT("Cafe.Trial.End [note] : mark the end of the current trial."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UNPCResearchLoggerComponent* Logger = UNPCResearchLoggerComponent::GetActiveLogger();
		if (!Logger || Logger->TrialID.IsEmpty())
		{
			PrintExperimentLine(TEXT("no trial is running"));
			return;
		}
		const FString EndedTrial = Logger->TrialID;
		Logger->EndTrial(FString::Join(Args, TEXT(" ")));
		PrintExperimentLine(FString::Printf(TEXT("trial %s ended"), *EndedTrial));
	}));

static FAutoConsoleCommandWithWorldAndArgs GCafeSayCommand(
	TEXT("Cafe.Say"),
	TEXT("Cafe.Say <text> : send a player utterance through the same path as the dialogue Send button."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		const FString Text = FString::Join(Args, TEXT(" ")).TrimStartAndEnd();
		UNPCDialogueUIControllerComponent* Controller = FindDialogueController(World);
		if (Text.IsEmpty() || !Controller)
		{
			PrintExperimentLine(TEXT("usage: Cafe.Say <text> (PIE must be running and the dialogue UI initialised)"));
			return;
		}
		PrintExperimentLine(FString::Printf(TEXT("say: %s"), *Text));
		Controller->SubmitPlayerMessage(Text);
	}));

// --- Plan-pool experiment scenarios (research only). The commands hold no state: they find the autonomy
// component and call its experiment interface, which reuses the production gates, scores and resolver. ---

static FAutoConsoleCommandWithWorldAndArgs GCafePlanPoolScenarioListCommand(
	TEXT("Cafe.PlanPool.Scenario.List"),
	TEXT("Cafe.PlanPool.Scenario.List : list the built-in plan-pool experiment scenarios."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (UNPCAutonomyComponent* Autonomy = FindAutonomyForPlanPool())
		{
			TArray<FString> Lines;
			Autonomy->ListPlanPoolExperimentScenarios(Lines);
			PrintPlanPoolLines(Lines);
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GCafePlanPoolScenarioLoadCommand(
	TEXT("Cafe.PlanPool.Scenario.Load"),
	TEXT("Cafe.PlanPool.Scenario.Load <scenario_id> [seed] : inject a fixed suspended-plan pool and freeze autonomous resumption and planning."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UNPCAutonomyComponent* Autonomy = FindAutonomyForPlanPool();
		if (!Autonomy)
		{
			return;
		}
		if (Args.Num() < 1)
		{
			PrintPlanPoolLines({ TEXT("usage: Cafe.PlanPool.Scenario.Load <scenario_id> [seed]") });
			return;
		}
		int32 Seed = 0;
		bool bSeedGiven = false;
		if (Args.Num() >= 2)
		{
			if (!Args[1].IsNumeric())
			{
				PrintPlanPoolLines({ FString::Printf(TEXT("seed must be an integer, got '%s'"), *Args[1]) });
				return;
			}
			Seed = FCString::Atoi(*Args[1]);
			bSeedGiven = true;
		}
		TArray<FString> Lines;
		Autonomy->LoadPlanPoolExperimentScenario(Args[0], Seed, bSeedGiven, Lines);
		PrintPlanPoolLines(Lines);
	}));

static FAutoConsoleCommandWithWorldAndArgs GCafePlanPoolScenarioShowCommand(
	TEXT("Cafe.PlanPool.Scenario.Show"),
	TEXT("Cafe.PlanPool.Scenario.Show : print the loaded scenario with current gates, scores and the local recommendation (read-only)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (UNPCAutonomyComponent* Autonomy = FindAutonomyForPlanPool())
		{
			TArray<FString> Lines;
			Autonomy->ShowPlanPoolExperiment(Lines);
			PrintPlanPoolLines(Lines);
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GCafePlanPoolScenarioResolveCommand(
	TEXT("Cafe.PlanPool.Scenario.Resolve"),
	TEXT("Cafe.PlanPool.Scenario.Resolve <local|llm|hybrid> [dryrun|execute] : resolve the injected pool. Only local is implemented."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UNPCAutonomyComponent* Autonomy = FindAutonomyForPlanPool();
		if (!Autonomy)
		{
			return;
		}
		const FString Method = Args.Num() >= 1 ? Args[0].TrimStartAndEnd().ToLower() : FString();
		const FString Mode = Args.Num() >= 2 ? Args[1].TrimStartAndEnd().ToLower() : FString(TEXT("dryrun"));
		if (Method == TEXT("llm") || Method == TEXT("hybrid"))
		{
			// Reserved for the next stage; never fall back to the local resolver silently.
			PrintPlanPoolLines({ FString::Printf(TEXT("Not implemented: Resolve %s (only 'local' is available in this stage)"), *Method) });
			return;
		}
		if (Method != TEXT("local") || (Mode != TEXT("dryrun") && Mode != TEXT("execute")))
		{
			PrintPlanPoolLines({ TEXT("usage: Cafe.PlanPool.Scenario.Resolve local [dryrun|execute]   (llm, hybrid: not implemented)") });
			return;
		}
		TArray<FString> Lines;
		Autonomy->ResolvePlanPoolExperimentLocal(Mode == TEXT("execute"), Lines);
		PrintPlanPoolLines(Lines);
	}));

static FAutoConsoleCommandWithWorldAndArgs GCafePlanPoolFailNextResumeStartCommand(
	TEXT("Cafe.PlanPool.Validation.FailNextResumeStart"),
	TEXT("Cafe.PlanPool.Validation.FailNextResumeStart : research validation. With scenario resume_failure_single loaded, makes the next resume start fail once (forced_validation_resume_start_failure)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (UNPCAutonomyComponent* Autonomy = FindAutonomyForPlanPool())
		{
			TArray<FString> Lines;
			Autonomy->ArmValidationFailNextResumeStart(Lines);
			PrintPlanPoolLines(Lines, TEXT("PlanPoolValidation"));
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GCafePlanPoolInterruptFixtureCommand(
	TEXT("Cafe.PlanPool.Validation.InterruptFixture"),
	TEXT("Cafe.PlanPool.Validation.InterruptFixture <leisure|preference|task> : build a temporary medium plan and interrupt it through the production SuspendOrDiscardPlan path."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UNPCAutonomyComponent* Autonomy = FindAutonomyForPlanPool();
		if (!Autonomy)
		{
			return;
		}
		if (Args.Num() < 1)
		{
			PrintPlanPoolLines({ TEXT("usage: Cafe.PlanPool.Validation.InterruptFixture <leisure|preference|task>") }, TEXT("PlanPoolValidation"));
			return;
		}
		TArray<FString> Lines;
		Autonomy->RunValidationInterruptFixture(Args[0], Lines);
		PrintPlanPoolLines(Lines, TEXT("PlanPoolValidation"));
	}));

static FAutoConsoleCommandWithWorldAndArgs GCafePlanPoolValidationResetCommand(
	TEXT("Cafe.PlanPool.Validation.Reset"),
	TEXT("Cafe.PlanPool.Validation.Reset : remove only validation-created plans, clear validation flags and unfreeze. Refused if the pool holds other plans."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (UNPCAutonomyComponent* Autonomy = FindAutonomyForPlanPool())
		{
			TArray<FString> Lines;
			Autonomy->ResetPlanPoolValidation(Lines);
			PrintPlanPoolLines(Lines, TEXT("PlanPoolValidation"));
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GCafePlanPoolValidationRunAllCommand(
	TEXT("Cafe.PlanPool.Validation.RunAll"),
	TEXT("Cafe.PlanPool.Validation.RunAll : automated validation of forced resume failure (incl. 5 s cooldown) and the leisure/preference/task interrupt fixtures. Waits for an idle NPC; prints a PASS/FAIL summary to the log."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (UNPCAutonomyComponent* Autonomy = FindAutonomyForPlanPool())
		{
			TArray<FString> Lines;
			Autonomy->StartPlanPoolValidationAuto(Lines);
			PrintPlanPoolLines(Lines, TEXT("PlanPoolValidation"));
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GCafePlanPoolValidationAbortAutoCommand(
	TEXT("Cafe.PlanPool.Validation.AbortAuto"),
	TEXT("Cafe.PlanPool.Validation.AbortAuto : stop the automated validation run and clean up scenario / validation state."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (UNPCAutonomyComponent* Autonomy = FindAutonomyForPlanPool())
		{
			Autonomy->AbortPlanPoolValidationAuto(TEXT("user_command"));
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GCafePlanPoolScenarioResetCommand(
	TEXT("Cafe.PlanPool.Scenario.Reset"),
	TEXT("Cafe.PlanPool.Scenario.Reset : remove only the injected plans, restore what the injector changed and unfreeze."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (UNPCAutonomyComponent* Autonomy = FindAutonomyForPlanPool())
		{
			TArray<FString> Lines;
			Autonomy->ResetPlanPoolExperiment(Lines);
			PrintPlanPoolLines(Lines);
		}
	}));
