/*
 * scrollindicatorcontroller.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */
#include "StdInc.h"
#include "scrollindicatorcontroller.h"

#include <QLabel>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>

void ScrollIndicatorController::install(QScrollArea * scrollArea)
{
	// The scroll area owns the controller through QObject parenting.
	new ScrollIndicatorController(scrollArea);
}

ScrollIndicatorController::ScrollIndicatorController(QScrollArea * scrollArea)
	: QObject(scrollArea)
	, area(scrollArea)
	, upIndicator(createIndicator(QStringLiteral("\u25B2")))
	, downIndicator(createIndicator(QStringLiteral("\u25BC")))
{
	area->viewport()->installEventFilter(this);
	const auto * scrollBar = area->verticalScrollBar();
	connect(scrollBar, &QScrollBar::rangeChanged, this, [this]() { updateIndicators(); });
	connect(scrollBar, &QScrollBar::valueChanged, this, [this]() { updateIndicators(); });
	QTimer::singleShot(0, this, [this]() { updateIndicators(); });
}

bool ScrollIndicatorController::eventFilter(QObject * watched, QEvent * event)
{
	if(watched == area->viewport() && event->type() == QEvent::Resize)
		updateIndicators();
	return QObject::eventFilter(watched, event);
}

QLabel * ScrollIndicatorController::createIndicator(const QString & text)
{
	auto * result = new QLabel(text, area->viewport());
	QFont font = result->font();
	font.setPointSize(7);
	font.setBold(true);
	result->setFont(font);
	result->setAlignment(Qt::AlignCenter);
	result->setAttribute(Qt::WA_TransparentForMouseEvents);
	result->setFixedSize(12, 12);
	result->hide();
	return result;
}

void ScrollIndicatorController::updateIndicators()
{
	static constexpr int horizontalOffset = 10;
	const auto * scrollBar = area->verticalScrollBar();
	upIndicator->move(horizontalOffset, 1);
	downIndicator->move(horizontalOffset, area->viewport()->height() - downIndicator->height() - 1);
	upIndicator->setVisible(scrollBar->value() > scrollBar->minimum());
	downIndicator->setVisible(scrollBar->value() < scrollBar->maximum());
	upIndicator->raise();
	downIndicator->raise();
}
