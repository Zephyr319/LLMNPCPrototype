// Copyright Epic Games, Inc. All Rights Reserved.

#include "CafePlanPanelWidget.h"

#include "NPCAutonomyComponent.h"
#include "Misc/ScopeExit.h"
#include "Styling/CoreStyle.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	constexpr float PanelPadding = 18.0f;

	// Presentation only: keep the frozen experiment's original goals in snapshots, prompts and logs.
	FString GoalForDisplay(const FString& Goal)
	{
		if (Goal == TEXT("给 Plant_03 浇水")) { return TEXT("Plant_03 に水をやる"); }
		if (Goal == TEXT("完成手头的备品检查")) { return TEXT("作業中の備品確認を終える"); }
		if (Goal == TEXT("按顾客要求整理吧台")) { return TEXT("お客様の依頼でカウンターを整理する"); }
		if (Goal == TEXT("整理吧台")) { return TEXT("カウンターを整理する"); }
		return Goal;
	}
}

TSharedRef<SWidget> UCafePlanPanelWidget::RebuildWidget()
{
	ContentBox = SNew(SVerticalBox);
	Rows.Reset();

	return SNew(SBox)
		.WidthOverride(PanelWidth)
		.MinDesiredHeight(720.0f)
		.Visibility(EVisibility::SelfHitTestInvisible)
		[
			SNew(SBorder)
				.Padding(PanelPadding)
				.BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
				.BorderBackgroundColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.72f))
				.Visibility(EVisibility::SelfHitTestInvisible)
				[
					ContentBox.ToSharedRef()
				]
		];
}

void UCafePlanPanelWidget::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	Rows.Reset();
	ContentBox.Reset();
}

void UCafePlanPanelWidget::SetRow(
	int32 RowIndex,
	const FString& Text,
	const FLinearColor& Color,
	int32 FontSize,
	float TopPadding)
{
	if (!ContentBox.IsValid())
	{
		return;
	}

	while (Rows.Num() <= RowIndex)
	{
		FPanelRow& NewRow = Rows.AddDefaulted_GetRef();
		ContentBox->AddSlot()
			.AutoHeight()
			[
				SAssignNew(NewRow.Box, SBox)
					.Visibility(EVisibility::Collapsed)
					[
						// A fixed wrap width lays the text out correctly on its first frame; AutoWrapText needs the
						// previous frame's geometry, which a new row does not have.
						SAssignNew(NewRow.Text, STextBlock)
							.AutoWrapText(false)
							.WrapTextAt(UCafePlanPanelWidget::PanelWidth - 2.0f * PanelPadding)
					]
			];
	}

	FPanelRow& Row = Rows[RowIndex];
	if (!Row.Box.IsValid() || !Row.Text.IsValid())
	{
		return;
	}
	if (Row.LastTopPadding != TopPadding)
	{
		Row.Box->SetPadding(FMargin(0.0f, TopPadding, 0.0f, 2.0f));
		Row.LastTopPadding = TopPadding;
	}
	if (Row.LastFontSize != FontSize)
	{
		Row.Text->SetFont(FCoreStyle::GetDefaultFontStyle("Regular", FontSize));
		Row.LastFontSize = FontSize;
	}
	if (!Row.LastText.Equals(Text, ESearchCase::CaseSensitive))
	{
		Row.Text->SetText(FText::FromString(Text));
		Row.LastText = Text;
	}
	Row.Text->SetColorAndOpacity(FSlateColor(Color));
	Row.Box->SetVisibility(EVisibility::HitTestInvisible);
}

