#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "CafePauseMenuWidget.generated.h"

// Built in C++ so the demo menu also appears in existing maps/Blueprints.
UCLASS()
class LLMNPCPROTOTYPE_API UCafePauseMenuWidget : public UUserWidget
{
	GENERATED_BODY()
public:
	void SetMenuOpen(bool bOpen);
protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual FReply NativeOnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
private:
	FReply Pause();
	FReply Resume();
	FReply Restart();
	FReply ToggleResearchMode();
	FReply Quit();
	enum class EConfirm : uint8 { None, Restart, Quit };
	bool bMenuOpen = false;
	EConfirm Confirm = EConfirm::None;
};
