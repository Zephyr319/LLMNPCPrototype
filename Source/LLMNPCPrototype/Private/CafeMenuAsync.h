#pragma once

#include "CafePanelSubsystem.h"
#include "Engine/World.h"
#include "Interfaces/IHttpRequest.h"

// HTTP completion runs on the game thread even during SetGamePaused. Keep delivery in the
// originating world; never find a replacement world through GWorld after a restart.
namespace CafeMenuAsync
{
	inline UWorld* FindWorld(const UObject* Object)
	{
		for (const UObject* Outer = Object; Outer; Outer = Outer->GetOuter())
		{
			if (UWorld* World = Outer->GetWorld()) { return World; }
		}
		return nullptr;
	}

	inline bool Defer(UWorld* World, FSimpleDelegate Callback)
	{
		if (!World) { return false; } // Preserve world-less diagnostic clients.
		if (World->bIsTearingDown) { return true; }
		if (UCafePanelSubsystem* Panels = World->GetSubsystem<UCafePanelSubsystem>())
		{
			return Panels->DeferMenuCallback(MoveTemp(Callback));
		}
		return false;
	}

	inline void GuardRequest(const FHttpRequestRef& Request, UWorld* World)
	{
		// Capture the originating world at SEND time. A GameInstance-owned client's GetWorld()
		// may point to a new map by the time an old request completes.
		const TWeakObjectPtr<UWorld> RequestWorld(World);
		const bool bHadWorld = World != nullptr;
		const FHttpRequestCompleteDelegate Original = Request->OnProcessRequestComplete();
		Request->OnProcessRequestComplete().BindLambda(
			[RequestWorld, bHadWorld, Original](FHttpRequestPtr CompletedRequest, FHttpResponsePtr Response, bool bSuccess)
			{
				if (bHadWorld && !RequestWorld.IsValid()) { return; }
				FSimpleDelegate Delivery = FSimpleDelegate::CreateLambda(
					[Original, CompletedRequest, Response, bSuccess]()
					{
						Original.ExecuteIfBound(CompletedRequest, Response, bSuccess);
					});
				if (!Defer(RequestWorld.Get(), Delivery)) { Delivery.ExecuteIfBound(); }
			});
	}
}
