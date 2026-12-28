// Copyright Epic Games, Inc. All Rights Reserved.

#include "LLMDialogueWidgetBase.h"

#include "Components/Button.h"
#include "Components/EditableTextBox.h"
#include "Components/TextBlock.h"
#include "Components/PanelWidget.h"
#include "Components/CanvasPanelSlot.h"
#include "CafePanelSubsystem.h"
#include "Engine/World.h"
#include "Brushes/SlateRoundedBoxBrush.h"

namespace
{
	// Translate the existing Blueprint button's label without replacing its layout or bindings.
	void SetSendLabelJapanese(UWidget* Widget)
	{
		if (UTextBlock* Text = Cast<UTextBlock>(Widget))
		{
			Text->SetText(NSLOCTEXT("CafeDialogue", "Send", "送信"));
		}
		else if (UPanelWidget* Panel = Cast<UPanelWidget>(Widget))
		{
			for (int32 Index = 0; Index < Panel->GetChildrenCount(); ++Index)
			{
				SetSendLabelJapanese(Panel->GetChildAt(Index));
			}
		}
	}
}

ULLMDialogueWidgetBase::ULLMDialogueWidgetBase(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	ResponseWrapTextAt = 800.0f;
	bPlaceResponseAtBottom = true;
	SubtitleWidthFraction = 0.7f;
	SubtitleBottomMargin = 48.0f;
	SubtitleFontScale = 1.3f;
}

void ULLMDialogueWidgetBase::ApplyInputBoxStyle()
{
	if (!InputTextBox || !bHighContrastInput)
	{
		return;
	}

	// Near-black fill (88% opaque) with a light outline; the outline turns sky blue while typing.
	const FLinearColor Fill(0.02f, 0.02f, 0.03f, 0.88f);
	const float Radius = 6.0f;
	FEditableTextBoxStyle Style = InputTextBox->GetWidgetStyle();
	Style.SetBackgroundImageNormal(FSlateRoundedBoxBrush(Fill, Radius, FLinearColor(1.0f, 1.0f, 1.0f, 0.75f), 2.0f));
	Style.SetBackgroundImageHovered(FSlateRoundedBoxBrush(Fill, Radius, FLinearColor::White, 2.0f));
	Style.SetBackgroundImageFocused(FSlateRoundedBoxBrush(Fill, Radius, FLinearColor(0.35f, 0.75f, 1.0f, 1.0f), 3.0f));
	Style.SetBackgroundImageReadOnly(FSlateRoundedBoxBrush(Fill, Radius, FLinearColor(1.0f, 1.0f, 1.0f, 0.4f), 2.0f));
	Style.SetBackgroundColor(FSlateColor(FLinearColor::White));
	Style.SetForegroundColor(FSlateColor(FLinearColor::White));
	Style.SetFocusedForegroundColor(FSlateColor(FLinearColor::White));
	Style.SetReadOnlyForegroundColor(FSlateColor(FLinearColor(0.8f, 0.8f, 0.8f, 1.0f)));
	Style.SetPadding(FMargin(14.0f, 10.0f));

	FTextBlockStyle TextStyle = Style.TextStyle;
	TextStyle.SetColorAndOpacity(FSlateColor(FLinearColor::White));
	FSlateFontInfo Font = TextStyle.Font;
	Font.Size = FMath::Max<float>(Font.Size, static_cast<float>(InputMinFontSize));
	TextStyle.SetFont(Font);
	Style.SetTextStyle(TextStyle);

	InputTextBox->SetWidgetStyle(Style);
	// UE 5.7 SetWidgetStyle hands the Slate widget a pointer to its argument (&InStyle), so after the call above
	// SEditableTextBox points at this stack variable and crashes on the next prepass. Re-apply the copy stored in the
	// UMG widget so Slate points at UEditableTextBox::WidgetStyle, which lives as long as the widget (as in RebuildWidget).
	InputTextBox->SetWidgetStyle(InputTextBox->GetWidgetStyle());
	InputTextBox->SetForegroundColor(FLinearColor::White);
	UE_LOG(LogTemp, Log, TEXT("[DialogueUI] Input box high-contrast style applied (font %.0f)"), Font.Size);
}

