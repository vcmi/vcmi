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

ScrollableMessageBox::ScrollableMessageBox(QWidget * parent, const QString & title, const QString & text)
	: QDialog(parent)
	, ui(std::make_unique<Ui::ScrollableMessageBox>())
{
	ui->setupUi(this);
	Helper::enableScrollBySwiping(ui->textBrowser);
	setWindowTitle(title);
	setWindowFlag(Qt::WindowContextHelpButtonHint, false);

#ifdef VCMI_MOBILE
	setWindowFlag(Qt::FramelessWindowHint, true);
	setAttribute(Qt::WA_TranslucentBackground);
	ui->verticalLayout->setContentsMargins(0, 0, 0, 0);
	ui->titleLabel->setText(title);
	ui->titleLabel->show();
	ui->contentPanel->setStyleSheet(QStringLiteral(	"QFrame#contentPanel { background: palette(window); border: 2px solid rgba(0, 0, 0, 160); border-radius: 6px; }" ));
#endif

	ui->textBrowser->setHtml(text);

	const QRect available = screen()->availableGeometry();
	const int availableWidth = qMax(1, available.width() - 32);
	const int maximumHeight = qMax(1, available.height() - 48);
	const int dialogWidth = qMin(520, availableWidth);

	const QMargins dialogMargins = ui->verticalLayout->contentsMargins();
	const QMargins panelMargins = ui->panelLayout->contentsMargins();
	const QMargins contentMargins = ui->contentLayout->contentsMargins();
	const int browserFrameWidth = ui->textBrowser->frameWidth();
	const int contentSpacing = qMax(0, ui->contentLayout->spacing());
	const int panelSpacing = qMax(0, ui->panelLayout->spacing());
	const int textViewportWidth = qMax(1, dialogWidth - dialogMargins.left() - dialogMargins.right() - panelMargins.left() - panelMargins.right() - contentMargins.left() - contentMargins.right() - ui->iconLabel->maximumWidth() - contentSpacing - 2 * browserFrameWidth);

	QTextDocument measurement;
	measurement.documentLayout()->setPaintDevice(ui->textBrowser->viewport());
	measurement.setDefaultFont(ui->textBrowser->document()->defaultFont());
	measurement.setDefaultStyleSheet(ui->textBrowser->document()->defaultStyleSheet());
	measurement.setDocumentMargin(ui->textBrowser->document()->documentMargin());
	measurement.setHtml(text);
	measurement.setTextWidth(textViewportWidth);

	const int documentHeight = qCeil(measurement.documentLayout()->documentSize().height());
	const int visiblePanelItems = ui->titleLabel->isVisible() ? 3 : 2;
	const int panelFrameHeight = 2 * ui->contentPanel->frameWidth();
	const int layoutChromeHeight = dialogMargins.top() + dialogMargins.bottom() + panelFrameHeight + panelMargins.top() + panelMargins.bottom() + contentMargins.top() + contentMargins.bottom() + (visiblePanelItems - 1) * panelSpacing + (ui->titleLabel->isVisible() ? ui->titleLabel->sizeHint().height() : 0) + ui->buttonBox->sizeHint().height();
	const int browserDecorationHeight = 2 * browserFrameWidth;
	const int dialogHeight = qMin(maximumHeight, qMax(180, layoutChromeHeight + documentHeight + browserDecorationHeight));

	setMaximumSize(availableWidth, maximumHeight);
	resize(dialogWidth, dialogHeight);

	QRect anchorGeometry = available;
#ifndef VCMI_MOBILE
	if(parent && parent->window())
		anchorGeometry = parent->window()->frameGeometry();
#endif

	QRect dialogGeometry(QPoint(), size());
	dialogGeometry.moveCenter(anchorGeometry.center());
	const int centeredX = qBound(available.left(), dialogGeometry.left(), available.right() - width() + 1);
	const int centeredY = qBound(available.top(), dialogGeometry.top(), available.bottom() - height() + 1);
	move(centeredX, centeredY);
}

ScrollableMessageBox::~ScrollableMessageBox() = default;

void ScrollableMessageBox::information(QWidget * parent, const QString & title, const QString & text)
{
	QPointer<QWidget> safeParent(parent);

	MessageBoxCustom::showDialog(parent, [safeParent, title, text]()
	{
		if(!safeParent)
			return;

		QPointer<QAbstractButton> sourceButton = qobject_cast<QAbstractButton *>(QApplication::focusWidget());
		releaseButton(sourceButton);

		ScrollableMessageBox dialog(safeParent, title, text);
		dialog.exec();
		releaseButton(sourceButton);
	});
}
