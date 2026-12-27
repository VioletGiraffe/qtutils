#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QWidget>
RESTORE_COMPILER_WARNINGS

class QToolButton;

// A header across the whole width that shows and hides the content below it. Expanded at first.
// Only the content has side margins: a parent layout without any lets the header span from edge to edge.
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

protected:
	void paintEvent(QPaintEvent* event) override;

private:
	QToolButton* _titleButton = nullptr;
	QWidget* _content = nullptr;
	bool _expanded = true;
};
