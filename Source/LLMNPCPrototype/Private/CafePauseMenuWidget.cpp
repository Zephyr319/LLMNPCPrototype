#include "CafePauseMenuWidget.h"

#include "CafePanelSubsystem.h"
#include "Engine/World.h"
#include "InputCoreTypes.h"
#include "Kismet/KismetSystemLibrary.h"
#include "NPCAutonomyComponent.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "CafePauseMenu"

void UCafePauseMenuWidget::SetMenuOpen(bool bOpen)
{
	bMenuOpen = bOpen;
	Confirm = EConfirm::None;
}

TSharedRef<SWidget> UCafePauseMenuWidget::RebuildWidget()
{
	SetIsFocusable(true);
	return SNew(SOverlay).Visibility(EVisibility::SelfHitTestInvisible)
		+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(20.0f)
		[
			SNew(SButton)
			.IsFocusable(false)
			.Visibility_Lambda([this]() { return bMenuOpen ? EVisibility::Collapsed : EVisibility::Visible; })
			.ContentPadding(FMargin(18.0f, 10.0f))
			.OnClicked_UObject(this, &UCafePauseMenuWidget::Pause)
			[
				SNew(STextBlock).Text(LOCTEXT("Pause", "一時停止 / F10"))
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 18))
			]
		]
		+ SOverlay::Slot()
		[
			SNew(SBorder)
			.Visibility_Lambda([this]() { return bMenuOpen ? EVisibility::Visible : EVisibility::Collapsed; })
			.BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
			.BorderBackgroundColor(FLinearColor(0.025f, 0.02f, 0.035f, 0.88f))
			.HAlign(HAlign_Center).VAlign(VAlign_Center)
			[
				SNew(SBox).WidthOverride(420.0f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 16)
					[
						SNew(STextBlock).Justification(ETextJustify::Center)
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 30))
						.Text_Lambda([this]() { return Confirm == EConfirm::Restart ? LOCTEXT("RestartTitle", "最初からやり直しますか？")
							: Confirm == EConfirm::Quit ? LOCTEXT("QuitTitle", "ゲームを終了しますか？")
							: LOCTEXT("Paused", "一時停止中"); })
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 24)
					[
						SNew(STextBlock).Justification(ETextJustify::Center).WrapTextAt(420.0f)
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 16))
						.Text_Lambda([this]() { return Confirm == EConfirm::Restart
							? LOCTEXT("RestartHelp", "今回のプレイ状況をリセットします。\n保存済みの長期記憶は保持されます。")
							: Confirm == EConfirm::Quit
							? LOCTEXT("QuitHelp", "アプリケーションを終了します。\nブラウザで遊んでいる場合は接続が切れます。")
							: LOCTEXT("PauseHelp", "準備ができたら再開してください。\nF10 または下のボタンでゲームに戻れます。"); })
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 5)
					[
						SNew(SButton).HAlign(HAlign_Center).ContentPadding(FMargin(20, 14))
						.OnClicked_UObject(this, &UCafePauseMenuWidget::Resume)
						[
							SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 20))
							.Text_Lambda([this]() { return Confirm != EConfirm::None ? LOCTEXT("Back", "戻る") : LOCTEXT("Resume", "ゲームを再開"); })
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 5)
					[
						// D-014 demo comparison switch (same as F9 / console Cafe.ResearchMode).
						SNew(SButton).HAlign(HAlign_Center).ContentPadding(FMargin(20, 14))
						.Visibility_Lambda([this]() { return Confirm == EConfirm::None ? EVisibility::Visible : EVisibility::Collapsed; })
						.OnClicked_UObject(this, &UCafePauseMenuWidget::ToggleResearchMode)
						[
							SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 20))
							.Text_Lambda([]() { return UNPCAutonomyComponent::IsResearchModeEnabled()
								? LOCTEXT("ResearchOnToOff", "研究モード: ON → OFF に切替 (F9)")
								: LOCTEXT("ResearchOffToOn", "研究モード: OFF → ON に切替 (F9)"); })
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 5)
					[
						SNew(SButton).HAlign(HAlign_Center).ContentPadding(FMargin(20, 14))
						.Visibility_Lambda([this]() { return Confirm == EConfirm::Quit ? EVisibility::Collapsed : EVisibility::Visible; })
						.OnClicked_UObject(this, &UCafePauseMenuWidget::Restart)
						[
							SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 20))
							.Text_Lambda([this]() { return Confirm == EConfirm::Restart ? LOCTEXT("ConfirmRestart", "やり直す") : LOCTEXT("Restart", "最初からやり直す"); })
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 5)
					[
						SNew(SButton).HAlign(HAlign_Center).ContentPadding(FMargin(20, 14))
						.Visibility_Lambda([this]() { return Confirm == EConfirm::Restart ? EVisibility::Collapsed : EVisibility::Visible; })
						.OnClicked_UObject(this, &UCafePauseMenuWidget::Quit)
						[
							SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 20))
							.Text_Lambda([this]() { return Confirm == EConfirm::Quit ? LOCTEXT("ConfirmQuit", "終了する") : LOCTEXT("Quit", "ゲームを終了"); })
						]
					]
				]
			]
		];
}

FReply UCafePauseMenuWidget::Pause()
{
	if (UWorld* World = GetWorld())
	{
		World->GetSubsystem<UCafePanelSubsystem>()->TogglePauseMenu();
	}
	return FReply::Handled();
}

FReply UCafePauseMenuWidget::Resume()
{
	if (Confirm != EConfirm::None)
	{
		Confirm = EConfirm::None;
		return FReply::Handled();
	}
	if (UWorld* World = GetWorld())
	{
		World->GetSubsystem<UCafePanelSubsystem>()->ResumeGame();
	}
	return FReply::Handled();
}

FReply UCafePauseMenuWidget::ToggleResearchMode()
{
	UNPCAutonomyComponent::SetResearchModeEnabled(!UNPCAutonomyComponent::IsResearchModeEnabled());
	return FReply::Handled();
}

FReply UCafePauseMenuWidget::Restart()
{
	if (Confirm != EConfirm::Restart)
	{
		Confirm = EConfirm::Restart;
		return FReply::Handled();
	}
	if (UWorld* World = GetWorld())
	{
		World->GetSubsystem<UCafePanelSubsystem>()->RestartGame();
	}
	return FReply::Handled();
}

FReply UCafePauseMenuWidget::Quit()
{
	if (Confirm != EConfirm::Quit)
	{
		Confirm = EConfirm::Quit;
		return FReply::Handled();
	}
	UE_LOG(LogTemp, Log, TEXT("[CafeMenu] Quit requested from pause menu."));
	// Ends PIE in the editor; closes the packaged game (and its Pixel Streaming session).
	UKismetSystemLibrary::QuitGame(this, GetOwningPlayer(), EQuitPreference::Quit, false);
	return FReply::Handled();
}

FReply UCafePauseMenuWidget::NativeOnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
	if (bMenuOpen && Event.GetKey() == EKeys::F10)
	{
		return Event.IsRepeat() ? FReply::Handled() : Resume();
	}
	return Super::NativeOnPreviewKeyDown(Geometry, Event);
}

#undef LOCTEXT_NAMESPACE
