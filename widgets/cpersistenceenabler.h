#pragma once

#include "compiler/compiler_warnings_control.h"
#include "utility/named_type_wrapper.hpp"

DISABLE_COMPILER_WARNINGS
#include <QObject>
RESTORE_COMPILER_WARNINGS

#include <utility>

class QWidget;

class CPersistenceEnabler final : public QObject
{
public:
	DECLARE_NAMED_BOOL_TYPE(Delayed);
	DECLARE_NAMED_BOOL_TYPE(SetDefaultSize);
	DECLARE_NAMED_BOOL_TYPE(PersistViewHeaders);
	DECLARE_NAMED_BOOL_TYPE(Cascade);

	// Installs itself on `widget` and is parented to it.
	// widgetSettingsPath must be application-wide unique: it is the QSettings path this widget's state and
	// position are stored under between launches.
	// Every QSplitter inside the widget with an objectName is persisted too.
	// So is the header of every item view with an objectName: its column widths, order and sort indicator. A header's state is
	// kept per section count, so a view whose columns changed starts from its defaults.
	// A splitter or view is keyed by its name and those of its named ancestors: that chain must be unique within the widget.
	// Splitters and views inside another window, such as a dialog parented to the widget, are left to that window.
	// SetDefaultSize: without a saved geometry, the widget is centred at half the screen's available area, at least 720x550 or the
	// whole area where it is smaller, and no smaller than the widget's minimum.
	// PersistViewHeaders{ false } skips the headers, for views whose owner keeps their state itself.
	// Cascade: once its geometry is restored, a top-level widget is moved off the visible windows persisted under the same
	// widgetSettingsPath (WidgetUtils::placeCascaded): they all restore to one place.
	// A splitter or a view created after the first show is not restored, nor a view that has no columns yet at that point.
	explicit CPersistenceEnabler(QString widgetSettingsPath, QWidget* widget, Delayed delayed = Delayed{ true }, SetDefaultSize setDefaultSize = SetDefaultSize{ true },
		PersistViewHeaders persistViewHeaders = PersistViewHeaders{ true }, Cascade cascade = Cascade{ false });

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	void restoreState();
	void saveState() const;

private:
	const QString _settingsPath;
	QWidget* const _widget; // the parent, so it outlives this filter
	bool _stateRestored = false;
	const bool _delayed;
	const bool _setDefaultSize;
	const bool _persistViewHeaders;
	const bool _cascade;
};

// Persists the widget's geometry and state, its named splitters and the headers of its named views; see the constructor for
// the parameters
inline void enablePersistence(QWidget* widget, QString widgetSettingsPath,
	CPersistenceEnabler::Delayed delayed = CPersistenceEnabler::Delayed{ true },
	CPersistenceEnabler::SetDefaultSize setDefaultSize = CPersistenceEnabler::SetDefaultSize{ true },
	CPersistenceEnabler::PersistViewHeaders persistViewHeaders = CPersistenceEnabler::PersistViewHeaders{ true },
	CPersistenceEnabler::Cascade cascade = CPersistenceEnabler::Cascade{ false })
{
	new CPersistenceEnabler{ std::move(widgetSettingsPath), widget, delayed, setDefaultSize, persistViewHeaders, cascade }; // parented to the widget, which owns it from here
}
