// Copyright Epic Games, Inc. All Rights Reserved.

#include "CafePanelSubsystem.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "CafePlanPanelWidget.h"
#include "CafePauseMenuWidget.h"
#include "Components/InputComponent.h"
#include "Components/AudioComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/CommandLine.h"
#include "NPCAutonomyComponent.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "GameFramework/PlayerInput.h"
#include "TimerManager.h"
#include "UObject/UObjectIterator.h"
#include "Stats/Stats.h"

namespace
{
	void ToggleCafePlanPanelFromConsole(UWorld* World)
	{
		if (World)
		{
			if (UCafePanelSubsystem* Panels = World->GetSubsystem<UCafePanelSubsystem>())
			{
				Panels->TogglePlanPanel();
			}
		}
	}

	FAutoConsoleCommandWithWorld CafePanelPlanCommand(
		TEXT("Cafe.Panel.Plan"),
		TEXT("Toggle the plan execution list panel (same as the P key)."),
		FConsoleCommandWithWorldDelegate::CreateStatic(&ToggleCafePlanPanelFromConsole));

	// Pixel Streaming replaces the platform cursor with an image-less one, and the official player hides the
	// browser pointer under pointer lock, so a hardware cursor is never visible in the stream. A software cursor
	// is painted by Slate into the window back buffer, which is what the streamer encodes.
	//   0 = off, 1 = always on, 2 = auto (on when any -PixelStreaming... argument is on the command line; default).
	TAutoConsoleVariable<int32> CVarCafeStreamCursor(
		TEXT("Cafe.StreamCursor"),
		2,
		TEXT("Software cursor drawn into the video: 0 = off, 1 = on, 2 = auto (Pixel Streaming command line)."),
		ECVF_Default);

