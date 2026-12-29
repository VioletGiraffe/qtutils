#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QWheelEvent>
RESTORE_COMPILER_WARNINGS

// Counts vertical wheel events in whole steps, one per notch of a normal mouse wheel, for an action that cannot be done in part.
// Touchpads and fine-resolution wheels split a step across several events.
class WheelStepCounter
{
public:
	// The steps that event completes, positive away from the user; 0 when it completes none.
	// A full notch always completes one: a change of direction discards the started step.
	// Momentum events are ignored: a trackpad flick must not go on after the fingers lift.
	[[nodiscard]] int stepsCompletedBy(const QWheelEvent& event)
	{
		if (event.phase() == Qt::ScrollMomentum)
			return 0;

		const int delta = event.angleDelta().y();
		if ((delta > 0 && _pendingDelta < 0) || (delta < 0 && _pendingDelta > 0))
			_pendingDelta = 0;
		_pendingDelta += delta;
		const int steps = _pendingDelta / QWheelEvent::DefaultDeltasPerStep;
		_pendingDelta %= QWheelEvent::DefaultDeltasPerStep;
		return steps;
	}

private:
	int _pendingDelta = 0;
};
