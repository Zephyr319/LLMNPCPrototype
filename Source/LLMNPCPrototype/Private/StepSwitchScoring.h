#pragma once

#include "CoreMinimal.h"

namespace StepSwitchScoring
{
	// Signed convenience adjustment, not a progress percentage or a hard interruption gate.
	// Unknown time must stay unknown; a not-yet-started candidate gets no finish credit.
	inline TOptional<float> FinishBonus(float Seconds)
	{
		if (!FMath::IsFinite(Seconds) || Seconds < 0.0f) { return {}; }
		// Equivalent to 40*(3-t)/(3+t), arranged to avoid overflow under fast-math.
		return 240.0f / (3.0f + Seconds) - 40.0f;
	}

	// Normal-play variant (D-012 amendment, 2026-12-09): same shape 40*(N-t)/(N+t) with a tunable zero point N.
	// Experiments keep the frozen 3-second version above.
	inline TOptional<float> FinishBonus(float Seconds, float NeutralSeconds)
	{
		if (!FMath::IsFinite(Seconds) || Seconds < 0.0f || !FMath::IsFinite(NeutralSeconds) || NeutralSeconds <= 0.0f) { return {}; }
		return 80.0f * NeutralSeconds / (NeutralSeconds + Seconds) - 40.0f;
	}
}
