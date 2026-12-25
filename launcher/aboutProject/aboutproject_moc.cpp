/*
 * aboutproject_moc.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "aboutproject_moc.h"
#include "ui_aboutproject_moc.h"

#include "../mainwindow_moc.h"
#include "../updates/UpdateChecker.h"
#include "../helper.h"

#include "../../lib/GameConstants.h"
#include "../../lib/VCMIDirs.h"

AboutProjectView::AboutProjectView(QWidget * parent)
	: QWidget(parent)
	, ui(std::make_unique<Ui::AboutProjectView>())
{
	ui->setupUi(this);

	ui->lineEditUserDataDir->setText(pathToQString(VCMIDirs::get().userDataPath()));
	ui->lineEditGameDir->setText(pathToQString(boost::filesystem::absolute(VCMIDirs::get().dataPaths().front()).lexically_normal()));
	ui->lineEditSavesDir->setText(pathToQString(VCMIDirs::get().userSavePath()));
	ui->lineEditTempDir->setText(pathToQString(VCMIDirs::get().userLogsPath()));
	ui->lineEditConfigDir->setText(pathToQString(VCMIDirs::get().userConfigPath()));
	connect(ui->toolButtonAdvancedInformation, &QToolButton::toggled, this, [this](bool expanded)
	{
		ui->groupBoxDataDirectories->setVisible(expanded);
		ui->toolButtonAdvancedInformation->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
	});
#ifndef VCMI_ANDROID
	// Directories are collapsed only where they can't be opened from here
	ui->toolButtonAdvancedInformation->setChecked(true);
#endif

#ifdef VCMI_MOBILE
	ui->openGameDataDir->hide();
#ifdef VCMI_ANDROID
	ui->openUserDataDir->hide();
	ui->openSavesDir->hide();
	ui->openTempDir->hide();
	ui->openConfigDir->hide();
#endif
#endif
	ui->lineEditBuildVersion->setText(QString(GameConstants::VCMI_VERSION));
	ui->lineEditOperatingSystem->setText(QSysInfo::prettyProductName());
	const bool updateChecksEnabled = UpdateChecker::isEnabled();
	ui->updatesButton->setVisible(updateChecksEnabled);
	if(!updateChecksEnabled)
	{
		ui->gridLayoutBuild->removeWidget(ui->lineEditBuildVersion);
		ui->gridLayoutBuild->addWidget(ui->lineEditBuildVersion, 0, 1, 1, 2);
	}
	Helper::enableScrollBySwiping(ui->scrollAreaHelp);
}

AboutProjectView::~AboutProjectView() = default;

void AboutProjectView::changeEvent(QEvent *event)
{
	if(event->type() == QEvent::LanguageChange)
		ui->retranslateUi(this);

	QWidget::changeEvent(event);
}

void AboutProjectView::on_updatesButton_clicked()
{
	// result of the check is shown in the start tab
	Helper::getMainWindow()->getUpdateChecker()->check();
	Helper::getMainWindow()->switchToStartTab();
}

void AboutProjectView::on_openGameDataDir_clicked()
{
	Helper::revealDirectoryInFileBrowser(ui->lineEditGameDir->text());
}

void AboutProjectView::on_openUserDataDir_clicked()
{
	Helper::revealDirectoryInFileBrowser(ui->lineEditUserDataDir->text());
}

void AboutProjectView::on_openTempDir_clicked()
{
	Helper::revealDirectoryInFileBrowser(ui->lineEditTempDir->text());
}

void AboutProjectView::on_openSavesDir_clicked()
{
	Helper::revealDirectoryInFileBrowser(ui->lineEditSavesDir->text());
}

void AboutProjectView::on_openConfigDir_clicked()
{
	Helper::revealDirectoryInFileBrowser(ui->lineEditConfigDir->text());
}

void AboutProjectView::on_pushButtonDiscord_clicked()
{
	QDesktopServices::openUrl(QUrl("https://discord.gg/chBT42V"));
}

void AboutProjectView::on_pushButtonGithub_clicked()
{
	QDesktopServices::openUrl(QUrl("https://github.com/vcmi/vcmi"));
}

void AboutProjectView::on_pushButtonHomepage_clicked()
{
	QDesktopServices::openUrl(QUrl("https://vcmi.eu/"));
}

void AboutProjectView::on_pushButtonBugreport_clicked()
{
	QDesktopServices::openUrl(QUrl("https://github.com/vcmi/vcmi/issues"));
}
