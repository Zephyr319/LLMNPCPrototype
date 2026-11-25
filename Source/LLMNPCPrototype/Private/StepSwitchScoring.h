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
}
