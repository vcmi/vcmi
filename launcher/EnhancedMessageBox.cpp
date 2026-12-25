/*
 * EnhancedMessageBox.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */

#include "StdInc.h"
#include "EnhancedMessageBox.h"
#include "ui_EnhancedMessageBox.h"

#include "helper.h"

#include "../vcmiqt/MessageBox.h"

#include <QAbstractButton>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>

void EnhancedMessageBox::releaseButton(QAbstractButton * button)
{
#ifdef VCMI_MOBILE
	if(button)
	{
		button->setDown(false);
		button->clearFocus();
		QEvent leaveEvent(QEvent::Leave);
		QApplication::sendEvent(button, &leaveEvent);
		button->update();
	}
#else
	Q_UNUSED(button);
#endif
}

QString EnhancedMessageBox::iconResource(IconType icon, const QString & customIcon)
{
	switch(icon)
	{
		case IconType::Help:
			return QStringLiteral(":/icons/dialog-help.png");
		case IconType::Disabled:
			return QStringLiteral(":/icons/mod-disabled.png");
		case IconType::Information:
			return QStringLiteral(":/icons/dialog-information.png");
		case IconType::Warning:
			return QStringLiteral(":/icons/dialog-warning.png");
		case IconType::Error:
			return QStringLiteral(":/icons/dialog-error.png");
		case IconType::Custom:
			return customIcon.isEmpty() ? QStringLiteral(":/icons/dialog-help.png") : customIcon;
	}

	return QStringLiteral(":/icons/dialog-help.png");
}