void ULLMDialogueWidgetBase::NativeConstruct()
{
	Super::NativeConstruct();

	ApplyResponseTextBottomLayout();
	ApplyResponseTextWrapSettings();
	ApplyInputBoxStyle();
	if (InputTextBox)
	{
		InputTextBox->SetHintText(NSLOCTEXT("CafeDialogue", "MessageHintEnter", "メッセージを入力（Enter で送信）"));
		InputTextBox->SetClearKeyboardFocusOnCommit(false);
		InputTextBox->OnTextCommitted.RemoveDynamic(this, &ULLMDialogueWidgetBase::HandleInputTextCommitted);
		InputTextBox->OnTextCommitted.AddDynamic(this, &ULLMDialogueWidgetBase::HandleInputTextCommitted);
	}

	UE_LOG(LogTemp, Log, TEXT("[DialogueUI] ResponseText bound: %s"), ResponseText ? TEXT("true") : TEXT("false"));
	UE_LOG(LogTemp, Log, TEXT("[DialogueUI] InputTextBox bound: %s"), InputTextBox ? TEXT("true") : TEXT("false"));
	UE_LOG(LogTemp, Log, TEXT("[DialogueUI] SendButton bound: %s"), SendButton ? TEXT("true") : TEXT("false"));

	if (SendButton)
	{
		SetSendLabelJapanese(SendButton);
		SendButton->SetToolTipText(NSLOCTEXT("CafeDialogue", "Send", "送信"));
		SendButton->OnClicked.RemoveDynamic(this, &ULLMDialogueWidgetBase::HandleSendButtonClicked);
		SendButton->OnClicked.AddDynamic(this, &ULLMDialogueWidgetBase::HandleSendButtonClicked);
		UE_LOG(LogTemp, Log, TEXT("[DialogueUI] SendButton OnClicked bound: true"));
	}
	else
	{
		UE_LOG(LogTemp, Warning, TEXT("[DialogueUI] SendButton OnClicked bound: false"));
	}
}

void ULLMDialogueWidgetBase::ShowSubtitleText(const FString& Text)
{
	SetVisibility(ESlateVisibility::Visible);
	SetResponseText(Text);

	if (ResponseText)
	{
		ResponseText->SetVisibility(ESlateVisibility::Visible);
	}

	SetInputControlsVisibility(ESlateVisibility::Hidden);
}

void ULLMDialogueWidgetBase::ShowFullDialogueMode()
{
	SetVisibility(ESlateVisibility::Visible);
	SetIsEnabled(true);

	if (ResponseText)
	{
		ResponseText->SetVisibility(ESlateVisibility::Visible);
	}

	if (InputTextBox)
	{
		InputTextBox->SetVisibility(ESlateVisibility::Collapsed);
		InputTextBox->SetIsEnabled(true);
		InputTextBox->SetIsReadOnly(false);
		InputTextBox->SetText(FText::GetEmpty());

		const FString TextAfterClear = InputTextBox->GetText().ToString();
		UE_LOG(LogTemp, Log, TEXT("[DialogueUI] ShowFullDialogue pre-clear input text: '%s'"), *TextAfterClear);
	}

	if (SendButton)
	{
		SendButton->SetVisibility(ESlateVisibility::Collapsed);
		SendButton->SetIsEnabled(true);
	}
}

void ULLMDialogueWidgetBase::ShowFullDialogueInputControlsDelayed()
{
	if (InputTextBox)
	{
		InputTextBox->SetText(FText::GetEmpty());
		InputTextBox->SetVisibility(ESlateVisibility::Visible);
		InputTextBox->SetIsEnabled(true);
		InputTextBox->SetIsReadOnly(false);
		InputTextBox->SetKeyboardFocus();

		const FString TextAfterClear = InputTextBox->GetText().ToString();
		UE_LOG(LogTemp, Log, TEXT("[DialogueUI] ShowFullDialogue delayed visible input text: '%s'"), *TextAfterClear);
	}

	if (SendButton)
	{
		SendButton->SetVisibility(ESlateVisibility::Visible);
		SendButton->SetIsEnabled(true);
	}
}

void ULLMDialogueWidgetBase::ShowResponseOnlyMode()
{
	SetVisibility(ESlateVisibility::Visible);
	SetIsEnabled(true);

	if (ResponseText)
	{
		ResponseText->SetVisibility(ESlateVisibility::Visible);
	}

	SetInputControlsVisibility(ESlateVisibility::Collapsed);
}

void ULLMDialogueWidgetBase::HideDialogueMode()
{
	SetVisibility(ESlateVisibility::Hidden);
}

void ULLMDialogueWidgetBase::SetResponseText(const FString& Text)
{
	ApplyResponseTextWrapSettings();

	if (ResponseText)
	{
		ResponseText->SetText(FText::FromString(Text));
	}
}

FString ULLMDialogueWidgetBase::GetInputMessage() const
{
	return InputTextBox ? InputTextBox->GetText().ToString() : FString();
}

void ULLMDialogueWidgetBase::ClearInputMessage()
{
	ClearInputTextBoxSimple();
}

void ULLMDialogueWidgetBase::ClearInputTextBox()
{
	ClearInputTextBoxSimple();
}

void ULLMDialogueWidgetBase::ClearInputTextBoxSimple()
{
	if (!InputTextBox)
	{
		UE_LOG(LogTemp, Warning, TEXT("[DialogueUI] ClearInputTextBoxSimple failed: InputTextBox is null"));
		return;
	}

	InputTextBox->SetText(FText::GetEmpty());
	const FString TextAfterClear = InputTextBox->GetText().ToString();
	UE_LOG(LogTemp, Log, TEXT("[DialogueUI] ClearInputTextBoxSimple after clear: '%s'"), *TextAfterClear);
}

void ULLMDialogueWidgetBase::HandleInputTextCommitted(const FText& Text, ETextCommit::Type CommitMethod)
{
	// Let Slate/IME handle composing text. Focus loss, Tab and programmatic clears must not send.
	if (CommitMethod == ETextCommit::OnEnter)
	{
		HandleSendButtonClicked();
	}
}

