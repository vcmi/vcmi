/*
 * scrollindicatorcontroller.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */
#pragma once

#include <QObject>

class QLabel;
class QScrollArea;

class ScrollIndicatorController final : public QObject
{
public:
	static void install(QScrollArea * scrollArea);

protected:
	bool eventFilter(QObject * watched, QEvent * event) override;

private:
	explicit ScrollIndicatorController(QScrollArea * scrollArea);

	QLabel * createIndicator(const QString & text);
	void updateIndicators();

	QScrollArea * area;
	QLabel * upIndicator;
	QLabel * downIndicator;
};
