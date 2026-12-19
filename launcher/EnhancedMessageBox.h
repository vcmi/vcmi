/*
 * EnhancedMessageBox.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */

#pragma once

#include <initializer_list>
#include <memory>

#include <QDialog>
#include <QDialogButtonBox>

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
		Disabled,
		Information,
		Warning,
		Error,
		Custom
	};

	using Button = QDialogButtonBox::StandardButton;
	using Buttons = QDialogButtonBox::StandardButtons;

	struct CustomAction
	{
		// Used for actions or placement that have no matching Qt standard button.
		int result;
		QString text;
		QDialogButtonBox::ButtonRole role;
	};

private:
	std::unique_ptr<Ui::EnhancedMessageBox> ui;
	Button escapeButton = QDialogButtonBox::NoButton;

	EnhancedMessageBox(QWidget * parent, const QString & title, const QString & html, IconType icon, const QString & customIcon, Buttons buttons, Button defaultButton, std::initializer_list<CustomAction> customActions);
	void configureButtons(Buttons buttons, Button defaultButton, std::initializer_list<CustomAction> customActions);
	QSize calculateDialogSize(const QRect & available, const QString & html);
	static int run(QWidget * parent, const QString & title, const QString & html, IconType icon, const QString & customIcon, Buttons buttons, Button defaultButton, std::initializer_list<CustomAction> customActions = {});
	static void show(QWidget * parent, const QString & title, const QString & text, IconType icon, const QString & customIcon = {});
	static QString toHtml(const QString & text);
	static void releaseButton(QAbstractButton * button);
	static QString iconResource(IconType icon, const QString & customIcon);
	bool eventFilter(QObject * watched, QEvent * event) override;
	void reject() override;

public:
	~EnhancedMessageBox() override;

	static void information(QWidget * parent, const QString & title, const QString & text, IconType icon = IconType::Help, const QString & customIcon = QString());
	static Button question(QWidget * parent, const QString & title, const QString & text, Buttons buttons, Button defaultButton = QDialogButtonBox::NoButton, std::initializer_list<CustomAction> customActions = {}, IconType icon = IconType::Help);
	static void acknowledge(QWidget * parent, const QString & title, const QString & text);
	static Button warning(QWidget * parent, const QString & title, const QString & text, Buttons buttons = QDialogButtonBox::Ok, Button defaultButton = QDialogButtonBox::NoButton);
	static void critical(QWidget * parent, const QString & title, const QString & text);
	static QString getText(QWidget * parent, const QString & title, const QString & label, const QString & initialText, bool * accepted, const QString & customIcon = {});
};