	// Slate centres a software cursor widget on the pointer, so the shape is drawn from the widget centre.
	class SCafeStreamCursor : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SCafeStreamCursor) : _TextBeam(false) {}
			SLATE_ARGUMENT(bool, TextBeam)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			bTextBeam = InArgs._TextBeam;
			SetVisibility(EVisibility::HitTestInvisible);
		}

		virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(48.0, 48.0); }

		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& CullingRect,
			FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
			bool bParentEnabled) const override
		{
			const FVector2f Tip(24.0f, 24.0f);
			const FLinearColor Fill = FLinearColor::White;
			const FLinearColor Edge(0.0f, 0.0f, 0.0f, 0.9f);
			if (bTextBeam)
			{
				const TArray<FVector2f> Beam = { Tip + FVector2f(0, -9), Tip + FVector2f(0, 9) };
				const TArray<FVector2f> Top = { Tip + FVector2f(-4, -9), Tip + FVector2f(4, -9) };
				const TArray<FVector2f> Bottom = { Tip + FVector2f(-4, 9), Tip + FVector2f(4, 9) };
				for (const TArray<FVector2f>* Line : { &Beam, &Top, &Bottom })
				{
					FSlateDrawElement::MakeLines(OutDrawElements, LayerId, Geometry.ToPaintGeometry(), *Line,
						ESlateDrawEffect::None, Edge, true, 4.0f);
				}
				for (const TArray<FVector2f>* Line : { &Beam, &Top, &Bottom })
				{
					FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, Geometry.ToPaintGeometry(), *Line,
						ESlateDrawEffect::None, Fill, true, 1.5f);
				}
				return LayerId + 1;
			}

			// Classic arrow, tip at the hotspot. Filled with one-pixel rows, then outlined.
			static const FVector2f Shape[] = {
				{0, 0}, {0, 17}, {4, 13}, {7, 20}, {10, 19}, {7, 12}, {12, 12} };
			const int32 Count = UE_ARRAY_COUNT(Shape);
			const FSlateBrush* White = FCoreStyle::Get().GetBrush(TEXT("WhiteBrush"));
			for (int32 Row = 0; Row < 20; ++Row)
			{
				const float Y = Row + 0.5f;
				TArray<float, TInlineAllocator<8>> Crossings;
				for (int32 Index = 0; Index < Count; ++Index)
				{
					const FVector2f A = Shape[Index];
					const FVector2f B = Shape[(Index + 1) % Count];
					if ((A.Y <= Y && B.Y > Y) || (B.Y <= Y && A.Y > Y))
					{
						Crossings.Add(A.X + (Y - A.Y) * (B.X - A.X) / (B.Y - A.Y));
					}
				}
				Crossings.Sort();
				for (int32 Pair = 0; Pair + 1 < Crossings.Num(); Pair += 2)
				{
					const float Width = Crossings[Pair + 1] - Crossings[Pair];
					if (Width > 0.0f)
					{
						FSlateDrawElement::MakeBox(OutDrawElements, LayerId,
							Geometry.ToPaintGeometry(FVector2f(Width, 1.0f),
								FSlateLayoutTransform(Tip + FVector2f(Crossings[Pair], static_cast<float>(Row)))),
							White, ESlateDrawEffect::None, Fill);
					}
				}
			}
			TArray<FVector2f> Outline;
			for (int32 Index = 0; Index <= Count; ++Index)
			{
				Outline.Add(Tip + Shape[Index % Count]);
			}
			FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, Geometry.ToPaintGeometry(), Outline,
				ESlateDrawEffect::None, Edge, true, 1.5f);
			return LayerId + 1;
		}

	private:
		bool bTextBeam = false;
	};

	bool ShouldUseStreamCursor()
	{
		const int32 Mode = CVarCafeStreamCursor.GetValueOnGameThread();
		if (Mode != 2)
		{
			return Mode == 1;
		}
		// Hosted platforms may use other Pixel Streaming arguments (signalling URL/IP/port, ID...), so any
		// "-PixelStreaming..." argument enables it. Force with Cafe.StreamCursor 1 (e.g. via -ExecCmds) if needed.
		return FCString::Stristr(FCommandLine::Get(), TEXT("-PixelStreaming")) != nullptr;
	}

	// Idempotent; the game viewport client survives level restarts, so re-applying just replaces the widgets.
	void ApplyStreamCursor(UGameViewportClient* Viewport)
	{
		if (!Viewport)
		{
			return;
		}
		static const EMouseCursor::Type ArrowTypes[] = {
			EMouseCursor::Default, EMouseCursor::Hand, EMouseCursor::GrabHand, EMouseCursor::GrabHandClosed,
			EMouseCursor::SlashedCircle, EMouseCursor::ResizeLeftRight, EMouseCursor::ResizeUpDown,
			EMouseCursor::ResizeSouthEast, EMouseCursor::ResizeSouthWest, EMouseCursor::CardinalCross,
			EMouseCursor::Crosshairs, EMouseCursor::EyeDropper };
		const bool bEnable = ShouldUseStreamCursor();
		TSharedPtr<SWidget> Arrow;
		TSharedPtr<SWidget> Beam;
		if (bEnable)
		{
			Arrow = SNew(SCafeStreamCursor).TextBeam(false);
			Beam = SNew(SCafeStreamCursor).TextBeam(true);
		}
		for (const EMouseCursor::Type Type : ArrowTypes)
		{
			Viewport->SetSoftwareCursorWidget(Type, Arrow);
		}
		Viewport->SetSoftwareCursorWidget(EMouseCursor::TextEditBeam, Beam);
		UE_LOG(LogTemp, Log, TEXT("[CafeMenu] Stream software cursor=%s (Cafe.StreamCursor=%d)"),
			bEnable ? TEXT("on") : TEXT("off"), CVarCafeStreamCursor.GetValueOnGameThread());
		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().QueryCursor();
		}
	}

	void OnStreamCursorChanged(IConsoleVariable*)
	{
		if (GEngine && GEngine->GameViewport)
		{
			ApplyStreamCursor(GEngine->GameViewport);
		}
	}

	FAutoConsoleVariableSink CafeStreamCursorSink(FConsoleCommandDelegate::CreateLambda([]()
	{
		static int32 LastMode = INDEX_NONE;
		const int32 Mode = CVarCafeStreamCursor.GetValueOnGameThread();
		if (LastMode != INDEX_NONE && Mode != LastMode)
		{
			OnStreamCursorChanged(nullptr);
		}
		LastMode = Mode;
	}));

	// True while a text box has keyboard focus: typing a "p" must not toggle a panel.
	bool IsTypingInTextBox()
	{
		if (!FSlateApplication::IsInitialized())
		{
			return false;
		}
		const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
		return Focused.IsValid() && Focused->GetType().ToString().Contains(TEXT("EditableText"));
	}
}

