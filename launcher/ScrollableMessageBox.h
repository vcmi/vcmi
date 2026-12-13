/*
 * ScrollableMessageBox.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */

#pragma once

#include <memory>

#include <QDialog>

namespace Ui
{
class ScrollableMessageBox;
}

class QAbstractButton;

class ScrollableMessageBox final : public QDialog
{
	std::unique_ptr<Ui::ScrollableMessageBox> ui;
	static void releaseButton(QAbstractButton * button);

public:
	ScrollableMessageBox(QWidget * parent, const QString & title, const QString & text);
	~ScrollableMessageBox() override;

	static void information(QWidget * parent, const QString & title, const QString & text);
};

