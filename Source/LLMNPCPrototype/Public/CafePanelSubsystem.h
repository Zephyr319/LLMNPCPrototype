// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "CafePanelSubsystem.generated.h"

class APlayerController;
class UCafePlanPanelWidget;
class UCafePauseMenuWidget;
class SWidget;
class UAudioComponent;
class UGameViewportClient;

// Owns the demo pause menu and hotkey-toggled research/debug views. It binds keys on the first player controller
// at runtime, so no level actor or Blueprint change is needed. Add a panel = add a widget class, a key and a
// Toggle function here.
//   P  - plan execution list (also: console command Cafe.Panel.Plan)
//   F10 - demo pause/continue (also available through the on-screen button)
//   N - show/hide cursor (ignored while typing or using the pause menu)
//   F9 - research mode ON/OFF demo comparison (also: console Cafe.ResearchMode 0|1, pause-menu button). A badge in
//        the top-left corner always shows the current mode; it is painted into the viewport, so streams show it.
UCLASS()
class LLMNPCPROTOTYPE_API UCafePanelSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	UFUNCTION(BlueprintCallable, Category = "Cafe Panels")
	void TogglePlanPanel();

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Cafe Panels")
	bool IsPlanPanelVisible() const;

	UFUNCTION(BlueprintCallable, Category = "Cafe Menu")
	void TogglePauseMenu();
	UFUNCTION(BlueprintCallable, Category = "Cafe Menu")
	void ResumeGame();
	UFUNCTION(BlueprintCallable, Category = "Cafe Menu")
	void RestartGame();
	UFUNCTION(BlueprintCallable, Category = "Cafe Menu")
	void ToggleMouseCursor();
	UFUNCTION(BlueprintCallable, Category = "Cafe Menu")
	void ToggleResearchMode();

	bool IsPauseMenuOpen() const { return bPauseMenuOpen; }
	// HTTP continues while the world is paused. Queue its gameplay delivery, not the network request.
	// Returns true if delivery was queued or discarded because this scene is being restarted.
	bool DeferMenuCallback(FSimpleDelegate Callback);

private:
	void BindHotkeys(APlayerController* Controller);
	void RestorePlayerInput();
	void DrainMenuCallbacks();
	void AddResearchModeBadge();
	void RemoveResearchModeBadge();

	TSharedPtr<SWidget> ResearchModeBadge;
	TWeakObjectPtr<UGameViewportClient> ResearchModeBadgeViewport;

	UPROPERTY(Transient)
	UCafePauseMenuWidget* PauseMenu = nullptr;
	TWeakPtr<SWidget> PreviousKeyboardFocus;
	TArray<FSimpleDelegate> DeferredMenuCallbacks;
	TArray<TWeakObjectPtr<UAudioComponent>> MenuPausedAudio;
	bool bPauseMenuOpen = false;
	bool bRestarting = false;
	bool bPreviousCursorVisible = false;
	bool bPreviousClickEvents = false;
	bool bPreviousMouseOverEvents = false;

	UPROPERTY(Transient)
	UCafePlanPanelWidget* PlanPanel = nullptr;

	TWeakObjectPtr<APlayerController> BoundController;
	bool bPlanPanelVisible = false;
	float RefreshAccumulator = 0.0f;
};