bool UCafePanelSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && World->IsGameWorld() && Super::ShouldCreateSubsystem(Outer);
}

void UCafePanelSubsystem::Deinitialize()
{
	bRestarting = true;
	DeferredMenuCallbacks.Empty();
	MenuPausedAudio.Empty();
	if (PauseMenu)
	{
		PauseMenu->RemoveFromParent();
		PauseMenu = nullptr;
	}
	if (PlanPanel)
	{
		PlanPanel->RemoveFromParent();
		PlanPanel = nullptr;
	}
	bPlanPanelVisible = false;
	RemoveResearchModeBadge();
	Super::Deinitialize();
}

TStatId UCafePanelSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCafePanelSubsystem, STATGROUP_Tickables);
}

void UCafePanelSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	APlayerController* Controller = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (Controller && Controller->IsLocalController() && Controller->InputComponent && BoundController.Get() != Controller)
	{
		BindHotkeys(Controller);
	}

	if (bPlanPanelVisible && PlanPanel)
	{
		RefreshAccumulator += DeltaTime;
		if (RefreshAccumulator >= 0.2f)
		{
			RefreshAccumulator = 0.0f;
			PlanPanel->RefreshContent();
		}
	}
}

void UCafePanelSubsystem::BindHotkeys(APlayerController* Controller)
{
	FInputKeyBinding& CursorBinding = Controller->InputComponent->BindKey(EKeys::N, IE_Pressed, this, &UCafePanelSubsystem::ToggleMouseCursor);
	CursorBinding.bConsumeInput = true;
	FInputKeyBinding& PauseBinding = Controller->InputComponent->BindKey(EKeys::F10, IE_Pressed, this, &UCafePanelSubsystem::TogglePauseMenu);
	PauseBinding.bConsumeInput = true;
	PauseBinding.bExecuteWhenPaused = true;
	if (!PauseMenu)
	{
		PauseMenu = CreateWidget<UCafePauseMenuWidget>(Controller, UCafePauseMenuWidget::StaticClass());
		if (PauseMenu)
		{
			PauseMenu->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
			PauseMenu->AddToViewport(2000);
		}
	}
	FInputKeyBinding& PlanBinding = Controller->InputComponent->BindKey(EKeys::P, IE_Pressed, this, &UCafePanelSubsystem::TogglePlanPanel);
	// Consume the key: in the editor, P is "Show Navigation" (the green layer); if the game does not consume it,
	// the editor toggles the navmesh overlay as well.
	PlanBinding.bConsumeInput = true;
	FInputKeyBinding& ResearchBinding = Controller->InputComponent->BindKey(EKeys::F9, IE_Pressed, this, &UCafePanelSubsystem::ToggleResearchMode);
	ResearchBinding.bConsumeInput = true;
	AddResearchModeBadge();
	BoundController = Controller;
	ApplyStreamCursor(GetWorld() ? GetWorld()->GetGameViewport() : nullptr);
	UE_LOG(LogTemp, Log, TEXT("[CafePanels] Hotkeys bound on %s (P = plans, F10 = pause, N = cursor, F9 = research mode)."), *Controller->GetName());
}

void UCafePanelSubsystem::ToggleResearchMode()
{
	if (bRestarting)
	{
		return;
	}
	UNPCAutonomyComponent::SetResearchModeEnabled(!UNPCAutonomyComponent::IsResearchModeEnabled());
}

