#pragma once

#include "CoreMinimal.h"
#include "UObject/NoExportTypes.h"
#include "Http.h"
#include "Dom/JsonValue.h"
#include "NPCAutonomyTypes.h"
#include "NPCMemoryTypes.h"
#include "TimerManager.h"
#include "LLMClient.generated.h"

class UVoicevoxTTSClient;
class UWorld;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
    FOnLLMResponseReceived,
    const FString&,
    ResponseText
);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
    FOnLLMDisplayTextReceived,
    const FString&,
    DisplayText
);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
    FOnNPCSubtitleRequested,
    const FString&,
    Text
);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
    FOnLLMErrorReceived,
    const FString&,
    ErrorMessage
);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(
    FOnAutonomyDecisionReceived,
    int32,
    RequestId,
    const FString&,
    SelectedAction,
    const FString&,
    Reason,
    const FString&,
    RawJson
);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(
    FOnAutonomyDecisionError,
    int32,
    RequestId,
    const FString&,
    ErrorMessage
);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(
    FOnMemoryAppraisalReceived,
    int32,
    RequestId,
    const FString&,
    RawJson
);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(
    FOnMemoryAppraisalError,
    int32,
    RequestId,
    const FString&,
    ErrorMessage
);

DECLARE_MULTICAST_DELEGATE(FOnInteractiveLLMRequestStartedNative);
DECLARE_MULTICAST_DELEGATE_OneParam(
    FOnInteractionMemoryExtractedNative,
    const FNPCInteractionMemorySignal&);

DECLARE_MULTICAST_DELEGATE_ThreeParams(
    FOnNPCSocialExpressionRequestedNative,
    const FString&,
    const FString&,
    float);

DECLARE_MULTICAST_DELEGATE_OneParam(
    FOnNPCEmbodiedResponseRequestedNative,
    const FNPCEmbodiedResponseSignal&);

DECLARE_MULTICAST_DELEGATE(FOnInteractiveReplyFinishedNative);

// Plan-pool arbitration (D-009 research): RequestId, transport/parse success, clean JSON content or error text,
// prompt tokens, completion tokens.
DECLARE_DELEGATE_FiveParams(
    FOnPlanArbitrationCompleteNative,
    int32,
    bool,
    const FString&,
    int32,
    int32);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_NineParams(
    FOnStrategyResultReceived,
    const FString&,
    Reply,
    const FString&,
    StrategyTone,
    const FString&,
    StrategyLength,
    const FString&,
    StrategyPriority,
    const FString&,
    StrategyReason,
    const FString&,
    ActionName,
    const FString&,
    ActionItem,
    int32,
    ActionQuantity,
    const FString&,
    RawJson
);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(
    FOnNPCActionRequested,
    const FString&,
    ActionType,
    const FString&,
    Timing,
    const FString&,
    Item,
    int32,
    Quantity
);

UCLASS(Blueprintable)
class LLMNPCPROTOTYPE_API ULLMClient : public UObject
{
    GENERATED_BODY()

public:
    ULLMClient();

    UFUNCTION(BlueprintCallable, Category = "LLM")
    void SendDeepSeekMessage(const FString& UserMessage);

    UFUNCTION(BlueprintCallable, Category = "LLM")
    void SendStrategyMessage(const FString& UserMessage);

    UFUNCTION(BlueprintCallable, Category = "LLM|Social")
    int32 SendSocialOpportunityMessage(const FString& ContextJson);

    // Asks the model to word one short spontaneous utterance from an intent description (no fixed line).
    // Speaks the model's reply; speaks FallbackLine only if the request fails (empty = stay silent).
    // Dropped silently when a player-facing request is pending or starts before the reply arrives.
    // Returns the request id, or 0 when nothing was sent.
    UFUNCTION(BlueprintCallable, Category = "LLM|Autonomy")
    int32 RequestAutonomyUtterance(const FString& IntentJson, const FString& FallbackLine);

    UFUNCTION(BlueprintCallable, BlueprintPure, Category = "LLM|Social")
    bool IsInteractiveRequestPending() const;

    UFUNCTION(BlueprintCallable, Category = "LLM|Social")
    bool IsReadyForSocialOpportunity(float MinimumQuietSeconds);

    static ULLMClient* GetMostRecentInteractiveClient();

    UFUNCTION(BlueprintCallable, Category = "LLM|Autonomy")
    int32 SendAutonomyDecisionMessage(const FString& ContextJson);

    UFUNCTION(BlueprintCallable, Category = "LLM|Memory")
    int32 SendMemoryAppraisalMessage(const FString& ContextJson);

