/*
 * EnhancedMessageBox.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */

#pragma once

#include <QDialog>
#include <QDialogButtonBox>
#include <QMap>

namespace Ui
{
class EnhancedMessageBox;
}

class QAbstractButton;

class EnhancedMessageBox final : public QDialog
{
public:
	enum class IconType
	{
		Help,
		Information,
		Warning,
		Error,
		Custom
	};

	using Button = QDialogButtonBox::StandardButton;
	using Buttons = QDialogButtonBox::StandardButtons;

	/// replacement labels for standard buttons that have no fitting standard text, such as Share
	using ButtonTexts = QMap<Button, QString>;

private:
	std::unique_ptr<Ui::EnhancedMessageBox> ui;
	Button escapeButton = QDialogButtonBox::NoButton;

	EnhancedMessageBox(QWidget * parent, const QString & title, const QString & html, IconType icon, const QString & customIcon, Buttons buttons, Button defaultButton, const ButtonTexts & buttonTexts);
	void configureButtons(Buttons buttons, Button defaultButton, const ButtonTexts & buttonTexts);
	/// sizes and places the dialog for its current content
	void fitToContent();
	QSize calculateDialogSize(const QRect & available);
	static int run(QWidget * parent, const QString & title, const QString & html, IconType icon, const QString & customIcon, Buttons buttons, Button defaultButton, const ButtonTexts & buttonTexts = {});
	static QString toHtml(const QString & text);
	static void releaseButton(QAbstractButton * button);
	static QString iconResource(IconType icon, const QString & customIcon);
	bool eventFilter(QObject * watched, QEvent * event) override;
	void reject() override;

public:
	~EnhancedMessageBox() override;

	/// shows a message once the parent can display dialogs, without waiting for it to be closed
	static void show(QWidget * parent, const QString & title, const QString & text, IconType icon, const QString & customIcon = {});
	/// shows a message and returns the button it was closed with; blocks, so consecutive messages appear in order
	static Button showModal(QWidget * parent, const QString & title, const QString & text, IconType icon, Buttons buttons = QDialogButtonBox::Ok, Button defaultButton = QDialogButtonBox::NoButton, const ButtonTexts & buttonTexts = {});
	static QString getText(QWidget * parent, const QString & title, const QString & label, const QString & initialText, bool * accepted, const QString & customIcon = {});
};