void UCafePanelSubsystem::AddResearchModeBadge()
{
	UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr;
	if (!Viewport || (ResearchModeBadge.IsValid() && ResearchModeBadgeViewport.Get() == Viewport))
	{
		return;
	}
	RemoveResearchModeBadge();

	// Display only (never takes the mouse or keyboard). Text is pulled every frame from the CVar and the autonomy
	// component, so console, F9 and the pause-menu button all show up immediately.
	auto IsOn = []() { return UNPCAutonomyComponent::IsResearchModeEnabled(); };
	auto StepLine = []()
	{
		const UNPCAutonomyComponent* Autonomy = UNPCAutonomyComponent::GetPrimaryAutonomyComponent();
		return Autonomy ? Autonomy->GetResearchModeStepStatus() : FString();
	};
	auto NoteLine = []()
	{
		const UNPCAutonomyComponent* Autonomy = UNPCAutonomyComponent::GetPrimaryAutonomyComponent();
		return Autonomy ? Autonomy->GetResearchModeRecentNote() : FString();
	};

	ResearchModeBadge = SNew(SBox)
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Top)
		.Padding(FMargin(16.0f, 14.0f))
		.Visibility(EVisibility::HitTestInvisible)
		[
			SNew(SBox)
			.MaxDesiredWidth(620.0f)
			[
				SNew(SBorder)
				.BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
				.BorderBackgroundColor_Lambda([IsOn]()
				{
					return FSlateColor(IsOn() ? FLinearColor(0.02f, 0.16f, 0.06f, 0.82f) : FLinearColor(0.22f, 0.08f, 0.02f, 0.82f));
				})
				.Padding(FMargin(14.0f, 8.0f))
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 22))
						.ColorAndOpacity_Lambda([IsOn]()
						{
							return FSlateColor(IsOn() ? FLinearColor(0.45f, 1.0f, 0.55f) : FLinearColor(1.0f, 0.66f, 0.25f));
						})
						.Text_Lambda([IsOn]()
						{
							return FText::FromString(IsOn() ? TEXT("研究モード: ON") : TEXT("研究モード: OFF（対照）"));
						})
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f, 0.0f, 0.0f)
					[
						SNew(STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 13))
						.ColorAndOpacity(FSlateColor(FLinearColor(0.92f, 0.92f, 0.92f)))
						.AutoWrapText(true)
						.Text_Lambda([IsOn]()
						{
							return FText::FromString(IsOn()
								? TEXT("判断1 いつ切り替えるか ／ 判断2 残りの計画をどう扱うか：有効")
								: TEXT("判断なし：顧客の指示を常に即優先 ／ 保留計画は目標を確認せずそのまま再開"));
						})
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f, 0.0f, 0.0f)
					[
						SNew(STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 13))
						.ColorAndOpacity(FSlateColor(FLinearColor(0.75f, 0.85f, 1.0f)))
						.AutoWrapText(true)
						.Visibility_Lambda([StepLine]() { return StepLine().IsEmpty() ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })
						.Text_Lambda([StepLine]() { return FText::FromString(StepLine()); })
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f, 0.0f, 0.0f)
					[
						SNew(STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 14))
						.ColorAndOpacity(FSlateColor(FLinearColor(1.0f, 0.93f, 0.45f)))
						.AutoWrapText(true)
						.Visibility_Lambda([NoteLine]() { return NoteLine().IsEmpty() ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })
						.Text_Lambda([NoteLine]() { return FText::FromString(NoteLine()); })
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f, 0.0f, 0.0f)
					[
						SNew(STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 11))
						.ColorAndOpacity(FSlateColor(FLinearColor(0.7f, 0.7f, 0.7f)))
						.Text(FText::FromString(TEXT("F9 / 一時停止メニュー / Cafe.ResearchMode 0|1 で切替")))
					]
				]
			]
		];
	// Below the pause menu (2000) so the menu still covers it, above the plan panel (50).
	Viewport->AddViewportWidgetContent(ResearchModeBadge.ToSharedRef(), 1000);
	ResearchModeBadgeViewport = Viewport;
	UE_LOG(LogTemp, Log, TEXT("[CafePanels] Research mode badge shown (mode=%s)."),
		UNPCAutonomyComponent::IsResearchModeEnabled() ? TEXT("ON") : TEXT("OFF"));
}

void UCafePanelSubsystem::RemoveResearchModeBadge()
{
	if (ResearchModeBadge.IsValid())
	{
		if (UGameViewportClient* Viewport = ResearchModeBadgeViewport.Get())
		{
			Viewport->RemoveViewportWidgetContent(ResearchModeBadge.ToSharedRef());
		}
	}
	ResearchModeBadge.Reset();
	ResearchModeBadgeViewport.Reset();
}

