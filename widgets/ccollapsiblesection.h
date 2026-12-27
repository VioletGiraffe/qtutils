#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QWidget>
RESTORE_COMPILER_WARNINGS

class QToolButton;

// A title row that shows and hides the content below it. Expanded at first.
class CCollapsibleSection final : public QWidget
{
	Q_OBJECT
public:
	// Takes ownership of content
	explicit CCollapsibleSection(QWidget* content, QWidget* parent = nullptr);

	void setTitle(const QString& title);

	void setExpanded(bool expanded);
	[[nodiscard]] bool isExpanded() const;

signals:
	void expandedChanged(bool expanded);

private:
	QToolButton* _titleButton = nullptr;
};