    // Plan-pool arbitration request (research experiment only). Own request-id counter, so it never replaces
    // the planning or memory-appraisal request ids. OnComplete always fires once (success, HTTP error, timeout or
    // unparsable content). Returns the request id, or 0 when nothing was sent (OnComplete is then not called).
    int32 SendPlanArbitrationMessage(const FString& ContextJson, FOnPlanArbitrationCompleteNative OnComplete);
    // Version of the arbitration system prompt; recorded in every request context, research event and batch CSV.
    static const TCHAR* GetPlanArbitrationPromptVersion() { return TEXT("arb_prompt_v4"); }

    // Step-switch arbitration (experiment only): one current-step decision while the step is paused. Own request-id
    // counter and prompt version; shares only the HTTP/JSON transport with plan-pool arbitration. Same callback contract.
    // v5 clarifies wait permission and evidence meaning; v4 reuses v3 prompt. Default remains 3.
    int32 SendStepSwitchMessage(const FString& ContextJson, int32 PromptVersion, FOnPlanArbitrationCompleteNative OnComplete);
    static const TCHAR* GetStepSwitchPromptVersion(int32 PromptVersion)
    { return (PromptVersion == 5 || PromptVersion == 6) ? TEXT("step_switch_prompt_v5") : PromptVersion == 1 ? TEXT("step_switch_prompt_v1") : PromptVersion == 2 ? TEXT("step_switch_prompt_v2") : TEXT("step_switch_prompt_v3"); }

    UFUNCTION(BlueprintCallable, Category = "TTS")
    void SpeakDirectText(const FString& Text);

    UFUNCTION(BlueprintCallable, Category = "TTS")
    void SpeakDirectTextQueued(const FString& Text);

    // Releases a customer action that the autonomy component held until the current work step ended.
    void DispatchHeldCustomerAction(const FString& ActionType, const FString& Timing, const FString& Item, int32 Quantity);

    UFUNCTION(BlueprintCallable, Category = "LLM|Subtitle")
    void ShowSilentDisplayText(const FString& Text);

    UFUNCTION(BlueprintCallable, Category = "TTS")
    void ClearQueuedSpeech();

    UFUNCTION(BlueprintCallable, BlueprintPure, Category = "TTS")
    bool IsQueuedSpeechPlaying() const;

    UFUNCTION(BlueprintCallable, Category = "TTS")
    void SetVoicevoxTTSClient(UVoicevoxTTSClient* InVoicevoxTTSClient);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TTS")
    bool bUseVoicevoxTTS;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TTS")
    UVoicevoxTTSClient* VoicevoxTTSClient;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TTS|Speech Queue")
    float MinSpeechGapSeconds;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TTS|Speech Queue")
    float QueuedSpeechFallbackTimeoutSeconds;

    static void BeginServiceSpeechDispatch();
    static void EndServiceSpeechDispatch();

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OpenAI")
    FString OpenAIModelName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenAI|Usage")
    int32 LastAutonomyPromptTokens;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenAI|Usage")
    int32 LastAutonomyCompletionTokens;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenAI|Usage")
    int32 LastAutonomyCachedPromptTokens;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenAI|Usage")
    int32 LastAppraisalPromptTokens;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenAI|Usage")
    int32 LastAppraisalCompletionTokens;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OpenAI|Usage")
    int32 LastAppraisalCachedPromptTokens;

    UPROPERTY(BlueprintAssignable, Category = "LLM")
    FOnLLMResponseReceived OnLLMResponseReceived;

    UPROPERTY(BlueprintAssignable, Category = "LLM")
    FOnLLMDisplayTextReceived OnLLMDisplayTextReceived;

    UPROPERTY(BlueprintAssignable, Category = "LLM|Subtitle")
    FOnNPCSubtitleRequested OnNPCSubtitleRequested;

    UPROPERTY(BlueprintAssignable, Category = "LLM")
    FOnLLMErrorReceived OnLLMErrorReceived;

    UPROPERTY(BlueprintAssignable, Category = "LLM|Autonomy")
    FOnAutonomyDecisionReceived OnAutonomyDecisionReceived;

    UPROPERTY(BlueprintAssignable, Category = "LLM|Autonomy")
    FOnAutonomyDecisionError OnAutonomyDecisionError;

    UPROPERTY(BlueprintAssignable, Category = "LLM|Memory")
    FOnMemoryAppraisalReceived OnMemoryAppraisalReceived;

    UPROPERTY(BlueprintAssignable, Category = "LLM|Memory")
    FOnMemoryAppraisalError OnMemoryAppraisalError;

    UPROPERTY(BlueprintAssignable, Category = "LLM")
    FOnStrategyResultReceived OnStrategyResultReceived;

    UPROPERTY(BlueprintAssignable, Category = "LLM")
    FOnNPCActionRequested OnNPCActionRequested;

