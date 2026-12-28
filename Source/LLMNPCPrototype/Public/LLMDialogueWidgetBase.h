// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Types/SlateEnums.h"
#include "LLMDialogueWidgetBase.generated.h"

class UButton;
class UEditableTextBox;
class UTextBlock;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FLLMDialogueWidgetSendMessageRequested, const FString&, Message);

UCLASS(Blueprintable)
class LLMNPCPROTOTYPE_API ULLMDialogueWidgetBase : public UUserWidget
{
	GENERATED_BODY()

public:
	ULLMDialogueWidgetBase(const FObjectInitializer& ObjectInitializer);

	UPROPERTY(BlueprintAssignable, Category = "NPC Dialogue UI")
	FLLMDialogueWidgetSendMessageRequested OnSendMessageRequested;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Dialogue UI")
	float ResponseWrapTextAt;

	// Place the NPC reply (subtitle) at the bottom centre of the screen, away from the top-left debug log,
	// and wrap it to the width it is given instead of the fixed ResponseWrapTextAt.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Dialogue UI|Subtitle")
	bool bPlaceResponseAtBottom;

	// Fraction of the screen width the subtitle may use (centred).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Dialogue UI|Subtitle", meta = (ClampMin = "0.2", ClampMax = "1.0"))
	float SubtitleWidthFraction;

	// Gap between the subtitle's bottom edge and the bottom of the screen (Slate units).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Dialogue UI|Subtitle", meta = (ClampMin = "0.0"))
	float SubtitleBottomMargin;

	// Multiplier on the font size set in the Blueprint (applied once, at the bottom layout only).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Dialogue UI|Subtitle", meta = (ClampMin = "0.5", ClampMax = "3.0"))
	float SubtitleFontScale;

	// Replace the Blueprint's faint input box look with a dark, opaque, outlined box and white text.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Dialogue UI|Input")
	bool bHighContrastInput = true;

	// Minimum font size for typed text in the input box (the Blueprint size is kept if larger).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NPC Dialogue UI|Input", meta = (ClampMin = "8", ClampMax = "64"))
	int32 InputMinFontSize = 22;

	UFUNCTION(BlueprintCallable, Category = "NPC Dialogue UI")
	void ShowSubtitleText(const FString& Text);

	UFUNCTION(BlueprintCallable, Category = "NPC Dialogue UI")
	void ShowFullDialogueMode();

	UFUNCTION(BlueprintCallable, Category = "NPC Dialogue UI")
	void ShowFullDialogueInputControlsDelayed();

	UFUNCTION(BlueprintCallable, Category = "NPC Dialogue UI")
	void ShowResponseOnlyMode();

	UFUNCTION(BlueprintCallable, Category = "NPC Dialogue UI")
	void HideDialogueMode();

	UFUNCTION(BlueprintCallable, Category = "NPC Dialogue UI")
	void SetResponseText(const FString& Text);

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "NPC Dialogue UI")
	FString GetInputMessage() const;

	UFUNCTION(BlueprintCallable, Category = "NPC Dialogue UI")
	void ClearInputMessage();

	UFUNCTION(BlueprintCallable, Category = "NPC Dialogue UI")
	void ClearInputTextBox();

	UFUNCTION(BlueprintCallable, Category = "NPC Dialogue UI")
	void ClearInputTextBoxSimple();

protected:
	virtual void NativeConstruct() override;

	UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional), Category = "NPC Dialogue UI")
	UTextBlock* ResponseText;

	UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional), Category = "NPC Dialogue UI")
	UEditableTextBox* InputTextBox;

	UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional), Category = "NPC Dialogue UI")
	UButton* SendButton;

private:
	UFUNCTION()
	void HandleSendButtonClicked();

	UFUNCTION()
	void HandleInputTextCommitted(const FText& Text, ETextCommit::Type CommitMethod);

	void ApplyResponseTextWrapSettings() const;
	void ApplyResponseTextBottomLayout();
	void ApplyInputBoxStyle();
	bool bLoggedResponseLayout = false;
	float BaseResponseFontSize = 0.0f;
	void SetInputControlsVisibility(ESlateVisibility InVisibility) const;
};
