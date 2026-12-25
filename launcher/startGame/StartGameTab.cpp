/*
 * StartGameTab.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "StartGameTab.h"
#include "ui_StartGameTab.h"

#include "../helper.h"
#include "../mainwindow_moc.h"
#include "../main.h"
#include "../scrollindicatorcontroller.h"
#include "../EnhancedMessageBox.h"
#include "../updates/UpdateChecker.h"
#ifdef VCMI_IOS
#include "../../ios/iOS_utils.h"
#endif

#include "../modManager/cmodlistview_moc.h"
#include "../modManager/hdextractor.h"

#include "../../lib/filesystem/Filesystem.h"
#include "../../lib/GameConstants.h"
#include "../../lib/VCMIDirs.h"
#include "../../vcmiqt/MessageBox.h"
#include "../../vcmiqt/convpathqstring.h"

#include <QTimer>

void StartGameTab::changeEvent(QEvent *event)
{
	if(event->type() == QEvent::LanguageChange)
	{
		ui->retranslateUi(this);
		refreshState();
	}

	QWidget::changeEvent(event);
}

bool StartGameTab::eventFilter(QObject * watched, QEvent * event)
{
	if(watched == ui->groupBoxModPreset && event->type() == QEvent::Resize)
		updatePresetManagementLayout();
	return QWidget::eventFilter(watched, event);
}

void StartGameTab::updatePresetManagementLayout()
{
	// Checked without letting the buttons widen the page
	const bool buttonsFit = ui->widgetPresetManagement->minimumSizeHint().width() <= ui->verticalLayoutModPreset->contentsRect().width();
	ui->widgetPresetManagement->setVisible(buttonsFit);
	ui->buttonPresetManage->setVisible(!buttonsFit);
}

StartGameTab::StartGameTab(QWidget * parent)
	: QWidget(parent)
	, ui(new Ui::StartGameTab)
{
	ui->setupUi(this);

	Helper::enableScrollBySwiping(ui->scrollAreaGamePage);
	ScrollIndicatorController::install(ui->scrollAreaGamePage);

	ui->groupBoxModPreset->installEventFilter(this);
	auto * presetMenu = new QMenu(ui->buttonPresetManage);
	ui->buttonPresetManage->setMenu(presetMenu);
	// Menu entries follow the buttons, so a hidden or disabled action is hidden or disabled in the menu too
	connect(presetMenu, &QMenu::aboutToShow, this, [this, presetMenu]()
	{
		presetMenu->clear();
		for(auto * button : {ui->buttonPresetRename, ui->buttonPresetDelete, ui->buttonPresetImport, ui->buttonPresetExport})
		{
			if(button->isHidden())
				continue;
			auto * action = presetMenu->addAction(button->icon(), button->text(), button, &QPushButton::click);
			action->setEnabled(button->isEnabled());
		}
	});

#ifdef VCMI_MOBILE
	for(auto * button : findChildren<QAbstractButton *>())
		button->setMinimumHeight(36);
	ui->comboBoxModPresets->setMinimumHeight(36);
#endif

	connect(Helper::getMainWindow()->getModView(), &CModListView::importStateChanged, this, &StartGameTab::refreshGameData);

	refreshState();

	ui->buttonGameResume->setVisible(false); // TODO: implement

#ifndef ENABLE_EDITOR
	ui->buttonGameEditor->hide();
#elif defined(VCMI_IOS)
	if(!iOS_utils::isIPad())
		ui->buttonGameEditor->hide();
#endif

	if (settings["launcher"]["trackClipboardState"].Bool())
	{
		auto clipboard = QGuiApplication::clipboard();
		connect(clipboard, SIGNAL(dataChanged()), this, SLOT(clipboardDataChanged()));
	}

	connect(Helper::getMainWindow()->getUpdateChecker(), &UpdateChecker::stateChanged, this, &StartGameTab::refreshUpdateStatus);
}

void StartGameTab::clipboardDataChanged()
{
	auto clipboard = QGuiApplication::clipboard();
	QString clipboardText = clipboard->text().trimmed();

	if (clipboardText.isEmpty())
	{
		ui->buttonPresetImport->setEnabled(false);
	}
	else
	{
		// this *may* be json, try parsing it
		if (clipboardText.startsWith('{'))
		{
			QByteArray presetBytes(clipboardText.toUtf8());
			const JsonNode presetJson(reinterpret_cast<const std::byte*>(presetBytes.data()), presetBytes.size(), "preset in clipboard");
			bool presetValid = !presetJson["name"].String().empty() && !presetJson["mods"].Vector().empty();

			ui->buttonPresetImport->setEnabled(presetValid);
		}
		else
			ui->buttonPresetImport->setEnabled(false);
	}
}

StartGameTab::~StartGameTab()
{
	delete ui;
}

void StartGameTab::refreshState()
{
	bool demoActive = CModListView::isDemoDataPresent();

	refreshGameData();
	refreshUpdateStatus();
	refreshTranslation(Helper::getMainWindow()->getTranslationStatus());

	if (!demoActive)
		refreshMods();

	refreshPresets();

	if (settings["launcher"]["trackClipboardState"].Bool())
		clipboardDataChanged();
}

void StartGameTab::refreshPresets()
{
	QSignalBlocker blocker(ui->comboBoxModPresets);

	QStringList allPresets = Helper::getMainWindow()->getModView()->getAllPresets();
	ui->comboBoxModPresets->clear();
	ui->comboBoxModPresets->addItems(allPresets);
	ui->comboBoxModPresets->setCurrentText(Helper::getMainWindow()->getModView()->getActivePreset());
	ui->buttonPresetDelete->setVisible(allPresets.size() > 1);
	updatePresetManagementLayout();
	ui->labelLaunchSummary->setText(tr("Mod preset: %1").arg(ui->comboBoxModPresets->currentText()));
}

void StartGameTab::refreshGameData()
{
	const bool demoDataPresent = CModListView::isDemoDataPresent();
	const bool mergedDemoDataPresent = CModListView::isMergedDemoDataPresent();
	const bool anyDemoDataPresent = demoDataPresent || mergedDemoDataPresent;
	const bool importing = Helper::getMainWindow()->getModView()->isImportInProgress();

	ui->buttonGameStart->setEnabled(!importing);
	ui->buttonInstallGame->setVisible(anyDemoDataPresent);
	ui->buttonInstallGame->setEnabled(!importing);
	ui->buttonGameDataHelp->setVisible(anyDemoDataPresent);
#ifdef ENABLE_EDITOR
	ui->buttonGameEditor->setEnabled(!demoDataPresent && !importing);
#endif

	if (demoDataPresent)
	{
		ui->labelGameDataStatus->setText(tr("Demo data"));
		ui->labelGameDataStatus->show();
		ui->labelGameDataStatusIcon->setPixmap(QPixmap(QStringLiteral(":/icons/dialog-information.png")));
		ui->labelGameDataStatusIcon->show();
		ui->labelGameDataDescription->setText(tr("Install the full game to access all content."));
		ui->labelGameDataDescription->show();
		for (QWidget * child : ui->widgetGameDataContents->findChildren<QWidget*>())
			child->setVisible(child == ui->buttonInstallGame);
		return;
	}

	ui->buttonImportFiles->show();
	ui->buttonHelpImportFiles->show();

	// Some players are using pirated version of the game with some of the files missing
	// leading to broken town hall menu (and possibly other dialogs)
	// Provide diagnostics to indicate problem with chair-monitor adaptor layer and not with VCMI
	static constexpr std::array potentiallyMissingFiles = {
		"Data/TpThBkDg.bmp",
		"Data/TpThBkFr.bmp",
		"Data/TpThBkIn.bmp",
		"Data/TpThBkNc.bmp",
		"Data/TpThBkSt.bmp",
		"Data/TpThBRrm.bmp",
		"Data/TpThBkCs.bmp",
		"Data/TpThBkRm.bmp",
		"Data/TpThBkTw.bmp",
	};

	// Some players for some reason don't have AB expansion campaign files
	static constexpr std::array armaggedonBladeCampaigns = {
		"DATA/AB",
		"DATA/BLOOD",
		"DATA/SLAYER",
		"DATA/FESTIVAL",
		"DATA/FIRE",
		"DATA/FOOL",
	};

	bool missingSoundtrack = !anyDemoDataPresent && !CResourceHandler::get()->existsResource(AudioPath::builtin("Music/MainMenu"));
	bool missingVideoFiles = !anyDemoDataPresent && !CResourceHandler::get()->existsResource(VideoPath::builtin("Video/H3Intro")) && !CResourceHandler::get()->existsResource(ResourcePath("Video/H3Intro", EResType::VIDEO_LOW_QUALITY));
	bool missingGameFiles = false;
	bool missingCampaigns = false;

	if(!anyDemoDataPresent)
	{
		for (const auto & filename : potentiallyMissingFiles)
			missingGameFiles |= !CResourceHandler::get()->existsResource(ImagePath::builtin(filename));

		for (const auto & filename : armaggedonBladeCampaigns)
			missingCampaigns |= !CResourceHandler::get()->existsResource(ResourcePath(filename, EResType::CAMPAIGN));
	}

	struct GameDataProblem
	{
		bool missing;
		QLabel * label;
		QPushButton * helpButton;
	};
	const GameDataProblem problems[] = {
		{missingSoundtrack, ui->labelMissingSoundtrack, ui->buttonMissingSoundtrackHelp},
		{missingVideoFiles, ui->labelMissingVideo, ui->buttonMissingVideoHelp},
		{missingGameFiles, ui->labelMissingFiles, ui->buttonMissingFilesHelp},
		{missingCampaigns, ui->labelMissingCampaigns, ui->buttonMissingCampaignsHelp},
	};

	missingGameData.clear();
	for(const auto & problem : problems)
		if(problem.missing)
			missingGameData.push_back(problem.label);

#ifdef VCMI_MOBILE
	// Not enough room for a row per problem: the status names them, its help button explains them
	constexpr bool listProblemsInline = false;
#else
	constexpr bool listProblemsInline = true;
#endif

	const bool showStatus = mergedDemoDataPresent || !missingGameData.empty();
	ui->labelGameDataStatus->setVisible(showStatus);
	ui->labelGameDataStatusIcon->setVisible(showStatus);
	ui->buttonGameDataHelp->setVisible(mergedDemoDataPresent || (!listProblemsInline && !missingGameData.empty()));
	if(mergedDemoDataPresent)
	{
		// A supported setup rather than a problem
		ui->labelGameDataStatusIcon->setPixmap(QPixmap(QStringLiteral(":/icons/dialog-information.png")));
		ui->labelGameDataStatus->setText(tr("Merged demo data"));
	}
	else if(!missingGameData.empty())
	{
		ui->labelGameDataStatusIcon->setPixmap(QPixmap(QStringLiteral(":/icons/dialog-warning.png")));
		ui->labelGameDataStatus->setText(missingGameData.size() == 1 ? missingGameData.front()->text() : tr("%n game data problems", "", missingGameData.size()));
	}

	QString gameDataDescription = tr("All required game data is available. You can update your mods or import additional files if needed.");
	if(mergedDemoDataPresent)
		gameDataDescription = tr("Install the full game to access all content.");
	else if(!missingGameData.empty())
		gameDataDescription = tr("Some game data is missing or unavailable.");
	ui->labelGameDataDescription->setText(gameDataDescription);
	ui->labelGameDataDescription->setVisible(listProblemsInline || mergedDemoDataPresent);

	for(const auto & problem : problems)
	{
		problem.label->setVisible(listProblemsInline && problem.missing);
		problem.helpButton->setVisible(listProblemsInline && problem.missing);
	}
}

void StartGameTab::refreshTranslation(ETranslationStatus status)
{
	const QString preferredLanguage = QString::fromStdString(settings["general"]["language"].String());
	auto * modView = Helper::getMainWindow()->getModView();
	const bool canInstall = status == ETranslationStatus::NOT_INSTALLED || (status == ETranslationStatus::NATIVE_LANGUAGE && !modView->getTranslationModName(preferredLanguage).isEmpty());
	ui->buttonInstallTranslation->setVisible(canInstall);
	ui->buttonInstallTranslationHelp->setVisible(canInstall);

	ui->buttonActivateTranslation->setVisible(status == ETranslationStatus::DISABLED);
	ui->buttonActivateTranslationHelp->setVisible(status == ETranslationStatus::DISABLED);
}

void StartGameTab::refreshMods()
{
	constexpr int chroniclesCount = 8;
	const bool demoDataPresent = CModListView::isAnyDemoDataPresent();
	QStringList updateableMods = Helper::getMainWindow()->getModView()->getUpdateableMods();
	QStringList chroniclesMods = Helper::getMainWindow()->getModView()->getInstalledChronicles();

	ui->buttonUpdateMods->setText(tr("Update %n mods", "", updateableMods.size()));
	ui->buttonUpdateMods->setVisible(!updateableMods.empty());
	ui->buttonUpdateModsHelp->setVisible(!updateableMods.empty());

	ui->labelChronicles->setText(tr("<b>Heroes Chronicles</b><br/>Installed chapters: %n/%1", "", chroniclesMods.size()).arg(chroniclesCount));
	ui->labelChronicles->setVisible(!demoDataPresent && chroniclesMods.size() != chroniclesCount);
	ui->buttonChroniclesHelp->setVisible(!demoDataPresent && chroniclesMods.size() != chroniclesCount);

#ifdef VCMI_MOBILE
	const bool canInstallHD = false; // TODO: HD import on Android and iOS
#else
	const bool canInstallHD = !Helper::getMainWindow()->getModView()->isInstalledHd();
#endif
	ui->buttonInstallHdEdition->setVisible(!demoDataPresent && canInstallHD);
	ui->buttonInstallHdEditionHelp->setVisible(!demoDataPresent && canInstallHD);
}

void StartGameTab::refreshUpdateStatus()
{
	const UpdateChecker * checker = Helper::getMainWindow()->getUpdateChecker();

	ui->labelTitleEngine->setText(QString(GameConstants::VCMI_PROJECT_NAME_VERSIONED));
	ui->buttonUpdateCheck->setVisible(checker->getState() != EUpdateCheckState::DISABLED);
	ui->buttonUpdateCheck->setEnabled(checker->getState() != EUpdateCheckState::CHECKING);
	ui->buttonUpdateAvailable->setVisible(checker->getState() == EUpdateCheckState::UPDATE_AVAILABLE);
	ui->labelUpdateStatus->hide();
	ui->buttonUpdateStatusHelp->setVisible(checker->getState() == EUpdateCheckState::FAILED);

	switch(checker->getState())
	{
		case EUpdateCheckState::DISABLED:
		case EUpdateCheckState::NOT_CHECKED:
			break;
		case EUpdateCheckState::CHECKING:
			ui->labelUpdateStatus->setText(tr("Searching for updates..."));
			ui->labelUpdateStatus->show();
			break;
		case EUpdateCheckState::FAILED:
			ui->labelUpdateStatus->setText(tr("Could not check for updates"));
			ui->labelUpdateStatus->show();
			break;
		case EUpdateCheckState::NO_UPDATE:
			ui->labelUpdateStatus->setText(tr("You are using the latest version"));
			ui->labelUpdateStatus->show();
			break;
		case EUpdateCheckState::UPDATE_AVAILABLE:
			ui->buttonUpdateAvailable->setText(tr("View update %1").arg(checker->getUpdate().version));
			break;
	}
}

void StartGameTab::on_buttonGameStart_clicked()
{
	Helper::getMainWindow()->hide();
	startGame({});
}

void StartGameTab::on_buttonUpdateCheck_clicked()
{
	Helper::getMainWindow()->getUpdateChecker()->check();
}

void StartGameTab::on_buttonUpdateAvailable_clicked()
{
	Helper::getMainWindow()->switchToUpdateTab();
}

void StartGameTab::on_buttonUpdateStatusHelp_clicked()
{
	QString message = tr("<p>VCMI could not check for updates.</p>"
		"<p>Check your internet connection and try again. If the problem continues, the update server may be temporarily unavailable.</p>");
	const QString details = Helper::getMainWindow()->getUpdateChecker()->getErrorMessage();
	if(!details.isEmpty())
		message += tr("<p><b>Technical details</b></p>") + Qt::convertFromPlainText(details, Qt::WhiteSpaceNormal);
	EnhancedMessageBox::show(this, ui->labelUpdateStatus->text(), message, EnhancedMessageBox::IconType::Error);
}

void StartGameTab::on_buttonGameEditor_clicked()
{
	auto mainWindow = Helper::getMainWindow();
	mainWindow->hide();
	startEditor({}, mainWindow);
}

QStringList StartGameTab::selectImportFiles()
{
#ifndef VCMI_MOBILE
	QString filter =
		tr("All supported files") + " (*.h3m *.vmap *.h3c *.vcmp *.vsgm1 *.zip *.json *.exe);;" +
		tr("Maps") + " (*.h3m *.vmap);;" +
		tr("Campaigns") + " (*.h3c *.vcmp);;" +
		tr("Saves") + " (*.vsgm1);;" +
		tr("Configs") + " (*.json);;" +
		tr("Mods") + " (*.zip);;" +
		tr("Heroes Chronicles") + " (*.exe)";
#else
	// Workaround for sometimes incorrect MIME types for some extensions (e.g. EXE)
	QString filter = tr("All files (*.*)");
#endif
	return QFileDialog::getOpenFileNames(
		this,
		tr("Select files to import (Configs, Mods, Saves, Maps, Campaigns, Heroes Chronicles installers)..."),
		QDir::homePath(),
		filter);
}

void StartGameTab::on_buttonInstallGame_clicked()
{
	const auto result = EnhancedMessageBox::showModal(
		this,
		tr("Install Heroes III"),
		tr("VCMI will reopen the game data import page so you can replace the demo with Heroes III Complete or Shadow of Death. Your current demo will remain available until full game data is imported.\n\nDo you want to continue?"), EnhancedMessageBox::IconType::Help,
		QDialogButtonBox::Yes | QDialogButtonBox::No,
		QDialogButtonBox::No
	);

	if (result != QDialogButtonBox::Yes)
		return;

	Helper::getMainWindow()->enterSetup(true);
}

QStringList StartGameTab::stageUnreadableFiles(const QStringList & files)
{
	QStringList preparedFiles;
	preparedFiles.reserve(files.size());

	QDir userDataDir(pathToQString(VCMIDirs::get().userDataPath()));
	const QString importCachePath = userDataDir.filePath("tmp/import-cache");

	QDir importCacheDir(importCachePath);
	if(importCacheDir.exists() && !importCacheDir.removeRecursively())
		logGlobal->warn("Failed to cleanup import cache dir: %s", importCachePath.toStdString());

	userDataDir.mkpath("tmp/import-cache");
	importCacheDir.setPath(importCachePath);

	auto * modView = Helper::getMainWindow()->getModView();
	modView->showExternalProgress(tr("Preparing selected files for import..."), 0, files.size());

	for(int index = 0; index < files.size(); ++index)
	{
		const QString file = files[index];
		const QString progressText = files.size() > 1
			? tr("Preparing selected files for import... %1/%2").arg(index + 1).arg(files.size())
			: tr("Preparing selected files for import...");
		modView->showExternalProgress(progressText, index, files.size());
		qApp->processEvents();

		if(Helper::getRealPath(file).endsWith(".zip", Qt::CaseInsensitive))
		{
			preparedFiles << file;
			continue;
		}

		QString importPath = file;
		QFile sourceFile(file);
		if(!sourceFile.open(QIODevice::ReadOnly))
		{
			QString baseName = QFileInfo(Helper::getRealPath(file)).fileName();
			if(baseName.isEmpty())
				baseName = QStringLiteral("import_%1").arg(index + 1);

			QString stagedPath = importCacheDir.filePath(QStringLiteral("%1_%2").arg(index + 1).arg(baseName));
			int duplicateIndex = 1;
			while(QFileInfo::exists(stagedPath))
			{
				stagedPath = importCacheDir.filePath(QStringLiteral("%1_%2_%3").arg(index + 1).arg(duplicateIndex).arg(baseName));
				duplicateIndex++;
			}

			if(!Helper::performNativeCopy(file, stagedPath))
			{
				EnhancedMessageBox::showModal(this, tr("Import failed"), tr("Failed to prepare file for import: %1").arg(Helper::getRealPath(file)), EnhancedMessageBox::IconType::Warning);
				continue;
			}
			importPath = stagedPath;
		}

		preparedFiles << importPath;
	}

	modView->showExternalProgress(tr("Preparing selected files for import..."), files.size(), files.size());
	modView->hideExternalProgress();
	return preparedFiles;
}

void StartGameTab::importPreparedFiles(const QStringList & files)
{
	QStringList chroniclesInstallers;

	for(const auto & file : files)
	{
		logGlobal->info("Importing file %s", file.toStdString());
		if(file.endsWith(".exe", Qt::CaseInsensitive))
			chroniclesInstallers.push_back(file);
		else
			Helper::getMainWindow()->manualInstallFile(file);
	}

	if(!chroniclesInstallers.empty())
	{
		Helper::getMainWindow()->getModView()->installFiles(chroniclesInstallers);
	}
}

void StartGameTab::on_buttonImportFiles_clicked()
{
	const auto & importFunctor = [this]
	{
		QStringList files = selectImportFiles();
		if(files.isEmpty())
			return;

		importPreparedFiles(stageUnreadableFiles(files));
	};

	// iOS can't display modal dialogs when called directly on button press
	// https://bugreports.qt.io/browse/QTBUG-98651
	MessageBoxCustom::showDialog(this, importFunctor);
}

void StartGameTab::on_buttonInstallTranslation_clicked()
{
	auto * mainWindow = Helper::getMainWindow();
	auto * modView = mainWindow->getModView();
	const QString preferredLanguage = QString::fromStdString(settings["general"]["language"].String());
	const QString modName = modView->getTranslationModName(preferredLanguage);
	if(modName.isEmpty() || modView->isModInstalled(modName))
		return;

	mainWindow->switchToModsTab();
	modView->doInstallMod(modName);
}

void StartGameTab::on_buttonActivateTranslation_clicked()
{
	QString preferredlanguage = QString::fromStdString(settings["general"]["language"].String());
	QString modName = Helper::getMainWindow()->getModView()->getTranslationModName(preferredlanguage);
	auto * modView = Helper::getMainWindow()->getModView();
	modView->enableModByName(modName);

	if(modView->isModEnabled(modName))
		refreshState();
}

void StartGameTab::on_buttonUpdateMods_clicked()
{
	QStringList updateableMods = Helper::getMainWindow()->getModView()->getUpdateableMods();

	Helper::getMainWindow()->switchToModsTab();

	for (const auto & modName : updateableMods)
		Helper::getMainWindow()->getModView()->doUpdateMod(modName);
}

void StartGameTab::on_buttonGameDataHelp_clicked()
{
	if(!CModListView::isAnyDemoDataPresent())
	{
		QString message;
		for(const auto * label : missingGameData)
			message += QStringLiteral("<h4>%1</h4>").arg(label->text().toHtmlEscaped()) + missingGameDataMessage(label);
		EnhancedMessageBox::show(this, ui->labelGameDataStatus->text(), message, EnhancedMessageBox::IconType::Warning);
		return;
	}

	if(CModListView::isMergedDemoDataPresent())
	{
		const QString message = tr(
			"<p>Merged demo data combines the official Windows demo released on March 10, 1999, based on Heroes of Might and Magic III: The Restoration of Erathia, "
			"with the official Mac demo of Heroes of Might and Magic III Complete released on January 12, 2001 to provide broader VCMI compatibility.</p>"
			"<p><b>Available content</b></p>"
			"<ul>"
			"<li>One single‑player scenario: <b>Dead and Buried</b></li>"
			"<li>The map editor is available</li>"
			"<li>Mods can be installed and enabled</li>"
			"<li>Multiplayer is available</li>"
			"</ul>"
			"<p><b>Limitations</b></p>"
			"<p>This is still a limited demo data set rather than the complete Heroes III game. Other maps, campaigns and some mods may require files that are not included and may not work correctly.</p>"
			"<p>The <b>Heroes III Demo Support</b> mod must remain enabled.</p>"
			"<p>You can install the full version later by selecting <b>Install full game</b> and importing Heroes III Complete or Shadow of Death. You do not need to reinstall VCMI.</p>"
		);

		EnhancedMessageBox::show(this, tr("Merged demo data"), message, EnhancedMessageBox::IconType::Help);
		return;
	}

	const QString message = tr(
		"<p>The free demo lets you try VCMI without owning the full version of Heroes III. "
		"It uses the official Linux demo released by Loki Software on January 26, 2000 and is based on Heroes of Might and Magic III: The Restoration of Erathia.</p>"
		"<p><b>Available content</b></p>"
		"<ul>"
		"<li>One single‑player scenario: <b>Dead and Buried</b></li>"
		"</ul>"
		"<p><b>Limitations</b></p>"
		"<ul>"
		"<li>No other maps or campaigns are available</li>"
		"<li>The map editor is not available</li>"
		"<li>Multiplayer is not available</li>"
		"<li>High scores are not recorded</li>"
		"</ul>"
		"<p>You can replace the demo data later by importing Heroes III Complete or Shadow of Death. "
		"You do not need to reinstall VCMI.</p>"
	);

	EnhancedMessageBox::show(this, tr("Free demo"), message, EnhancedMessageBox::IconType::Help);
}

void StartGameTab::on_buttonHelpImportFiles_clicked()
{
	QString message = tr(
		"<p>Import additional content and configuration into VCMI.</p>"
		"<p><b>Supported files</b></p>"
		"<ul>"
		"<li>Maps: <code>.h3m</code>, <code>.vmap</code></li>"
		"<li>Campaigns: <code>.h3c</code>, <code>.vcmp</code></li>"
		"<li>Heroes Chronicles GOG installers: <code>.exe</code></li>"
		"<li>Mod packages and exported save archives: <code>.zip</code></li>"
		"<li>Saved games: <code>.vsgm1</code></li>"
		"<li>Configuration files: <code>.json</code></li>"
		"</ul>"
		"<p>You can select multiple files at once.</p>"
	);

	EnhancedMessageBox::show(this, ui->buttonImportFiles->text(), message, EnhancedMessageBox::IconType::Custom, QStringLiteral(":/icons/import-files.png"));
}

void StartGameTab::on_buttonInstallTranslationHelp_clicked()
{
	QString message = tr(
		"Your Heroes III version uses different language. "
		"VCMI provides translations of the game into various languages that you can use. "
		"Use this option to automatically install such translation to your language."
	);
	if(Helper::getMainWindow()->getTranslationStatus() == ETranslationStatus::NATIVE_LANGUAGE)
		message = tr(
			"<p>VCMI detected that your Heroes III data is already in your selected language. You can play using the original game texts.</p>"
			"<p>The optional translation mod corrects existing texts and translates additional content that may still appear in another language.</p>"
			"<p>Select <b>Install Translation</b> to download and install the language pack.</p>"
		);
	EnhancedMessageBox::show(this, ui->buttonInstallTranslation->text(), message, EnhancedMessageBox::IconType::Help);
}

void StartGameTab::on_buttonActivateTranslationHelp_clicked()
{
	QString message = tr(
		"<p>The language pack for your selected language is installed, but currently disabled.</p>"
		"<p>The game can still be started without it, but parts of the interface, campaigns or other content may remain untranslated or use a different language. This can significantly reduce your enjoyment of the game.</p>"
		"<p>Select <b>Activate Translation</b> to enable the installed language pack.</p>"
	);

	EnhancedMessageBox::show(this, ui->buttonActivateTranslation->text(), message, EnhancedMessageBox::IconType::Help);
}

void StartGameTab::on_buttonUpdateModsHelp_clicked()
{
	QString message = tr(
		"<p>Updates are available for one or more installed mods.</p>"
		"<p>Select <b>Update mods</b> to install all available mod updates.</p>"
		"<p><b>Save compatibility</b></p>"
		"<p>A mod update may not be compatible with saved games created with an older version. "
		"Consider finishing ongoing games before updating their mods.</p>"
		);

	EnhancedMessageBox::show(this, ui->buttonUpdateMods->text(), message, EnhancedMessageBox::IconType::Information);
}

void StartGameTab::on_buttonChroniclesHelp_clicked()
{
	constexpr int chroniclesCount = 8;
	const int installedCount = Helper::getMainWindow()->getModView()->getInstalledChronicles().size();
	QString message = tr(
		"<p>Heroes Chronicles is optional content and is not required to play VCMI.</p>"
		"<p><b>Installed chapters:</b> %1 of %2</p>"
		"<p><b>Recommended for all eight chapters</b></p>"
		"<p>If you own every chapter, download the "
		"<a href=\"https://www.gog.com/downloads/heroes_chronicles_all_chapters/en1installer0\">Heroes Chronicles all‑in‑one installer</a>. "
		"The link works when you are signed in to GOG.com in your web browser.</p>"
		"<p><b>Installing individual chapters</b></p>"
		"<ol>"
		"<li>Download the GOG offline backup installer for each chapter you own.</li>"
		"<li>Select <b>Import files</b>.</li>"
		"<li>Select one or more downloaded <code>.exe</code> installers.</li>"
		"</ol>"
		"<p>VCMI will import each selected chapter and install it as a custom campaign. "
		"You can return later and import any remaining chapters.</p>"
	).arg(installedCount).arg(chroniclesCount);

	EnhancedMessageBox::show(this, tr("Heroes Chronicles"), message, EnhancedMessageBox::IconType::Help);
}

QString StartGameTab::missingGameDataMessage(const QLabel * label) const
{
	if(label == ui->labelMissingSoundtrack)
		return tr(
			"<p>Heroes III music files were not found.</p>"
			"<p>You can continue playing, but music will not be available.</p>"
			"<p><b>How to restore music</b></p>"
			"<p>Re‑import data from a complete Heroes III installation or manually copy the missing <code>.mp3</code> files into the VCMI data directory.</p>"
		);
	if(label == ui->labelMissingVideo)
		return tr(
			"<p>VCMI could not find or read the required Heroes III video content. "
			"The <code>VIDEO.VID</code> file may be missing, incomplete or corrupted.</p>"
			"<p>You can continue playing, but in‑game cinematics will not be available.</p>"
			"<p><b>How to restore videos</b></p>"
			"<p>Re‑import data from a complete Heroes III installation or manually copy a valid <code>VIDEO.VID</code> file into the VCMI data directory.</p>"
			);
	if(label == ui->labelMissingFiles)
		return tr(
			"<p>Some required Heroes III data files are missing, unsupported or corrupted.</p>"
			"<p>VCMI may not start correctly and could crash during gameplay.</p>"
			"<p><b>How to fix the problem</b></p>"
			"<p>Import the game data again from one of these supported editions:</p>"
			"<ul>"
			"<li>Heroes of Might and Magic III: Complete</li>"
			"<li>Heroes of Might and Magic III: The Shadow of Death</li>"
			"</ul>"
			"<p>The GOG version of Heroes III Complete is supported. "
			"Heroes III HD Edition cannot provide the required base game data.</p>"
		);
	if(label == ui->labelMissingCampaigns)
		return tr(
			"<p>The Armageddon's Blade campaign files were not found.</p>"
			"<p>VCMI will continue to work normally, but the Armageddon's Blade campaigns will not be available.</p>"
			"<p><b>How to restore the campaigns</b></p>"
			"<p>Re‑import data from Heroes III Complete or manually copy the missing campaign files from a complete Heroes III installation into the VCMI data directory.</p>"
		);
	return {};
}

void StartGameTab::on_buttonMissingSoundtrackHelp_clicked()
{
	EnhancedMessageBox::show(this, ui->labelMissingSoundtrack->text(), missingGameDataMessage(ui->labelMissingSoundtrack), EnhancedMessageBox::IconType::Help);
}

void StartGameTab::on_buttonMissingVideoHelp_clicked()
{
	EnhancedMessageBox::show(this, ui->labelMissingVideo->text(), missingGameDataMessage(ui->labelMissingVideo), EnhancedMessageBox::IconType::Help);
}

void StartGameTab::on_buttonMissingFilesHelp_clicked()
{
	EnhancedMessageBox::show(this, ui->labelMissingFiles->text(), missingGameDataMessage(ui->labelMissingFiles), EnhancedMessageBox::IconType::Help);
}

void StartGameTab::on_buttonMissingCampaignsHelp_clicked()
{
	EnhancedMessageBox::show(this, ui->labelMissingCampaigns->text(), missingGameDataMessage(ui->labelMissingCampaigns), EnhancedMessageBox::IconType::Help);
}

void StartGameTab::on_buttonInstallHdEditionHelp_clicked()
{
	QString message = tr(
		"<p>VCMI can use graphical assets from Heroes III HD Edition on Steam to improve image quality.</p>"
		"<p><b>Get Heroes III HD Edition</b></p>"
		"<p>If you do not own it, you can <a href=\"https://store.steampowered.com/app/297000/Heroes_of_Might_Magic_III_HD_Edition/\">buy Heroes of Might &amp; Magic III - HD Edition on Steam</a>.</p>"
		"<p><b>How to install HD assets</b></p>"
		"<ol>"
		"<li>Select <b>Install HD Edition</b>.</li>"
		"<li>Choose the Heroes III HD Edition installation folder.</li>"
		"<li>After importing the files, set the upscaling filter to <code>x2</code> or higher.</li>"
		"</ol>"
		"<p>Heroes III HD Edition provides only optional graphical assets. "
		"It cannot replace the required Heroes III Complete or Shadow of Death game data.</p>"
	);
	EnhancedMessageBox::show(this, ui->buttonInstallHdEdition->text(), message, EnhancedMessageBox::IconType::Custom, QStringLiteral(":/icons/community-steam.png"));
}

void StartGameTab::on_buttonInstallHdEdition_clicked()
{
	HdExtractor extractor(this);
	extractor.installHd();

	QString modName = "hd-edition";
	auto modView = Helper::getMainWindow()->getModView();

	modView->reload(modName);
	if (modView->isModInstalled(modName))
	{
		modView->enableModByName(modName);
		refreshState();
	}
}

void StartGameTab::on_buttonPresetExport_clicked()
{
	JsonNode presetJson = Helper::getMainWindow()->getModView()->exportCurrentPreset();
	QString presetString = QString::fromStdString(presetJson.toCompactString());
	QGuiApplication::clipboard()->setText(presetString);

	auto * button = ui->buttonPresetExport;
	const QString originalText = button->text();
	const QIcon originalIcon = button->icon();

	button->setText(tr("Copied to clipboard"));
	button->setIcon(QIcon(QStringLiteral(":/icons/mod-enabled.png")));
	button->setEnabled(false);

	QTimer::singleShot(1500, button, [button, originalText, originalIcon]()
	{
		button->setText(originalText);
		button->setIcon(originalIcon);
		button->setEnabled(true);
	});
}

void StartGameTab::on_buttonPresetImport_clicked()
{
	QString presetString = QGuiApplication::clipboard()->text();

	if (!presetString.startsWith("{"))
	{
		EnhancedMessageBox::show(this, tr("Preset import failed"), tr("Failed to import preset - data in clipboard does not look like a mod preset!"), EnhancedMessageBox::IconType::Information);
		return;
	}

	QByteArray presetBytes(presetString.toUtf8());
	JsonNode presetJson(reinterpret_cast<const std::byte*>(presetBytes.data()), presetBytes.size(), "imported preset");

	if (presetJson["name"].String().empty() || presetJson["mods"].Vector().empty())
	{
		EnhancedMessageBox::show(this, tr("Preset import failed"), tr("Failed to import preset - data in clipboard does not look like a mod preset!"), EnhancedMessageBox::IconType::Information);
		return;
	}

	if(Helper::getMainWindow()->getModView()->importPreset(presetJson))
		Helper::getMainWindow()->switchToModsTab();
	refreshPresets();
}

void StartGameTab::on_buttonPresetNew_clicked()
{
	const auto & functor = [this](){
		bool ok;
		QString presetName = EnhancedMessageBox::getText(
			this,
			ui->buttonPresetNew->text(),
			tr("Enter a name for the new preset:"),
			QString(),
			&ok,
			QStringLiteral(":/icons/preset-new.png"));

		if (ok && !presetName.isEmpty())
		{
			Helper::getMainWindow()->getModView()->createNewPreset(presetName);
			Helper::getMainWindow()->getModView()->activatePreset(presetName);
			refreshPresets();
		}
	};
	MessageBoxCustom::showDialog(this, functor);
}

void StartGameTab::on_buttonPresetDelete_clicked()
{
	QString activePresetBefore = Helper::getMainWindow()->getModView()->getActivePreset();
	QStringList allPresets = Helper::getMainWindow()->getModView()->getAllPresets();

	allPresets.removeAll(activePresetBefore);
	if(allPresets.empty())
		return;

	const auto result = EnhancedMessageBox::showModal(
		this,
		tr("Delete preset"),
		tr("Are you sure you want to delete preset '%1'?").arg(activePresetBefore), EnhancedMessageBox::IconType::Warning,
		QDialogButtonBox::Yes | QDialogButtonBox::No,
		QDialogButtonBox::No);
	if(result != QDialogButtonBox::Yes)
		return;

	Helper::getMainWindow()->getModView()->activatePreset(allPresets.front());
	Helper::getMainWindow()->getModView()->deletePreset(activePresetBefore);
	refreshPresets();
}

void StartGameTab::on_comboBoxModPresets_currentTextChanged(const QString &presetName)
{
	if(presetName.isEmpty())
		return;

	Helper::getMainWindow()->getModView()->activatePreset(presetName);
	ui->labelLaunchSummary->setText(tr("Mod preset: %1").arg(presetName));
}

void StartGameTab::on_buttonPresetRename_clicked()
{
	const auto & functor = [this](){
		QString currentName = Helper::getMainWindow()->getModView()->getActivePreset();

		bool ok;
		QString newName = EnhancedMessageBox::getText(
			this,
			ui->buttonPresetRename->text(),
			tr("Enter a new name for preset '%1':").arg(currentName),
			currentName,
			&ok,
			QStringLiteral(":/icons/preset-rename.png"));

		if (ok && !newName.isEmpty() && newName != currentName)
		{
			Helper::getMainWindow()->getModView()->renamePreset(currentName, newName);
			refreshPresets();
		}
	};
	MessageBoxCustom::showDialog(this, functor);
}
