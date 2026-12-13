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
public:
	enum class IconType
	{
		Help,
		Update,
		Delete,
		Disabled,
		Custom
	};

private:
	std::unique_ptr<Ui::ScrollableMessageBox> ui;
	static void releaseButton(QAbstractButton * button);
	static QString iconResource(IconType icon, const QString & customIcon);
	bool eventFilter(QObject * watched, QEvent * event) override;

public:
	ScrollableMessageBox(QWidget * parent, const QString & title, const QString & text, IconType icon, const QString & customIcon);
	~ScrollableMessageBox() override;

	static void information(QWidget * parent, const QString & title, const QString & text, IconType icon = IconType::Help, const QString & customIcon = QString());
};