void UCafePanelSubsystem::ToggleMouseCursor()
{
	APlayerController* Controller = BoundController.Get();
	if (!Controller || bPauseMenuOpen || bRestarting || IsTypingInTextBox()
		|| UGameplayStatics::IsGamePaused(this))
	{
		return;
	}
	const bool bShowCursor = !Controller->bShowMouseCursor;
	if (bShowCursor)
	{
		FInputModeGameAndUI InputMode;
		InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		InputMode.SetHideCursorDuringCapture(false);
		Controller->SetInputMode(InputMode);
	}
	else
	{
		Controller->SetInputMode(FInputModeGameOnly());
	}
	Controller->bShowMouseCursor = bShowCursor;
	Controller->bEnableClickEvents = bShowCursor;
	Controller->bEnableMouseOverEvents = bShowCursor;
	if (FSlateApplication::IsInitialized())
	{
		// Refresh the (software) cursor now instead of on the next pointer move.
		FSlateApplication::Get().QueryCursor();
	}
	UE_LOG(LogTemp, Log, TEXT("[CafeMenu] Cursor=%s"), bShowCursor ? TEXT("visible") : TEXT("hidden"));
}

bool UCafePanelSubsystem::IsPlanPanelVisible() const
{
	return bPlanPanelVisible;
}

void UCafePanelSubsystem::TogglePlanPanel()
{
	if (bPauseMenuOpen || bRestarting)
	{
		return;
	}
	if (!bPlanPanelVisible && IsTypingInTextBox())
	{
		return;
	}

	APlayerController* Controller = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (!Controller)
	{
		return;
	}

	if (bPlanPanelVisible)
	{
		if (PlanPanel)
		{
			PlanPanel->RemoveFromParent();
		}
		bPlanPanelVisible = false;
		UE_LOG(LogTemp, Log, TEXT("[CafePanels] Plan panel hidden."));
		return;
	}

	if (!PlanPanel)
	{
		PlanPanel = CreateWidget<UCafePlanPanelWidget>(Controller, UCafePlanPanelWidget::StaticClass());
		if (!PlanPanel)
		{
			UE_LOG(LogTemp, Warning, TEXT("[CafePanels] Could not create the plan panel widget."));
			return;
		}
		// Display only: never blocks the crosshair ray, the mouse or the keyboard.
		PlanPanel->SetVisibility(ESlateVisibility::HitTestInvisible);
	}
	PlanPanel->AddToViewport(50);
	// Right edge of the screen, tall and narrow. Plain top-left placement computed from the viewport size
	// (pixels): the panel is UCafePlanPanelWidget::PanelWidth Slate units wide.
	const FVector2D ViewportPixels = UWidgetLayoutLibrary::GetViewportSize(this);
	const float DpiScale = FMath::Max(UWidgetLayoutLibrary::GetViewportScale(this), 0.1f);
	const FVector2D PanelPosition(
		ViewportPixels.X - (UCafePlanPanelWidget::PanelWidth + 24.0f) * DpiScale,
		50.0 * DpiScale);
	PlanPanel->SetPositionInViewport(PanelPosition, true);
	UE_LOG(
		LogTemp,
		Log,
		TEXT("[CafePanels] Plan panel placed at (%.0f, %.0f) px. Viewport=%.0fx%.0f DpiScale=%.2f"),
		PanelPosition.X,
		PanelPosition.Y,
		ViewportPixels.X,
		ViewportPixels.Y,
		DpiScale);
	PlanPanel->RefreshContent();
	RefreshAccumulator = 0.0f;
	bPlanPanelVisible = true;
	UE_LOG(LogTemp, Log, TEXT("[CafePanels] Plan panel shown."));
}

void UCafePanelSubsystem::TogglePauseMenu()
{
	if (bPauseMenuOpen)
	{
		ResumeGame();
		return;
	}
	APlayerController* Controller = BoundController.Get();
	// Do not take ownership of a pause started by another system.
	if (!Controller || !PauseMenu || bRestarting || UGameplayStatics::IsGamePaused(this))
	{
		return;
	}
	bPreviousCursorVisible = Controller->bShowMouseCursor;
	bPreviousClickEvents = Controller->bEnableClickEvents;
	bPreviousMouseOverEvents = Controller->bEnableMouseOverEvents;
	PreviousKeyboardFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
	if (!Controller->SetPause(true))
	{
		UE_LOG(LogTemp, Warning, TEXT("[CafeMenu] Pause rejected."));
		return;
	}
	bPauseMenuOpen = true;
	// Explicitly pause active components too, including any Blueprint-configured UI speech.
	// Remember only sounds paused by this menu, so Continue cannot resume another system's pause.
	for (TObjectIterator<UAudioComponent> It; It; ++It)
	{
		if (It->GetWorld() == GetWorld() && It->IsPlaying() && !It->bIsPaused)
		{
			MenuPausedAudio.Add(*It);
			It->SetPaused(true);
		}
	}
	Controller->SetIgnoreMoveInput(true);
	Controller->SetIgnoreLookInput(true);
	if (Controller->PlayerInput) { Controller->PlayerInput->FlushPressedKeys(); }
	PauseMenu->SetMenuOpen(true);
	FInputModeUIOnly InputMode;
	InputMode.SetWidgetToFocus(PauseMenu->TakeWidget());
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	Controller->SetInputMode(InputMode);
	Controller->bShowMouseCursor = true;
	PauseMenu->SetKeyboardFocus();
	UE_LOG(LogTemp, Log, TEXT("[CafeMenu] Paused."));
}