void UCafePlanPanelWidget::RefreshContent()
{
	if (!ContentBox.IsValid())
	{
		return;
	}

	int32 UsedRows = 0;
	auto AddLine = [this, &UsedRows](const FString& Text, const FLinearColor& Color, int32 FontSize = 15, float TopPadding = 2.0f)
	{
		SetRow(UsedRows, Text, Color, FontSize, TopPadding);
		++UsedRows;
	};
	// Hide rows that this refresh did not use (runs on every return path below).
	ON_SCOPE_EXIT
	{
		for (int32 RowIndex = UsedRows; RowIndex < Rows.Num(); ++RowIndex)
		{
			if (Rows[RowIndex].Box.IsValid())
			{
				Rows[RowIndex].Box->SetVisibility(EVisibility::Collapsed);
			}
		}
	};

	const FLinearColor White(0.92f, 0.92f, 0.92f, 1.0f);
	const FLinearColor Dim(0.55f, 0.55f, 0.55f, 1.0f);
	const FLinearColor Green(0.4f, 0.9f, 0.5f, 1.0f);
	const FLinearColor Orange(1.0f, 0.7f, 0.2f, 1.0f);
	const FLinearColor Yellow(1.0f, 0.92f, 0.35f, 1.0f);
	const FLinearColor Cyan(0.45f, 0.85f, 1.0f, 1.0f);

	const UNPCAutonomyComponent* Autonomy = UNPCAutonomyComponent::GetPrimaryAutonomyComponent();
	if (!Autonomy)
	{
		AddLine(TEXT("計画一覧 [P：閉じる]"), Cyan, 20);
		AddLine(TEXT("NPC の自律行動コンポーネントが見つかりません。"), Orange);
		return;
	}

	FNPCPlanPanelData Data;
	Autonomy->GetPlanPanelData(Data);

	AddLine(FString::Printf(TEXT("計画一覧 [P：閉じる]　条件: %s"), *Data.Condition), Cyan, 20);

	FString StatusText = TEXT("計画なし");
	FLinearColor StatusColor = Dim;
	if (Data.Status == ENPCAutonomyPlanStatus::Active)
	{
		StatusText = TEXT("実行中");
		StatusColor = Green;
	}
	else if (Data.Status == ENPCAutonomyPlanStatus::Suspended)
	{
		StatusText = Data.bWaitingForRelease ? TEXT("保留中（再開許可待ち）") : TEXT("保留中");
		StatusColor = Orange;
	}
	AddLine(FString::Printf(TEXT("計画状態: %s"), *StatusText), StatusColor, 18, 8.0f);
	AddLine(
		FString::Printf(
			TEXT("接客状態: %s　行動: %s%s"),
			*Data.ServiceState,
			Data.CurrentActivity.IsEmpty() ? TEXT("待機中") : *Data.CurrentActivity,
			Data.bDecisionPending ? TEXT("    (LLM 思考中)") : TEXT("")),
		White);
	if (Data.OrderWaitSilenceSeconds > 0.0)
	{
		AddLine(FString::Printf(TEXT("注文待ちの無言時間: %.0f 秒"), Data.OrderWaitSilenceSeconds), White);
	}

	if (Data.Status != ENPCAutonomyPlanStatus::None)
	{
		AddLine(FString::Printf(TEXT("目標: %s"), *GoalForDisplay(Data.Goal)), White, 15, 8.0f);
		AddLine(FString::Printf(TEXT("きっかけ: %s　コミットメント: %s"), *Data.Trigger, *Data.Commitment), Dim);
		for (int32 Index = 0; Index < Data.Steps.Num(); ++Index)
		{
			const bool bDone = Index < Data.CurrentStepIndex;
			const bool bCurrent = Index == Data.CurrentStepIndex;
			const TCHAR* Mark = bDone ? TEXT("[x]") : (bCurrent ? TEXT("[>]") : TEXT("[ ]"));
			AddLine(
				FString::Printf(TEXT("  %s %d. %s"), Mark, Index + 1, *Data.Steps[Index]),
				bDone ? Dim : (bCurrent ? Yellow : White));
		}
		if (Data.bHasPlanConcern)
		{
			AddLine(
				FString::Printf(
					TEXT("計画スコア: %.0f（保持基準 %.0f）  %s"),
					Data.PlanConcern,
					Data.PlanKeepThreshold,
					*Data.PlanConcernBreakdown),
				Data.PlanConcern >= Data.PlanKeepThreshold ? Green : Orange);
		}
	}
	if (!Data.LastFailureReason.IsEmpty())
	{
		AddLine(FString::Printf(TEXT("直近のステップ失敗: %s"), *Data.LastFailureReason), Orange);
	}

	if (!Data.ExperimentScenarioId.IsEmpty())
	{
		AddLine(
			FString::Printf(
				TEXT("実験: %s　シード: %d　固定: %s　注入計画: %d%s"),
				*Data.ExperimentScenarioId,
				Data.ExperimentSeed,
				Data.bExperimentFrozen ? TEXT("はい") : TEXT("いいえ"),
				Data.ExperimentInjectedPlanCount,
				Data.bExperimentExecuted ? TEXT("    （実行済み）") : TEXT("")),
			Orange,
			15,
			12.0f);
	}
	AddLine(
		FString::Printf(
			TEXT("保留計画プール    %d / %d"),
			Data.SuspendedPlans.Num(),
			Data.MaxSuspendedPlans),
		Cyan,
		18,
		12.0f);
	if (Data.SuspendedPlans.IsEmpty())
	{
		AddLine(TEXT("  （保留計画なし）"), Dim);
	}
	for (const FNPCSuspendedPlanPanelData& Plan : Data.SuspendedPlans)
	{
		const FString GateName = Plan.Gate == ENPCPlanGate::Invalid ? TEXT("無効")
			: Plan.Gate == ENPCPlanGate::Blocked ? TEXT("実行不可")
			: Plan.Gate == ENPCPlanGate::StepsBroken ? TEXT("手順無効")
			: TEXT("再開可能");
		const FLinearColor PlanColor = Plan.Gate == ENPCPlanGate::Ready
			? Green
			: Plan.Gate == ENPCPlanGate::Invalid ? Orange : Yellow;
		const FString OutcomeName = Plan.LastOutcome == ENPCPlanOutcome::Resume ? TEXT("再開")
			: Plan.LastOutcome == ENPCPlanOutcome::Abandon ? TEXT("中止")
			: Plan.LastOutcome == ENPCPlanOutcome::Replan ? TEXT("再計画")
			: TEXT("保留");
		AddLine(
			FString::Printf(
				TEXT("  %s#%d  %s  [%s]  %.0f  → %s%s"),
				Plan.bInjectedByExperiment ? TEXT("[実験] ") : TEXT(""),
				Plan.PlanID,
				*GoalForDisplay(Plan.Goal),
				*GateName,
				Plan.ConcernScore,
				*OutcomeName,
				Plan.bReleased ? TEXT("  [再開許可済み]") : TEXT("")),
			PlanColor);
		FString RetryText;
		if (Plan.ResumeFailureCount > 0)
		{
			RetryText = Plan.RetrySecondsRemaining > 0.0f
				? FString::Printf(
					TEXT("    再開失敗 %d 回、%.0f 秒後に再試行"),
					Plan.ResumeFailureCount,
					Plan.RetrySecondsRemaining)
				: FString::Printf(TEXT("    再開失敗 %d 回"), Plan.ResumeFailureCount);
		}
		AddLine(
			FString::Printf(
				TEXT("      現在: %s　中断: %s　判定: %s　再開 %d 回%s"),
				Plan.CurrentStep.IsEmpty() ? TEXT("-") : *Plan.CurrentStep,
				*Plan.InterruptionReason,
				*Plan.GateReason,
				Plan.ResumeCount,
				*RetryText),
			Dim,
			13);
	}

	AddLine(
		FString::Printf(TEXT("懸案　プレッシャー %.0f / 発動基準 %.0f"), Data.Pressure, Data.TriggerPressure),
		Cyan,
		18,
		12.0f);
	const int32 ConcernCount = FMath::Min(Data.Concerns.Num(), 5);
	if (ConcernCount == 0)
	{
		AddLine(TEXT("  （懸案なし）"), Dim);
	}
	for (int32 Index = 0; Index < ConcernCount; ++Index)
	{
		const FNPCConcern& Concern = Data.Concerns[Index];
		AddLine(
			FString::Printf(
				TEXT("  %s/%s  %.0f%s  %s"),
				*Concern.Kind,
				*Concern.Id,
				Concern.Score,
				Concern.bUnfinished ? TEXT(" [未完了]") : TEXT(""),
				*Concern.Detail),
			Concern.bUnfinished ? Yellow : White);
	}

	AddLine(TEXT("最近のイベント"), Cyan, 18, 12.0f);
	if (Data.History.Num() == 0)
	{
		AddLine(TEXT("  （まだありません）"), Dim);
	}
	const int32 FirstHistory = FMath::Max(Data.History.Num() - 8, 0);
	for (int32 Index = Data.History.Num() - 1; Index >= FirstHistory; --Index)
	{
		AddLine(TEXT("  ") + Data.History[Index], Index == Data.History.Num() - 1 ? White : Dim, 13);
	}
}
