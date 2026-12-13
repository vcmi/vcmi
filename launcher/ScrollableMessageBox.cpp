/*
 * ScrollableMessageBox.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */

#include "StdInc.h"
#include "ScrollableMessageBox.h"
#include "ui_ScrollableMessageBox.h"

#include "helper.h"

#include "../vcmiqt/MessageBox.h"

#include <QAbstractButton>

void ScrollableMessageBox::releaseButton(QAbstractButton * button)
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

QString ScrollableMessageBox::iconResource(IconType icon, const QString & customIcon)
{
	switch(icon)
	{
		case IconType::Help:
			return QStringLiteral(":/icons/about-project.png");
		case IconType::Update:
			return QStringLiteral(":/icons/mod-update.png");
		case IconType::Delete:
			return QStringLiteral(":/icons/mod-delete.png");
		case IconType::Disabled:
			return QStringLiteral(":/icons/mod-disabled.png");
		case IconType::Custom:
			return customIcon.isEmpty() ? QStringLiteral(":/icons/about-project.png") : customIcon;
	}

	return QStringLiteral(":/icons/about-project.png");
}

ScrollableMessageBox::ScrollableMessageBox(QWidget * parent, const QString & title, const QString & text, IconType icon, const QString & customIcon)
	: QDialog(parent)
	, ui(std::make_unique<Ui::ScrollableMessageBox>())
{
	ui->setupUi(this);
	Helper::enableScrollBySwiping(ui->textBrowser);
	ui->iconLabel->setPixmap(QPixmap(iconResource(icon, customIcon)));
	setWindowTitle(title);
	setWindowFlag(Qt::FramelessWindowHint, true);
	setAttribute(Qt::WA_TranslucentBackground);
	ui->titleLabel->setText(title);

#ifdef VCMI_MOBILE
	// A child overlay avoids native dialog decorations, which differ between Android
	// versions and can leave opaque corners around a translucent top-level window.
	if(parent && parent->window())
		setParent(parent->window(), Qt::Widget);
	setAttribute(Qt::WA_NoMousePropagation);
	ui->verticalLayout->setAlignment(ui->contentPanel, Qt::AlignCenter);
#endif
	ensurePolished();
	ui->contentPanel->ensurePolished();
	ui->textBrowser->ensurePolished();

	const int browserDecorationWidth = ui->textBrowser->width() - ui->textBrowser->viewport()->width();
	const int browserDecorationHeight = ui->textBrowser->height() - ui->textBrowser->viewport()->height();
	ui->textBrowser->setHtml(text);

	const QRect available = screen()->availableGeometry();
	const int availableWidth = qMax(1, available.width() - 32);
	const int maximumHeight = qMax(1, available.height() - 48);
	const int dialogWidth = qMin(520, availableWidth);

	const QMargins dialogMargins = ui->verticalLayout->contentsMargins();
	const QMargins panelMargins = ui->panelLayout->contentsMargins();
	const int panelSpacing = qMax(0, ui->panelLayout->spacing());
	const int panelFrameWidth = ui->contentPanel->frameWidth();
	const int textViewportWidth = qMax(1, dialogWidth - dialogMargins.left() - dialogMargins.right() - 2 * panelFrameWidth - panelMargins.left() - panelMargins.right() - browserDecorationWidth);

	// QTextBrowser's size hint does not account for wrapped rich text. Measure an
	// equivalent document at the real viewport width before fixing the dialog size.
	QTextDocument measurement;
	measurement.documentLayout()->setPaintDevice(ui->textBrowser->viewport());
	measurement.setDefaultFont(ui->textBrowser->document()->defaultFont());
	measurement.setDefaultStyleSheet(ui->textBrowser->document()->defaultStyleSheet());
	measurement.setDocumentMargin(ui->textBrowser->document()->documentMargin());
	measurement.setHtml(text);
	measurement.setTextWidth(textViewportWidth);

	const int documentHeight = qCeil(measurement.documentLayout()->documentSize().height());
	const int headerSpacing = qMax(0, ui->headerLayout->spacing());
	const int titleWidth = qMax(1, textViewportWidth - ui->iconLabel->maximumWidth() - ui->headerRightSpacer->sizeHint().width() - 2 * headerSpacing);
	const int titleHeight = ui->titleLabel->heightForWidth(titleWidth);
	const int headerHeight = qMax(ui->iconLabel->minimumHeight(), titleHeight);
	const int layoutChromeHeight = dialogMargins.top() + dialogMargins.bottom() + 2 * panelFrameWidth + panelMargins.top() + panelMargins.bottom() + 2 * panelSpacing + headerHeight + ui->buttonBox->sizeHint().height();
	const int dialogHeight = qMin(maximumHeight, layoutChromeHeight + documentHeight + browserDecorationHeight);

#ifdef VCMI_MOBILE
	ui->contentPanel->setFixedSize(dialogWidth, dialogHeight);
	if(parentWidget())
	{
		setGeometry(parentWidget()->rect());
		parentWidget()->installEventFilter(this);
	}
	else
		resize(dialogWidth, dialogHeight);
#else
	setFixedSize(dialogWidth, dialogHeight);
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

ScrollableMessageBox::~ScrollableMessageBox() = default;

bool ScrollableMessageBox::eventFilter(QObject * watched, QEvent * event)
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

void ScrollableMessageBox::information(QWidget * parent, const QString & title, const QString & text, IconType icon, const QString & customIcon)
{
	QPointer<QWidget> safeParent(parent);

	MessageBoxCustom::showDialog(parent, [safeParent, title, text, icon, customIcon]()
	{
		if(!safeParent)
			return;

		QPointer<QAbstractButton> sourceButton = qobject_cast<QAbstractButton *>(QApplication::focusWidget());
		releaseButton(sourceButton);

		ScrollableMessageBox dialog(safeParent, title, text, icon, customIcon);
		dialog.exec();
		releaseButton(sourceButton);
	});
}