void ULLMDialogueWidgetBase::HandleSendButtonClicked()
{
	// Both Enter and the button use this path; a repeat sees the empty text cleared before broadcast.
	if (!IsVisible() || !GetIsEnabled() || !InputTextBox || !InputTextBox->IsVisible()
		|| !InputTextBox->GetIsEnabled() || InputTextBox->GetIsReadOnly())
	{
		return;
	}
	if (GetWorld())
	{
		const UCafePanelSubsystem* Panels = GetWorld()->GetSubsystem<UCafePanelSubsystem>();
		if (Panels && Panels->IsPauseMenuOpen()) { return; }
	}

	const FString RawMessage = InputTextBox->GetText().ToString();
	UE_LOG(LogTemp, Log, TEXT("[DialogueUI] Input text: %s"), *RawMessage);

	const FString Message = RawMessage.TrimStartAndEnd();
	if (Message.IsEmpty())
	{
		UE_LOG(LogTemp, Warning, TEXT("[DialogueUI] InputTextBox is empty; dialogue message not sent"));
		return;
	}

	UE_LOG(LogTemp, Log, TEXT("[DialogueUI] Message before send: '%s'"), *Message);

	ClearInputTextBoxSimple();
	OnSendMessageRequested.Broadcast(Message);
}

void ULLMDialogueWidgetBase::ApplyResponseTextWrapSettings() const
{
	if (!ResponseText)
	{
		return;
	}

	ResponseText->SetAutoWrapText(true);
	// At the bottom the slot width follows the screen, so wrap only at that width (0 = no fixed limit).
	ResponseText->SetWrapTextAt(bPlaceResponseAtBottom ? 0.0f : ResponseWrapTextAt);
}

void ULLMDialogueWidgetBase::ApplyResponseTextBottomLayout()
{
	if (!ResponseText || !bPlaceResponseAtBottom)
	{
		return;
	}

	UCanvasPanelSlot* CanvasSlot = Cast<UCanvasPanelSlot>(ResponseText->Slot);
	if (!CanvasSlot)
	{
		UE_LOG(LogTemp, Warning, TEXT("[DialogueUI] ResponseText is not in a CanvasPanel; subtitle layout left unchanged"));
		return;
	}

	if (!bLoggedResponseLayout)
	{
		// One-time record of the Blueprint layout, to compare with the other controls if they overlap.
		bLoggedResponseLayout = true;
		auto LogSlot = [](const TCHAR* Name, const UWidget* Widget)
		{
			if (const UCanvasPanelSlot* Slot = Widget ? Cast<UCanvasPanelSlot>(Widget->Slot) : nullptr)
			{
				const FAnchors A = Slot->GetAnchors();
				const FMargin O = Slot->GetOffsets();
				UE_LOG(LogTemp, Log, TEXT("[DialogueUI] WBP slot %s: anchors(%.2f,%.2f)-(%.2f,%.2f) offsets L%.0f T%.0f R%.0f B%.0f"),
					Name, A.Minimum.X, A.Minimum.Y, A.Maximum.X, A.Maximum.Y, O.Left, O.Top, O.Right, O.Bottom);
			}
		};
		LogSlot(TEXT("ResponseText"), ResponseText);
		LogSlot(TEXT("InputTextBox"), InputTextBox);
		LogSlot(TEXT("SendButton"), SendButton);
	}

	const float Side = FMath::Clamp((1.0f - SubtitleWidthFraction) * 0.5f, 0.0f, 0.4f);
	// Stretch horizontally between the side anchors; vertically anchored to the bottom edge.
	CanvasSlot->SetAnchors(FAnchors(Side, 1.0f, 1.0f - Side, 1.0f));
	CanvasSlot->SetAlignment(FVector2D(0.0f, 1.0f));
	// Horizontal stretch: Left/Right are margins. Vertical: Top is the Y position, Bottom the height (auto-sized).
	CanvasSlot->SetOffsets(FMargin(0.0f, -SubtitleBottomMargin, 0.0f, 0.0f));
	CanvasSlot->SetAutoSize(true);

	FSlateFontInfo Font = ResponseText->GetFont();
	if (BaseResponseFontSize <= 0.0f)
	{
		BaseResponseFontSize = Font.Size;
	}
	Font.Size = FMath::RoundToFloat(BaseResponseFontSize * SubtitleFontScale);
	ResponseText->SetFont(Font);
	UE_LOG(LogTemp, Log, TEXT("[DialogueUI] Subtitle font size %.0f -> %.0f"), BaseResponseFontSize, Font.Size);

	ResponseText->SetJustification(ETextJustify::Center);
	ResponseText->SetShadowOffset(FVector2D(2.0f, 2.0f));
	ResponseText->SetShadowColorAndOpacity(FLinearColor(0.0f, 0.0f, 0.0f, 0.85f));
}

void ULLMDialogueWidgetBase::SetInputControlsVisibility(ESlateVisibility InVisibility) const
{
	if (InputTextBox)
	{
		InputTextBox->SetVisibility(InVisibility);
	}

	if (SendButton)
	{
		SendButton->SetVisibility(InVisibility);
	}
}
