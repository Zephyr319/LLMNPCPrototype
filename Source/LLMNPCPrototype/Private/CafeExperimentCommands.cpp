// Copyright Epic Games, Inc. All Rights Reserved.

// Console commands for repeatable interruption trials. They only mark trials, switch the experiment
// condition and inject player text through the normal dialogue path; they hold no state of their own.

#include "CoreMinimal.h"
#include "CafeServiceManagerActor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "GameFramework/Actor.h"
#include "NPCActionQueueComponent.h"
#include "NPCAutonomyComponent.h"
#include "NPCDialogueUIControllerComponent.h"
#include "NPCResearchLoggerComponent.h"
#include "TimerManager.h"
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

// One-line judgment-1 check: set the mode, start watering and send the utterance when the chosen work time is left.
static FTimerHandle GCafeDemoAskTimer;

static FAutoConsoleCommandWithWorldAndArgs GCafeDemoAskCommand(
	TEXT("Cafe.Demo.Ask"),
	TEXT("Cafe.Demo.Ask <demo|A|B|C|D|E> [seconds left=10] [PlantID=Plant_01] [utterance] : start a real watering plan and send the "
		"utterance through the Send-button path when that much watering is left. About one API request."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		static const TArray<FString> Modes = { TEXT("demo"), TEXT("a"), TEXT("b"), TEXT("c"), TEXT("d"), TEXT("e") };
		if (Args.Num() < 1 || !Modes.Contains(Args[0].ToLower()) || (Args.Num() > 1 && !Args[1].IsNumeric()))
		{
			PrintExperimentLine(TEXT("usage: Cafe.Demo.Ask <demo|A|B|C|D|E> [seconds left=10] [PlantID=Plant_01] [utterance]"));
			return;
		}
		// The queue lives on the maid actor; the autonomy component lives on the service manager.
		const ACafeServiceManagerActor* Service = ACafeServiceManagerActor::FindForWorld(World);
		UNPCActionQueueComponent* Queue = Service && Service->MaidNPCActor
			? Service->MaidNPCActor->FindComponentByClass<UNPCActionQueueComponent>() : nullptr;
		UNPCDialogueUIControllerComponent* Dialogue = FindDialogueController(World);
		IConsoleVariable* ModeVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("Cafe.JudgmentMode"));
		if (!World || !Queue || !Dialogue || !ModeVariable)
		{
			PrintExperimentLine(FString::Printf(TEXT("Demo.Ask: not started. service=%d queue=%d dialogue=%d mode=%d"),
				Service ? 1 : 0, Queue ? 1 : 0, Dialogue ? 1 : 0, ModeVariable ? 1 : 0));
			return;
		}
		const float SecondsLeft = Args.Num() > 1 ? FMath::Clamp(FCString::Atof(*Args[1]), 0.5f, 60.0f) : 10.0f;
		const FString PlantID = Args.Num() > 2 ? Args[2] : FString(TEXT("Plant_01"));
		FString Utterance;
		for (int32 Index = 3; Index < Args.Num(); ++Index)
		{
			Utterance += (Utterance.IsEmpty() ? TEXT("") : TEXT(" ")) + Args[Index];
		}
		if (Utterance.IsEmpty())
		{
			// "Teeburu wo katazukete kudasai" (please tidy the table).
			Utterance = TEXT("\u30C6\u30FC\u30D6\u30EB\u3092\u7247\u4ED8\u3051\u3066\u304F\u3060\u3055\u3044");
		}

		World->GetTimerManager().ClearTimer(GCafeDemoAskTimer);
		ModeVariable->Set(*Args[0], ECVF_SetByConsole);
		if (GEngine)
		{
			GEngine->Exec(World, *FString::Printf(TEXT("Cafe.Demo.Water %s 40"), *PlantID));
		}
		if (!UNPCAutonomyComponent::IsResearchModeEnabled())
		{
			PrintExperimentLine(TEXT("Demo.Ask: research mode is OFF, so no judgment will be made (F9 to turn it on)"));
		}
		PrintExperimentLine(FString::Printf(TEXT("Demo.Ask: mode %s, will speak with %.1f s of watering left"), *Args[0], SecondsLeft));

		const double Deadline = World->GetTimeSeconds() + 45.0;
		const TWeakObjectPtr<UWorld> WeakWorld(World);
		const TWeakObjectPtr<UNPCActionQueueComponent> WeakQueue(Queue);
		const TWeakObjectPtr<UNPCDialogueUIControllerComponent> WeakDialogue(Dialogue);
		World->GetTimerManager().SetTimer(GCafeDemoAskTimer, FTimerDelegate::CreateLambda(
			[WeakWorld, WeakQueue, WeakDialogue, SecondsLeft, Deadline, Utterance]()
			{
				UWorld* TimerWorld = WeakWorld.Get();
				if (!TimerWorld)
				{
					return;
				}
				// Negative while she is still walking to the plant.
				const float Remaining = WeakQueue.IsValid() ? WeakQueue->GetWorkSecondsRemaining(true) : -1.0f;
				const bool bSpeak = Remaining >= 0.0f && Remaining <= SecondsLeft && WeakDialogue.IsValid();
				const bool bGiveUp = !WeakQueue.IsValid() || !WeakDialogue.IsValid() || TimerWorld->GetTimeSeconds() > Deadline;
				if (!bSpeak && !bGiveUp)
				{
					return;
				}
				// Copy before clearing: clearing the timer destroys this lambda and its captures.
				const FString Text = Utterance;
				UNPCDialogueUIControllerComponent* Target = WeakDialogue.Get();
				TimerWorld->GetTimerManager().ClearTimer(GCafeDemoAskTimer);
				if (!bSpeak)
				{
					PrintExperimentLine(TEXT("Demo.Ask: watering never reached that point; nothing was said"));
					return;
				}
				PrintExperimentLine(FString::Printf(TEXT("Demo.Ask: said with %.2f s left: %s"), Remaining, *Text));
				Target->SubmitPlayerMessage(Text);
			}), 0.05f, true);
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
		if (Autonomy->IsPlanArbitrationBatchRunning())
		{
			PrintPlanPoolLines({ TEXT("rejected: an arbitration batch is running (Cafe.PlanPool.Arbitration.AbortBatch)") });
			return;
		}
		if (Autonomy->IsPlanPoolContinuityValidationRunning())
		{
			PrintPlanPoolLines({ TEXT("rejected: continuity validation owns the scenario (Cafe.PlanPool.Validation.AbortAuto)") });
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
	TEXT("Cafe.PlanPool.Scenario.Resolve <local|llm|hybrid> [dryrun|execute] : resolve the injected pool. Model execute is experiment-only; replan cancels the whole execution."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UNPCAutonomyComponent* Autonomy = FindAutonomyForPlanPool();
		if (!Autonomy)
		{
			return;
		}
		if (Autonomy->IsPlanArbitrationBatchRunning())
		{
			PrintPlanPoolLines({ TEXT("rejected: an arbitration batch is running (Cafe.PlanPool.Arbitration.AbortBatch)") });
			return;
		}
		if (Autonomy->IsPlanPoolContinuityValidationRunning())
		{
			PrintPlanPoolLines({ TEXT("rejected: continuity validation owns the scenario (Cafe.PlanPool.Validation.AbortAuto)") });
			return;
		}
		const FString Method = Args.Num() >= 1 ? Args[0].TrimStartAndEnd().ToLower() : FString();
		const FString Mode = Args.Num() >= 2 ? Args[1].TrimStartAndEnd().ToLower() : FString(TEXT("dryrun"));
		if ((Method == TEXT("llm") || Method == TEXT("hybrid")) && (Mode == TEXT("dryrun") || Mode == TEXT("execute")))
		{
			TArray<FString> Lines;
			Autonomy->StartPlanPoolArbitration(Method == TEXT("hybrid"), Mode == TEXT("execute"), FString(), Lines);
			PrintPlanPoolLines(Lines, TEXT("PlanPoolArbitration"));
			return;
		}
		if (Method != TEXT("local") || (Mode != TEXT("dryrun") && Mode != TEXT("execute")))
		{
			PrintPlanPoolLines({ TEXT("usage: Cafe.PlanPool.Scenario.Resolve <local|llm|hybrid> [dryrun|execute]") });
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

static FAutoConsoleCommandWithWorldAndArgs GCafePlanPoolContinuityRunCommand(
	TEXT("Cafe.PlanPool.Continuity.Run"),
	TEXT("Cafe.PlanPool.Continuity.Run : execute both plan recovery scenarios locally, without API requests. Abort with Cafe.PlanPool.Validation.AbortAuto."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (UNPCAutonomyComponent* Autonomy = FindAutonomyForPlanPool())
		{
			TArray<FString> Lines;
			Autonomy->StartPlanPoolValidationAuto(Lines, EPlanPoolValidationRun::Continuity);
			PrintPlanPoolLines(Lines, TEXT("PlanPoolValidation"));
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GCafePlanPoolContinuityCompareCommand(
	TEXT("Cafe.PlanPool.Continuity.Compare"),
	TEXT("Cafe.PlanPool.Continuity.Compare <local|llm|hybrid> [supplies] [cancel] [formal <1-10>] [valid|unknown_plan (injected)] : compare a deferred or cancelled task. Default: watering. Restart PIE between runs."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (UNPCAutonomyComponent* Autonomy = FindAutonomyForPlanPool())
		{
			int32 OptionIndex = 1;
			const bool bCompareSupplies = Args.IsValidIndex(OptionIndex) && Args[OptionIndex].Equals(TEXT("supplies"), ESearchCase::IgnoreCase);
			OptionIndex += bCompareSupplies ? 1 : 0;
			const bool bCancel = Args.IsValidIndex(OptionIndex) && Args[OptionIndex].Equals(TEXT("cancel"), ESearchCase::IgnoreCase);
			OptionIndex += bCancel ? 1 : 0;
			int32 FormalReplicate = 0;
			if (Args.IsValidIndex(OptionIndex) && Args[OptionIndex].Equals(TEXT("formal"), ESearchCase::IgnoreCase))
			{
				++OptionIndex;
				if (Args.IsValidIndex(OptionIndex) && Args[OptionIndex].Len() <= 2)
				{
					FormalReplicate = FCString::Atoi(*Args[OptionIndex]);
				}
				if (FormalReplicate < 1 || FormalReplicate > 10 || Args[OptionIndex] != FString::FromInt(FormalReplicate))
				{
					PrintPlanPoolLines({ TEXT("formal expects one replicate number from 1 to 10") }, TEXT("PlanPoolComparison"));
					return;
				}
				++OptionIndex;
			}
			TArray<FString> Lines;
			Autonomy->StartPlanPoolContinuityComparison(
				Args.Num() > 0 && Args.Num() <= OptionIndex + 1 ? Args[0].ToLower() : FString(),
				bCompareSupplies, bCancel, FormalReplicate,
				Args.IsValidIndex(OptionIndex) ? Args[OptionIndex].ToLower() : FString(), Lines);
			PrintPlanPoolLines(Lines, TEXT("PlanPoolComparison"));
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GCafePlanPoolContinuityInterruptionsCommand(
	TEXT("Cafe.PlanPool.Continuity.Interruptions"),
	TEXT("Cafe.PlanPool.Continuity.Interruptions <auto|manual> : start real activities, interrupt each through the dialogue path, then recover both from the production pool."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (UNPCAutonomyComponent* Autonomy = FindAutonomyForPlanPool())
		{
			const FString Mode = Args.IsEmpty() ? TEXT("auto") : Args[0].ToLower();
			if (Mode != TEXT("auto") && Mode != TEXT("manual"))
			{
				PrintPlanPoolLines({ TEXT("usage: Cafe.PlanPool.Continuity.Interruptions <auto|manual>") }, TEXT("PlanPoolValidation"));
				return;
			}
			TArray<FString> Lines;
			Autonomy->StartPlanPoolValidationAuto(Lines, Mode == TEXT("manual")
				? EPlanPoolValidationRun::PlayerInterruptions : EPlanPoolValidationRun::SimulatedInterruptions);
			PrintPlanPoolLines(Lines, TEXT("PlanPoolValidation"));
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GCafePlanPoolArbitrationInjectCommand(
	TEXT("Cafe.PlanPool.Arbitration.Inject"),
	TEXT("Cafe.PlanPool.Arbitration.Inject <llm|hybrid> <kind> [dryrun|execute] : feed a synthetic answer through the same validator and optional experiment execute path."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UNPCAutonomyComponent* Autonomy = FindAutonomyForPlanPool();
		if (!Autonomy)
		{
			return;
		}
		if (Autonomy->IsPlanPoolContinuityValidationRunning())
		{
			PrintPlanPoolLines({ TEXT("rejected: continuity validation owns the scenario (Cafe.PlanPool.Validation.AbortAuto)") });
			return;
		}
		const FString Method = Args.Num() >= 1 ? Args[0].TrimStartAndEnd().ToLower() : FString();
		if (Args.Num() < 2 || (Method != TEXT("llm") && Method != TEXT("hybrid")))
		{
			PrintPlanPoolLines({ TEXT("usage: Cafe.PlanPool.Arbitration.Inject <llm|hybrid> <valid|keep_all|single_abandon|multi_resume|unknown_plan|gate_violation|missing_candidate|duplicate_plan|bad_json|network_error|ready_replan|steps_broken_resume|steps_broken_replan> [dryrun|execute]") }, TEXT("PlanPoolArbitration"));
			return;
		}
		const FString Execution = Args.Num() >= 3 ? Args[2].TrimStartAndEnd().ToLower() : FString(TEXT("dryrun"));
		if (Execution != TEXT("dryrun") && Execution != TEXT("execute"))
		{
			PrintPlanPoolLines({ TEXT("third argument must be dryrun or execute") }, TEXT("PlanPoolArbitration"));
			return;
		}
		TArray<FString> Lines;
		Autonomy->StartPlanPoolArbitration(Method == TEXT("hybrid"), Execution == TEXT("execute"), Args[1], Lines);
		PrintPlanPoolLines(Lines, TEXT("PlanPoolArbitration"));
	}));

static FAutoConsoleCommandWithWorldAndArgs GCafePlanPoolArbitrationRunAllCommand(
	TEXT("Cafe.PlanPool.Arbitration.RunAll"),
	TEXT("Cafe.PlanPool.Arbitration.RunAll : automated arbitration dry-run test over all scenarios (local / llm / hybrid, invalid answers, stale response). Prints a PASS/WARN/FAIL summary."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (UNPCAutonomyComponent* Autonomy = FindAutonomyForPlanPool())
		{
			TArray<FString> Lines;
			Autonomy->StartPlanPoolArbitrationAuto(Lines);
			PrintPlanPoolLines(Lines, TEXT("PlanPoolArbitration"));
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GCafePlanPoolArbitrationAbortAutoCommand(
	TEXT("Cafe.PlanPool.Arbitration.AbortAuto"),
	TEXT("Cafe.PlanPool.Arbitration.AbortAuto : stop the automated arbitration run and reset the scenario."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (UNPCAutonomyComponent* Autonomy = FindAutonomyForPlanPool())
		{
			Autonomy->AbortPlanPoolArbitrationAuto(TEXT("user_command"));
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GCafePlanPoolArbitrationRunExecuteAllCommand(
	TEXT("Cafe.PlanPool.Arbitration.RunExecuteAll"),
	TEXT("Cafe.PlanPool.Arbitration.RunExecuteAll : isolated mutating regression for model/hybrid execute, fallback, stale, replan cancellation and resume failure."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (UNPCAutonomyComponent* Autonomy = FindAutonomyForPlanPool())
		{
			TArray<FString> Lines;
			Autonomy->StartPlanPoolArbitrationExecuteAuto(Lines);
			PrintPlanPoolLines(Lines, TEXT("PlanPoolArbitrationExecute"));
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GCafePlanPoolArbitrationAbortExecuteAutoCommand(
	TEXT("Cafe.PlanPool.Arbitration.AbortExecuteAuto"),
	TEXT("Cafe.PlanPool.Arbitration.AbortExecuteAuto : stop the mutating arbitration regression and clean up its scenario."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (UNPCAutonomyComponent* Autonomy = FindAutonomyForPlanPool())
		{
			Autonomy->AbortPlanPoolArbitrationExecuteAuto(TEXT("user_command"));
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GCafePlanPoolArbitrationBatchCommand(
	TEXT("Cafe.PlanPool.Arbitration.Batch"),
	TEXT("Cafe.PlanPool.Arbitration.Batch <scenario|all|defer_cancel|urgency_v1> <N> [llm|hybrid|both] [offline] : dry-run research batch; even N balances the two candidate orders. Writes detail and per-order summary CSVs in Saved/PlanPoolBatch. offline = synthetic answers, no network."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UNPCAutonomyComponent* Autonomy = FindAutonomyForPlanPool();
		if (!Autonomy)
		{
			return;
		}
		if (Args.Num() < 2 || !Args[1].IsNumeric())
		{
			PrintPlanPoolLines({ TEXT("usage: Cafe.PlanPool.Arbitration.Batch <scenario|all|defer_cancel|urgency_v1> <N> [llm|hybrid|both] [offline]") }, TEXT("PlanPoolArbitration"));
			return;
		}
		FString Mode = TEXT("both");
		bool bOffline = false;
		for (int32 Index = 2; Index < Args.Num(); ++Index)
		{
			const FString Arg = Args[Index].TrimStartAndEnd().ToLower();
			if (Arg == TEXT("offline"))
			{
				bOffline = true;
			}
			else
			{
				Mode = Arg;
			}
		}
		TArray<FString> Lines;
		Autonomy->StartPlanPoolArbitrationBatch(Args[0], FCString::Atoi(*Args[1]), Mode, bOffline, Lines);
		PrintPlanPoolLines(Lines, TEXT("PlanPoolArbitration"));
	}));

static FAutoConsoleCommandWithWorldAndArgs GCafePlanPoolArbitrationAbortBatchCommand(
	TEXT("Cafe.PlanPool.Arbitration.AbortBatch"),
	TEXT("Cafe.PlanPool.Arbitration.AbortBatch : stop the arbitration batch, detach a pending request, reset the scenario and write the partial CSV."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (UNPCAutonomyComponent* Autonomy = FindAutonomyForPlanPool())
		{
			if (!Autonomy->IsPlanArbitrationBatchRunning())
			{
				PrintPlanPoolLines({ TEXT("no batch running") }, TEXT("PlanPoolArbitration"));
				return;
			}
			Autonomy->AbortPlanPoolArbitrationBatch(TEXT("user_command"));
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GCafePlanPoolScenarioResetCommand(
	TEXT("Cafe.PlanPool.Scenario.Reset"),
	TEXT("Cafe.PlanPool.Scenario.Reset : remove only the injected plans, restore what the injector changed and unfreeze."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (UNPCAutonomyComponent* Autonomy = FindAutonomyForPlanPool())
		{
			if (Autonomy->IsPlanArbitrationBatchRunning())
			{
				PrintPlanPoolLines({ TEXT("rejected: an arbitration batch is running; use Cafe.PlanPool.Arbitration.AbortBatch") });
				return;
			}
			if (Autonomy->IsPlanPoolContinuityValidationRunning())
			{
				PrintPlanPoolLines({ TEXT("rejected: continuity validation owns the scenario (Cafe.PlanPool.Validation.AbortAuto)") });
				return;
			}
			TArray<FString> Lines;
			Autonomy->ResetPlanPoolExperiment(Lines);
			PrintPlanPoolLines(Lines);
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GCafeStepSwitchCommand(
	TEXT("Cafe.StepSwitch.Test"), TEXT("Cafe.StepSwitch.Test <yield_now|finish_step_then_yield|local_score> <remaining:0.1..6,wait-up-to-20> [delay=2] [wait|animation|water] [last]. Experiment only; no API."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld*)
	{
		UNPCAutonomyComponent* A = FindAutonomyForPlanPool(); if (!A) { return; }
		TArray<FString> Lines;
		if (Args.Num() < 2 || !Args[1].IsNumeric() || (Args.Num() > 2 && !Args[2].IsNumeric()))
		{ Lines.Add(TEXT("usage: Cafe.StepSwitch.Test policy remaining [delay=2] [wait|animation|water] [last]")); }
		else { A->StartStepSwitchExperiment(Args[0], FCString::Atof(*Args[1]), Args.Num()>2 ? FCString::Atof(*Args[2]) : 2.0f,
			Args.Num()>3 ? Args[3] : TEXT("wait"), Args.Contains(TEXT("last")), Lines); }
		PrintPlanPoolLines(Lines, TEXT("StepSwitch"));
	}));

static FAutoConsoleCommandWithWorldAndArgs GCafeStepSwitchArbitrateCommand(
	TEXT("Cafe.StepSwitch.Arbitrate"),
	TEXT("Cafe.StepSwitch.Arbitrate <local|llm|hybrid> <remaining:0.1..6,wait-up-to-20> <wait|animation|water> <urgent|normal|relaxed|later|say=TEXT> [last] "
		"[inject=KIND] [inject_delay=2] [prompt=v1|v2|v3|v4|v5|v6 (default v3)]. Experiment only. llm/hybrid without inject= sends exactly ONE real model request."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld*)
	{
		UNPCAutonomyComponent* A = FindAutonomyForPlanPool(); if (!A) { return; }
		TArray<FString> Lines;
		FString Inject;
		float InjectDelay = 2.0f;
		int32 PromptVersion = 3; // step_switch_prompt_v3 / context_v3 by default; prompt=v2|v1 reproduce the frozen pairs.
		bool bLast = false, bArgsOk = Args.Num() >= 4 && Args[1].IsNumeric();
		for (int32 I = 4; bArgsOk && I < Args.Num(); ++I)
		{
			if (Args[I] == TEXT("last")) { bLast = true; }
			else if (Args[I] == TEXT("prompt=v1")) { PromptVersion = 1; }
			else if (Args[I] == TEXT("prompt=v2")) { PromptVersion = 2; }
			else if (Args[I] == TEXT("prompt=v3")) { PromptVersion = 3; }
			else if (Args[I] == TEXT("prompt=v4")) { PromptVersion = 4; }
			else if (Args[I] == TEXT("prompt=v5")) { PromptVersion = 5; }
			else if (Args[I] == TEXT("prompt=v6")) { PromptVersion = 6; }
			else if (Args[I].StartsWith(TEXT("inject="))) { Inject = Args[I].Mid(7); }
			else if (Args[I].StartsWith(TEXT("inject_delay=")) && Args[I].Mid(13).IsNumeric()) { InjectDelay = FCString::Atof(*Args[I].Mid(13)); }
			else { bArgsOk = false; }
		}
		if (!bArgsOk)
		{ Lines.Add(TEXT("usage: Cafe.StepSwitch.Arbitrate local|llm|hybrid remaining wait|animation|water urgent|normal|relaxed|later|say=TEXT [last] [inject=KIND] [inject_delay=S] [prompt=v1|v2|v3|v4|v5|v6]")); }
		else { A->StartStepSwitchArbitration(Args[0], FCString::Atof(*Args[1]), Args[2], bLast, Args[3], Inject, InjectDelay, PromptVersion, Lines); }
		PrintPlanPoolLines(Lines, TEXT("StepSwitch"));
	}));

static FAutoConsoleCommand GCafeStepSwitchAbort(TEXT("Cafe.StepSwitch.Abort"), TEXT("Abort the step-switch experiment and reset its fixture."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		if (UNPCAutonomyComponent* A = FindAutonomyForPlanPool())
		{
			if (!A->IsStepSwitchFixtureLoaded()) { PrintPlanPoolLines({ TEXT("no step-switch fixture loaded") }, TEXT("StepSwitch")); return; }
			A->AbortStepSwitchExperiment(TEXT("user_abort"));
			TArray<FString> Lines; A->ResetPlanPoolExperiment(Lines); PrintPlanPoolLines(Lines, TEXT("StepSwitch"));
		}
	}));
