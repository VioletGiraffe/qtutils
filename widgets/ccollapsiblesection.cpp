#include "ccollapsiblesection.h"

DISABLE_COMPILER_WARNINGS
#include <QToolButton>
#include <QVBoxLayout>
RESTORE_COMPILER_WARNINGS

CCollapsibleSection::CCollapsibleSection(QWidget* content, QWidget* parent) :
	QWidget(parent),
	_titleButton{ new QToolButton(this) }
{
	_titleButton->setCheckable(true);
	_titleButton->setChecked(true);
	_titleButton->setAutoRaise(true);
	_titleButton->setArrowType(Qt::DownArrow);
	_titleButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);

	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->addWidget(_titleButton, 0, Qt::AlignLeft);
	layout->addWidget(content);

	connect(_titleButton, &QToolButton::toggled, this, [this, content](const bool expanded) {
		_titleButton->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
		content->setVisible(expanded);
		emit expandedChanged(expanded);
	});
}

void CCollapsibleSection::setTitle(const QString& title)
{
	QString buttonText = title;
	_titleButton->setText(buttonText.replace('&', QLatin1String("&&"))); // A single & marks a shortcut letter
}

void CCollapsibleSection::setExpanded(const bool expanded)
{
	_titleButton->setChecked(expanded);
}

bool CCollapsibleSection::isExpanded() const
{
	return _titleButton->isChecked();
}