EnhancedMessageBox::EnhancedMessageBox(QWidget * parent, const QString & title, const QString & html, IconType icon, const QString & customIcon,
	Buttons buttons, Button defaultButton, std::initializer_list<CustomAction> customActions)
	: QDialog(parent)
	, ui(std::make_unique<Ui::EnhancedMessageBox>())
{
#ifdef VCMI_MOBILE
	// Create the mobile dialog as an overlay before setting up its layouts. On iOS,
	// changing a top-level dialog into a child widget afterwards can leave the
	// original safe-area offset applied to the header layout.
	if(parent && parent->window())
		setParent(parent->window(), Qt::Widget);
#ifdef VCMI_IOS
	setAttribute(Qt::WA_LayoutOnEntireRect);
#endif
#endif

	ui->setupUi(this);
#ifdef VCMI_IOS
	// The centered panel is already clear of the screen cutout. Its layout must
	// use the same full widget rectangle as the overlay and all other platforms.
	ui->contentPanel->setAttribute(Qt::WA_LayoutOnEntireRect);
#endif

	Helper::enableScrollBySwiping(ui->textBrowser);
	QPixmap iconPixmap(iconResource(icon, customIcon));
	const qreal pixelRatio = devicePixelRatioF();
	const QSize iconSize = ui->iconLabel->contentsRect().size();
	const QSize iconPixelSize(qRound(iconSize.width() * pixelRatio), qRound(iconSize.height() * pixelRatio));
	iconPixmap = iconPixmap.scaled(iconPixelSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
	iconPixmap.setDevicePixelRatio(pixelRatio);
	ui->iconLabel->setPixmap(iconPixmap);
	setWindowTitle(title);
#ifdef VCMI_MOBILE
	setWindowFlag(Qt::FramelessWindowHint, true);
	setAttribute(Qt::WA_TranslucentBackground);
#else
	// A regular window frame lets the dialog be moved aside and resized for long content
	setWindowFlag(Qt::WindowContextHelpButtonHint, false);
	setStyleSheet(QStringLiteral("QFrame#contentPanel { background: palette(window); border: none; }"));
	// The window frame already shows the title
	ui->titleLabel->hide();
#endif
	ui->titleLabel->setTextFormat(Qt::PlainText);
	ui->titleLabel->setText(title);
	configureButtons(buttons, defaultButton, customActions);

#ifdef VCMI_MOBILE
	setAttribute(Qt::WA_NoMousePropagation);
	ui->verticalLayout->setAlignment(ui->contentPanel, Qt::AlignCenter);
#endif

	ensurePolished();
	ui->contentPanel->ensurePolished();
	ui->textBrowser->ensurePolished();
	ui->textBrowser->setHtml(html);

	const QRect available = screen()->availableGeometry();
	const QSize dialogSize = calculateDialogSize(available, html);

#ifdef VCMI_MOBILE
	ui->contentPanel->setFixedSize(dialogSize);
	if(parentWidget())
	{
		setGeometry(parentWidget()->rect());
		parentWidget()->installEventFilter(this);
	}
	else
		resize(dialogSize);
#else
	resize(dialogSize);
	setMinimumSize(qMin(dialogSize.width(), 320), qMin(dialogSize.height(), 160));
#endif

#ifndef VCMI_MOBILE
	QRect anchorGeometry = available;
	if(parent && parent->window())
		anchorGeometry = parent->window()->frameGeometry();

	QRect dialogGeometry(QPoint(), size());
	dialogGeometry.moveCenter(anchorGeometry.center());
	const int centeredX = qBound(available.left(), dialogGeometry.left(), available.right() - width() + 1);
	const int centeredY = qBound(available.top(), dialogGeometry.top(), available.bottom() - height() + 1);
	move(centeredX, centeredY);
#endif
}

void EnhancedMessageBox::configureButtons(Buttons buttons, Button defaultButton, std::initializer_list<CustomAction> customActions)
{
	for(const auto & button : customActions)
	{
		auto * widget = ui->buttonBox->addButton(button.text, button.role);
		connect(widget, &QPushButton::clicked, this, [this, result = button.result] { done(result); });
		if(button.result == QDialogButtonBox::Cancel)
			escapeButton = QDialogButtonBox::Cancel;
	}

	ui->buttonBox->setStandardButtons(buttons);
	connect(ui->buttonBox, &QDialogButtonBox::clicked, this, [this](QAbstractButton * button)
	{
		const auto standardButton = ui->buttonBox->standardButton(button);
		if(standardButton != QDialogButtonBox::NoButton)
			done(standardButton);
	});

	if(buttons.testFlag(QDialogButtonBox::Cancel))
		escapeButton = QDialogButtonBox::Cancel;
	else if(buttons.testFlag(QDialogButtonBox::No))
		escapeButton = QDialogButtonBox::No;
	else if(buttons == QDialogButtonBox::Ok && customActions.size() == 0)
		escapeButton = QDialogButtonBox::Ok;

	if(defaultButton == QDialogButtonBox::NoButton && buttons.testFlag(QDialogButtonBox::Yes))
		defaultButton = QDialogButtonBox::Yes;
	if(auto * button = ui->buttonBox->button(defaultButton))
	{
		button->setDefault(true);
		button->setFocus();
	}
}

QSize EnhancedMessageBox::calculateDialogSize(const QRect & available, const QString & html)
{
	const int browserDecorationWidth = ui->textBrowser->width() - ui->textBrowser->viewport()->width();
	const int browserDecorationHeight = ui->textBrowser->height() - ui->textBrowser->viewport()->height();
	const int availableWidth = qMax(1, available.width() - 32);
	const int maximumHeight = qMax(1, available.height() - 48);
	const int dialogWidth = qMin(520, availableWidth);

	const QMargins dialogMargins = ui->verticalLayout->contentsMargins();
	const QMargins panelMargins = ui->panelLayout->contentsMargins();
	const int panelSpacing = qMax(0, ui->panelLayout->spacing());
	const int panelFrameWidth = ui->contentPanel->frameWidth();
	const int textViewportWidth = qMax(1, dialogWidth - dialogMargins.left() - dialogMargins.right() - 2 * panelFrameWidth - panelMargins.left() - panelMargins.right() - browserDecorationWidth);
	if(ui->buttonBox->minimumSizeHint().width() > textViewportWidth)
		ui->buttonBox->setOrientation(Qt::Vertical);

	// QTextBrowser's size hint does not account for wrapped rich text. Measure an
	// equivalent document at the real viewport width before fixing the dialog size.
	QTextDocument measurement;
	measurement.documentLayout()->setPaintDevice(ui->textBrowser->viewport());
	measurement.setDefaultFont(ui->textBrowser->document()->defaultFont());
	measurement.setDefaultStyleSheet(ui->textBrowser->document()->defaultStyleSheet());
	measurement.setDocumentMargin(ui->textBrowser->document()->documentMargin());
	measurement.setHtml(html);
	measurement.setTextWidth(textViewportWidth);

	const int documentHeight = qCeil(measurement.documentLayout()->documentSize().height());
	const QMargins titleMargins = ui->headerTitleLayout->contentsMargins();
	const int titleWidth = qMax(1, textViewportWidth - titleMargins.left() - titleMargins.right());
	const int titleHeight = ui->titleLabel->isHidden() ? 0 : ui->titleLabel->heightForWidth(titleWidth);
	const int headerHeight = std::max({ui->headerWidget->minimumHeight(), ui->headerWidget->minimumSizeHint().height(), titleHeight});
	const int layoutChromeHeight = dialogMargins.top() + dialogMargins.bottom() + 2 * panelFrameWidth + panelMargins.top() + panelMargins.bottom() + 2 * panelSpacing + headerHeight + ui->buttonBox->sizeHint().height();
	const int dialogHeight = qMin(maximumHeight, layoutChromeHeight + documentHeight + browserDecorationHeight);

	return {dialogWidth, dialogHeight};
}

EnhancedMessageBox::~EnhancedMessageBox() = default;

void EnhancedMessageBox::reject()
{
	done(escapeButton);
}

bool EnhancedMessageBox::eventFilter(QObject * watched, QEvent * event)
{
#ifdef VCMI_MOBILE
	if(watched == parentWidget() && event->type() == QEvent::Resize)
		setGeometry(parentWidget()->rect());
#else
	Q_UNUSED(watched);
	Q_UNUSED(event);
#endif

	return QDialog::eventFilter(watched, event);
}

int EnhancedMessageBox::run(QWidget * parent, const QString & title, const QString & html, IconType icon, const QString & customIcon,
	Buttons buttons, Button defaultButton, std::initializer_list<CustomAction> customActions)
{
	QPointer<QAbstractButton> sourceButton = qobject_cast<QAbstractButton *>(QApplication::focusWidget());
	releaseButton(sourceButton);
	EnhancedMessageBox dialog(parent, title, html, icon, customIcon, buttons, defaultButton, customActions);
	const int result = dialog.exec();
	releaseButton(sourceButton);
	return result;
}

QString EnhancedMessageBox::toHtml(const QString & text)
{
	return Qt::mightBeRichText(text) ? text : Qt::convertFromPlainText(text, Qt::WhiteSpaceNormal);
}

void EnhancedMessageBox::show(QWidget * parent, const QString & title, const QString & text, IconType icon, const QString & customIcon)
{
	QPointer<QWidget> safeParent(parent);
	const bool hasParent = parent != nullptr;
	const QString html = toHtml(text);

	MessageBoxCustom::showDialog(parent, [safeParent, hasParent, title, html, icon, customIcon]()
	{
		if(!hasParent || safeParent)
			run(safeParent, title, html, icon, customIcon, QDialogButtonBox::Ok, QDialogButtonBox::Ok);
	});
}

void EnhancedMessageBox::information(QWidget * parent, const QString & title, const QString & text, IconType icon, const QString & customIcon)
{
	show(parent, title, text, icon, customIcon);
}

EnhancedMessageBox::Button EnhancedMessageBox::question(QWidget * parent, const QString & title, const QString & text, Buttons buttons, Button defaultButton,
	std::initializer_list<CustomAction> customActions, IconType icon)
{
	return static_cast<Button>(run(parent, title, toHtml(text), icon, {}, buttons, defaultButton, customActions));
}

void EnhancedMessageBox::acknowledge(QWidget * parent, const QString & title, const QString & text)
{
	show(parent, title, text, IconType::Information);
}

EnhancedMessageBox::Button EnhancedMessageBox::warning(QWidget * parent, const QString & title, const QString & text, Buttons buttons, Button defaultButton)
{
	return question(parent, title, text, buttons, defaultButton, {}, IconType::Warning);
}

void EnhancedMessageBox::critical(QWidget * parent, const QString & title, const QString & text)
{
	show(parent, title, text, IconType::Error);
}

QString EnhancedMessageBox::getText(QWidget * parent, const QString & title, const QString & label, const QString & initialText, bool * accepted, const QString & customIcon)
{
	QPointer<QAbstractButton> sourceButton = qobject_cast<QAbstractButton *>(QApplication::focusWidget());
	releaseButton(sourceButton);

	EnhancedMessageBox dialog(parent,title, {}, customIcon.isEmpty() ? IconType::Information : IconType::Custom, customIcon, QDialogButtonBox::Ok | QDialogButtonBox::Cancel, QDialogButtonBox::Ok, {});

	auto * labelWidget = new QLabel(label, &dialog);
	labelWidget->setTextFormat(Qt::PlainText);
	labelWidget->setWordWrap(true);
	labelWidget->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);

	auto * lineEdit = new QLineEdit(initialText, &dialog);
	const int textIndex = dialog.ui->panelLayout->indexOf(dialog.ui->textBrowser);
	dialog.ui->textBrowser->hide();
	dialog.ui->panelLayout->insertWidget(textIndex, labelWidget);
	dialog.ui->panelLayout->insertWidget(textIndex + 1, lineEdit);
	const int addedHeight = labelWidget->sizeHint().height() + lineEdit->sizeHint().height() + 2 * qMax(0, dialog.ui->panelLayout->spacing());
	auto * okButton = dialog.ui->buttonBox->button(QDialogButtonBox::Ok);
	const auto updateOkButton = [lineEdit, okButton]()
	{
		okButton->setEnabled(!lineEdit->text().trimmed().isEmpty());
	};
	QObject::connect(lineEdit, &QLineEdit::textChanged, &dialog, updateOkButton);
	updateOkButton();

	// The constructor fixes the size before these input widgets are inserted.
	// Enlarge the desktop dialog or its centered mobile panel so the input content fits.
#ifdef VCMI_MOBILE
	QSize panelSize = dialog.ui->contentPanel->size();
	panelSize.setHeight(qMin(dialog.screen()->availableGeometry().height() - 48, panelSize.height() + addedHeight));
	dialog.ui->contentPanel->setFixedSize(panelSize);
#else
	dialog.setMinimumHeight(dialog.minimumHeight() + addedHeight);
	dialog.resize(dialog.width(), dialog.height() + addedHeight);
#endif

	QObject::connect(lineEdit, &QLineEdit::returnPressed, &dialog, [&dialog, okButton]()
	{
		if(okButton->isEnabled())
			dialog.done(QDialogButtonBox::Ok);
	});
	lineEdit->selectAll();
	lineEdit->setFocus();

	const bool result = dialog.exec() == QDialogButtonBox::Ok;
	if(accepted)
		*accepted = result;
	releaseButton(sourceButton);
	return result ? lineEdit->text().trimmed() : QString{};
}