    static FOnInteractiveLLMRequestStartedNative OnAnyInteractiveRequestStarted;
    static FOnInteractionMemoryExtractedNative OnInteractionMemoryExtracted;
    static FOnNPCSocialExpressionRequestedNative OnNPCSocialExpressionRequested;
    static FOnNPCEmbodiedResponseRequestedNative OnNPCEmbodiedResponseRequested;
    static FOnInteractiveReplyFinishedNative OnInteractiveReplyFinished;

private:
    static TWeakObjectPtr<ULLMClient> MostRecentInteractiveClient;

    TArray<TSharedPtr<FJsonValue>> ConversationHistory;
    int32 ActiveLLMRequestId;
    int32 ActiveAppraisalRequestId;
    FString LastStrategyUserMessage;
    bool bInteractiveRequestPending;
    double LastInteractiveOutputWorldTime;
    bool bQueuedSpeechPlaying;
    bool bCurrentAudioIsQueuedServiceSpeech;
    TArray<FString> PendingServiceSpeechQueue;
    FTimerHandle QueuedSpeechFallbackTimerHandle;
    FTimerHandle QueuedSpeechGapTimerHandle;
    int32 QueuedSpeechGeneration;
    int32 ActiveQueuedSpeechGeneration;
    bool bHasDeferredStrategyAction;
    FString DeferredStrategyActionType;
    FString DeferredStrategyActionTiming;
    FString DeferredStrategyActionItem;
    int32 DeferredStrategyActionQuantity;
    int32 DeferredStrategyRequestId;
    int32 PlanArbitrationRequestCounter = 0;
    int32 StepSwitchRequestCounter = 0;
    // JSON-mode chat request shared by the research decision calls; OnComplete fires exactly once.
    int32 SendJsonDecisionRequest(const FString& OpenAIApiKey, const TCHAR* SystemPrompt, const FString& ContextJson,
        int32 MaxTokens, int32 LocalRequestId, const TCHAR* LogTag, FOnPlanArbitrationCompleteNative OnComplete);

    void OnOpenAINormalResponseReceived(
        FHttpRequestPtr Request,
        FHttpResponsePtr Response,
        bool bWasSuccessful,
        int32 RequestId
    );

    void OnStrategyResponseReceived(
        FHttpRequestPtr Request,
        FHttpResponsePtr Response,
        bool bWasSuccessful,
        int32 RequestId
    );

    void OnSocialOpportunityResponseReceived(
        FHttpRequestPtr Request,
        FHttpResponsePtr Response,
        bool bWasSuccessful,
        int32 RequestId
    );

    void OnAutonomyUtteranceResponseReceived(
        FHttpRequestPtr Request,
        FHttpResponsePtr Response,
        bool bWasSuccessful,
        int32 BaseInteractiveRequestId,
        FString FallbackLine
    );

    void OnAutonomyResponseReceived(
        FHttpRequestPtr Request,
        FHttpResponsePtr Response,
        bool bWasSuccessful,
        int32 RequestId
    );

    void OnMemoryAppraisalResponseReceived(
        FHttpRequestPtr Request,
        FHttpResponsePtr Response,
        bool bWasSuccessful,
        int32 RequestId
    );

    void InterruptCurrentVoicevoxSpeech();
    void HandleFinalReplyText(const FString& ReplyText);
    FString SanitizeReplyTextForSpeechAndDisplay(const FString& RawText) const;
    UVoicevoxTTSClient* ResolveVoicevoxTTSClient();
    void CancelDeferredStrategyAction(bool bLogCancellation);
    bool ShouldDeferGuideActionUntilReplyFinished(const FString& ActionType, const FString& ReplyText);
    void StoreDeferredStrategyAction(const FString& ActionType, const FString& Timing, const FString& Item, int32 Quantity, int32 RequestId);
    void DispatchDeferredStrategyActionIfReady();
    void RouteStrategyAction(const FString& ActionType, const FString& Timing, const FString& Item, int32 Quantity, FString& OutPostReplyLine);
    void TryPlayNextQueuedSpeech();
    void PlaySpeechInternal(const FString& ReplyText, bool bQueuedServiceSpeech, bool bInterruptCurrent);
    void PlaySpeechAndDisplayInternal(
        const FString& DisplayText,
        const FString& SpeechText,
        bool bQueuedServiceSpeech,
        bool bInterruptCurrent);
    void HandleQueuedSpeechFinished(int32 Generation);
    void HandleQueuedSpeechFallbackTimeout(int32 Generation);
    UWorld* ResolveSpeechWorld() const;
    static bool IsServiceSpeechDispatchActive();

    UFUNCTION()
    void HandleVoicevoxSpeechFinished();

    void HandleQueuedVoicevoxSpeechFinished();
};
