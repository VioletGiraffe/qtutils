#include "widgets/chistorycombobox.h"
#include "widgets/wheelstepcounter.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QApplication>
#include <QPoint>
#include <QPointF>
#include <QStyle>
#include <QStyleFactory>
#include <QWheelEvent>
RESTORE_COMPILER_WARNINGS

#include <memory>
#include <vector>

namespace {

[[nodiscard]] QWheelEvent wheelEvent(int delta, Qt::ScrollPhase phase = Qt::NoScrollPhase)
{
	return { QPointF{ 5, 5 }, QPointF{ 5, 5 }, QPoint{}, QPoint{ 0, delta }, Qt::NoButton, Qt::NoModifier, phase, false };
}

// The result for each of deltas in turn
[[nodiscard]] std::vector<int> stepsOf(const std::vector<int>& deltas)
{
	WheelStepCounter counter;
	std::vector<int> steps;
	for (const int delta : deltas)
		steps.push_back(counter.stepsCompletedBy(wheelEvent(delta)));
	return steps;
}

} // namespace

TEST_CASE("WheelStepCounter: each notch of a normal mouse is a step at once", "[wheelstepcounter]")
{
	CHECK(stepsOf({ 120, 120, -120, -120, 120 }) == std::vector<int>{ 1, 1, -1, -1, 1 });
	CHECK(stepsOf({ 240, -360 }) == std::vector<int>{ 2, -3 });
}

TEST_CASE("WheelStepCounter: small events add up to steps", "[wheelstepcounter]")
{
	CHECK(stepsOf({ 30, 30, 30, 30, 30 }) == std::vector<int>{ 0, 0, 0, 1, 0 });
	CHECK(stepsOf({ -50, -50, -50, -50, -50 }) == std::vector<int>{ 0, 0, -1, 0, -1 }); // the rest of a step carries over
	CHECK(stepsOf({ 60, -60, 60 }) == std::vector<int>{ 0, 0, 0 });
}

TEST_CASE("WheelStepCounter: a change of direction discards the started step", "[wheelstepcounter]")
{
	CHECK(stepsOf({ 60, -120, 120 }) == std::vector<int>{ 0, -1, 1 });
	CHECK(stepsOf({ 60, 0, 60 }) == std::vector<int>{ 0, 0, 1 }); // a horizontal event is not a change of direction
}

TEST_CASE("WheelStepCounter: momentum events are ignored", "[wheelstepcounter]")
{
	WheelStepCounter counter;
	CHECK(counter.stepsCompletedBy(wheelEvent(60, Qt::ScrollUpdate)) == 0);
	CHECK(counter.stepsCompletedBy(wheelEvent(120, Qt::ScrollMomentum)) == 0);
	CHECK(counter.stepsCompletedBy(wheelEvent(60, Qt::ScrollUpdate)) == 1);
}

TEST_CASE("CHistoryComboBox: the wheel browses one entry per step", "[wheelstepcounter]")
{
	const std::unique_ptr<QStyle> style{ QStyleFactory::create(QStringLiteral("Fusion")) }; // the macOS style turns the wheel off
	REQUIRE(style);
	CHistoryComboBox comboBox{ nullptr };
	comboBox.setStyle(style.get());
	for (const char* entry : { "oldest", "older", "latest" })
		comboBox.addToHistory(entry);
	REQUIRE(comboBox.currentIndex() == 0);

	const auto scroll = [&](int delta) {
		QWheelEvent event = wheelEvent(delta);
		QApplication::sendEvent(&comboBox, &event);
	};
	scroll(-60);
	CHECK(comboBox.currentText() == "latest");
	scroll(-60);
	CHECK(comboBox.currentText() == "older");
	scroll(-120);
	CHECK(comboBox.currentText() == "oldest");
	scroll(120);
	CHECK(comboBox.currentText() == "older");
}
