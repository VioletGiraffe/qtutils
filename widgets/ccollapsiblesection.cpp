#include "ccollapsiblesection.h"

DISABLE_COMPILER_WARNINGS
#include <QFont>
#include <QPainter>
#include <QToolButton>
#include <QVBoxLayout>
RESTORE_COMPILER_WARNINGS

CCollapsibleSection::CCollapsibleSection(QWidget* content, QWidget* parent) :
	QWidget(parent),
	_titleButton{ new QToolButton(this) },
	_content{ content }
{
	// Draws only its arrow and text, in every state: paintEvent() draws the header. autoRaise: repainted when the mouse enters and leaves it
	_titleButton->setStyleSheet(QStringLiteral("QToolButton { background: transparent; border: none; padding: 4px; }"));
	_titleButton->setAutoRaise(true);
	_titleButton->setArrowType(Qt::DownArrow);
	_titleButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
	_titleButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	QFont titleFont = _titleButton->font();
	titleFont.setBold(true);
	_titleButton->setFont(titleFont);

	auto* layout = new QVBoxLayout(this);
	auto* contentLayout = new QVBoxLayout;
	const QMargins defaultMargins = layout->contentsMargins();
	layout->setContentsMargins(0, 0, 0, 1); // The bottom one is for the line under the title when nothing is below it
	contentLayout->setContentsMargins(defaultMargins.left(), 0, defaultMargins.right(), 0);
	contentLayout->addWidget(content);
	layout->addWidget(_titleButton);
	layout->addLayout(contentLayout);

	connect(_titleButton, &QToolButton::clicked, this, [this] { setExpanded(!_expanded); });
}

void CCollapsibleSection::setTitle(const QString& title)
{
	QString buttonText = title;
	_titleButton->setText(buttonText.replace('&', QLatin1String("&&"))); // A single & marks a shortcut letter
}

void CCollapsibleSection::setExpanded(const bool expanded)
{
	if (expanded == _expanded)
		return;

	_expanded = expanded;
	_titleButton->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
	_content->setVisible(expanded);
	emit expandedChanged(expanded);
}

bool CCollapsibleSection::isExpanded() const
{
	return _expanded;
}

void CCollapsibleSection::paintEvent(QPaintEvent* /*event*/)
{
	// Tints of the text colour stand out against the window in every theme
	QColor headerColor = palette().color(QPalette::WindowText), lineColor = headerColor;
	headerColor.setAlphaF(_titleButton->underMouse() ? 0.14f : 0.08f);
	lineColor.setAlphaF(0.25f);

	QPainter painter{ this };
	const QRect header = _titleButton->geometry();
	painter.fillRect(header, headerColor);
	painter.fillRect(0, header.bottom() + 1, width(), 1, lineColor);
}