void UCafePanelSubsystem::RestorePlayerInput()
{
	APlayerController* Controller = BoundController.Get();
	if (!Controller) { return; }
	// Pair only our own ignore-input pushes; never clear a seat/dialogue system's locks.
	Controller->SetIgnoreMoveInput(false);
	Controller->SetIgnoreLookInput(false);
	if (Controller->PlayerInput) { Controller->PlayerInput->FlushPressedKeys(); }
	if (bPreviousCursorVisible)
	{
		FInputModeGameAndUI InputMode;
		if (TSharedPtr<SWidget> Focus = PreviousKeyboardFocus.Pin())
		{
			InputMode.SetWidgetToFocus(Focus);
		}
		InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		InputMode.SetHideCursorDuringCapture(false);
		Controller->SetInputMode(InputMode);
	}
	else
	{
		Controller->SetInputMode(FInputModeGameOnly());
	}
	Controller->bShowMouseCursor = bPreviousCursorVisible;
	Controller->bEnableClickEvents = bPreviousClickEvents;
	Controller->bEnableMouseOverEvents = bPreviousMouseOverEvents;
	PreviousKeyboardFocus.Reset();
}

void UCafePanelSubsystem::ResumeGame()
{
	APlayerController* Controller = BoundController.Get();
	if (!bPauseMenuOpen || bRestarting || !Controller || !Controller->SetPause(false)) { return; }
	bPauseMenuOpen = false;
	PauseMenu->SetMenuOpen(false);
	RestorePlayerInput();
	for (const TWeakObjectPtr<UAudioComponent>& Audio : MenuPausedAudio)
	{
		if (Audio.IsValid()) { Audio->SetPaused(false); }
	}
	MenuPausedAudio.Empty();
	// Deliver on the next game tick, after the modal input transition has completed.
	GetWorld()->GetTimerManager().SetTimerForNextTick(this, &UCafePanelSubsystem::DrainMenuCallbacks);
	UE_LOG(LogTemp, Log, TEXT("[CafeMenu] Resumed. DeferredResponses=%d"), DeferredMenuCallbacks.Num());
}

void UCafePanelSubsystem::RestartGame()
{
	if (!bPauseMenuOpen || bRestarting) { return; }
	const FString LevelName = UGameplayStatics::GetCurrentLevelName(this, true);
	if (LevelName.IsEmpty()) { return; }
	bRestarting = true;
	DeferredMenuCallbacks.Empty();
	MenuPausedAudio.Empty();
	UGameplayStatics::SetGamePaused(this, false);
	RestorePlayerInput();
	// Absolute travel removes old experiment URL options. Persistent memory/log files are untouched.
	UE_LOG(LogTemp, Log, TEXT("[CafeMenu] Restarting level=%s"), *LevelName);
	UGameplayStatics::OpenLevel(this, FName(*LevelName), true);
}

bool UCafePanelSubsystem::DeferMenuCallback(FSimpleDelegate Callback)
{
	if (bRestarting) { return true; }
	if (!bPauseMenuOpen) { return false; }
	DeferredMenuCallbacks.Add(MoveTemp(Callback));
	return true;
}

void UCafePanelSubsystem::DrainMenuCallbacks()
{
	if (bRestarting || bPauseMenuOpen) { return; }
	TArray<FSimpleDelegate> Callbacks = MoveTemp(DeferredMenuCallbacks);
	DeferredMenuCallbacks.Reset();
	for (FSimpleDelegate& Callback : Callbacks)
	{
		if (!DeferMenuCallback(Callback)) { Callback.ExecuteIfBound(); }
	}
}
