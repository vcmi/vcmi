/*
 * firstlaunch_moc.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "firstlaunch_moc.h"
#include "ui_firstlaunch_moc.h"

#include "mainwindow_moc.h"
#include "modManager/cmodlistview_moc.h"

#include "../../lib/CConfigHandler.h"
#include "../../lib/texts/CGeneralTextHandler.h"
#include "../../lib/texts/Languages.h"
#include "../../lib/VCMIDirs.h"
#include "../../lib/filesystem/Filesystem.h"
#include "../../vcmiqt/MessageBox.h"
#include "../helper.h"
#include "../ScrollableMessageBox.h"
#include "../languages.h"
#include "../innoextract.h"
#include "../demo.h"
#include "progressoverlay.h"

#include <QScopeGuard>

#ifndef VCMI_MOBILE
#include <QProcess>
#endif

class FirstLaunchView::CopyProgress
{
	QPointer<ProgressOverlay> overlay;
	const qint64 totalBytes;
	qint64 completedBytes = 0;

public:
	CopyProgress(ProgressOverlay * overlay, qint64 totalBytes)
		: overlay(overlay)
		, totalBytes(totalBytes)
	{
		overlay->setIndeterminate(totalBytes <= 0);
	}

	bool copy(const QString & source, const QString & destination, const QString & displayName)
	{
		if(!overlay)
			return false;

		overlay->setFileName(displayName);
		qint64 copiedBytes = 0;
		const bool copied = Helper::performNativeCopy(source, destination, [this, &copiedBytes](qint64 current)
		{
			copiedBytes = current;
			if(overlay && totalBytes > 0)
			{
				const auto percent = static_cast<int>(std::min(99.0, 100.0 * (completedBytes + current) / totalBytes));
				overlay->setValue(percent);
			}
		});
		if(copied)
			completedBytes += copiedBytes;
		return copied;
	}

	void finish()
	{
		if(overlay && totalBytes > 0)
			overlay->setValue(100);
	}
};

// Create and show overlay immediately
static ProgressOverlay* createOverlayWidget(QWidget *parent, const QString &title, bool indeterminate = true)
{
	auto *overlay = new ProgressOverlay(parent);
	overlay->setTitle(title);
	overlay->setIndeterminate(indeterminate);
	overlay->show();
	qApp->processEvents(); // paint before heavy work
	return overlay;
}

ProgressOverlay * FirstLaunchView::createOverlay(const QString & title, bool indeterminate)
{
	auto * overlay = createOverlayWidget(this, title, indeterminate);
	ui->labelDataTitle->setVisible(false);
	connect(overlay, &QObject::destroyed, this, [this](){
		ui->labelDataTitle->setVisible(true);
	});
	return overlay;
}

FirstLaunchView::FirstLaunchView(QWidget * parent)
	: QWidget(parent)
	, ui(std::make_unique<Ui::FirstLaunchView>())
{
	ui->setupUi(this);

	auto legacyPath = VCMIDirs::get().legacyUserDataPath();
	if(legacyPath && !settings["launcher"]["setupCompleted"].Bool())
	{
		dataMigration.emplace(*legacyPath, VCMIDirs::get().userDataPath());
		try
		{
			if(!dataMigration->legacyDataPresent())
				dataMigration.reset();
		}
		catch(const std::exception & e)
		{
			// keep migration tab, so player can see the problem there
			logGlobal->error("Failed to check legacy data location: %s", e.what());
		}
		ui->lineEditMigrationLegacy->setText(pathToQString(*legacyPath));
		ui->lineEditMigrationTarget->setText(pathToQString(VCMIDirs::get().userDataPath()));
	}
	loadModPresets();
	createModPresetWidgets();

	ui->lineEditDataSystem->setText(pathToQString(boost::filesystem::absolute(VCMIDirs::get().dataPaths().front())));
	ui->lineEditDataUser->setText(pathToQString(boost::filesystem::absolute(VCMIDirs::get().userDataPath())));
	connect(ui->toolButtonDataAdvanced, &QToolButton::toggled, this, [this](bool expanded)
	{
		ui->frameDataAdvanced->setVisible(expanded);
		ui->toolButtonDataAdvanced->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
	});

	Helper::enableScrollBySwiping(ui->listWidgetLanguage);
	Helper::enableScrollBySwiping(ui->scrollAreaWelcome);
	Helper::enableScrollBySwiping(ui->scrollAreaData);
	Helper::enableScrollBySwiping(ui->scrollAreaPresetMods);
	Helper::enableScrollBySwiping(ui->scrollAreaFinish);
	Helper::enableScrollBySwiping(ui->scrollAreaMigration);

#ifdef VCMI_MOBILE
	// This directory is not accessible to players without rooting of their device
	ui->lineEditDataSystem->hide();
	ui->pushButtonDataSystemOpen->hide();
#ifdef VCMI_ANDROID
	// Android app data is not accessible through the system file browser
	ui->pushButtonDataUserOpen->hide();
#endif
#endif

#ifndef ENABLE_INNOEXTRACT
	ui->groupBoxDataGog->hide();
#endif
}

FirstLaunchView::~FirstLaunchView() = default;

void FirstLaunchView::on_listWidgetLanguage_currentRowChanged(int currentRow)
{
	languageSelected(ui->listWidgetLanguage->item(currentRow)->data(Qt::UserRole).toString());
}

void FirstLaunchView::changeEvent(QEvent * event)
{
	if(event->type() == QEvent::LanguageChange)
	{
		ui->retranslateUi(this);
		Languages::fillLanguages(ui->listWidgetLanguage, false);
		updateModPresetTexts();
		if(dataMigration)
			dataMigrationUpdate();
	}
	QWidget::changeEvent(event);
}

void FirstLaunchView::on_pushButtonLanguageNext_clicked()
{
	activateTabWelcome();
}

void FirstLaunchView::on_pushButtonWelcomeBack_clicked()
{
	activateTabLanguage();
}

void FirstLaunchView::on_pushButtonWelcomeNext_clicked()
{
	if(dataMigration)
		activateTabDataMigration();
	else
		activateTabHeroesData();
}

void FirstLaunchView::on_pushButtonDataNext_clicked()
{
	activateTabModPreset();
}

void FirstLaunchView::on_pushButtonDataBack_clicked()
{
	if(dataMigration)
		activateTabDataMigration();
	else
		activateTabWelcome();
}

void FirstLaunchView::on_pushButtonDataSearch_clicked()
{
	heroesDataUpdate(false);
}

void FirstLaunchView::on_pushButtonDataSearchHelp_clicked()
{
	const QString message = tr(
		"<p>Manual import is intended for game files that you copy into a VCMI data directory yourself.</p>"
		"<ol>"
		"<li>Open one of the directories shown below.</li>"
		"<li>Copy the original <b>Data</b>, <b>Maps</b> and <b>Mp3</b> folders into it.</li>"
		"<li>Return here and select <b>Check for game data</b>.</li>"
		"</ol>"
		"<p><b>Check for game data</b> scans the configured VCMI data directories again and verifies that supported "
		"Heroes III Complete or Shadow of Death data is available. It does not copy, move or delete any files.</p>"
		"<p>When valid game data is found, the wizard enables <b>Next</b>.</p>"
	);

	ScrollableMessageBox::information(this, tr("Manual import"), message);
}

void FirstLaunchView::on_pushButtonDataUserOpen_clicked()
{
	Helper::revealDirectoryInFileBrowser(ui->lineEditDataUser->text());
}

void FirstLaunchView::on_pushButtonDataSystemOpen_clicked()
{
	Helper::revealDirectoryInFileBrowser(ui->lineEditDataSystem->text());
}

void FirstLaunchView::on_pushButtonDataDetected_clicked()
{
	copyHeroesData(detectedHeroesInstallPath, false);
}

void FirstLaunchView::on_pushButtonDataDetectedHelp_clicked()
{
	const QString message = tr(
		"<p>VCMI found an installed copy of Heroes III on this computer.</p>"
		"<p><b>Location</b><br><code>%1</code></p>"
		"<p><b>Source</b><br>%2</p>"
		"<p><b>Game data</b><br>%3</p>"
		"<p>When you choose <b>Use detected installation</b>, VCMI copies the required <b>LOD</b>, <b>VID</b> and <b>SND</b> archives, "
		"maps, campaigns and music into the VCMI user data directory. The detected installation and its files are not changed.</p>"
	).arg(detectedHeroesInstallPath.toHtmlEscaped(), detectedHeroesInstallSource, detectedHeroesInstallEdition);

	ScrollableMessageBox::information(this, tr("Detected Heroes III installation"), message);
}

void FirstLaunchView::on_pushButtonDataCopy_clicked()
{
	// iOS can't display modal dialogs when called directly on button press
	// https://bugreports.qt.io/browse/QTBUG-98651
	MessageBoxCustom::showDialog(this, [this]{
		Helper::nativeFolderPicker(this, [this](const QString &picked){
			if(!picked.isEmpty())
				copyHeroesData(picked, false);
		});
	});
}

void FirstLaunchView::on_pushButtonDataCopyHelp_clicked()
{
	const QString message = tr(
		"<p>Select the main folder of an installed or prepared copy of <b>Heroes III Complete</b> or "
		"<b>Heroes III: The Shadow of Death</b>. Heroes III HD Edition is not supported.</p>"
		"<p><b>What the folder must contain</b></p>"
		"<ul>"
		"<li><b>Data</b> with the original <b>LOD</b>, <b>VID</b> and <b>SND</b> game archives. A supported installation includes the <code>H3ab*.lod</code> archives.</li>"
		"<li><b>Maps</b> for the original maps and campaigns.</li>"
		"<li><b>Mp3</b> for the original music.</li>"
		"</ul>"
		"<p>You can select either the main game folder or its <b>Data</b> folder. If you select <b>Data</b>, "
		"VCMI also imports the neighboring <b>Maps</b> and <b>Mp3</b> folders when they are present.</p>"
		"<p><b>Two-CD editions</b></p>"
		"<p>This option cannot import the two raw discs directly. First use the installer on CD 1 to create one game folder. "
		"Then open the <code>Heroes3/Data</code> folder on CD 2 and copy these files into the <b>Data</b> folder of that installation:</p>"
		"<ul>"
		"<li><code>Heroes3.vid</code></li>"
		"<li><code>Heroes3.snd</code>, renamed to <code>Heroes3-cd2.snd</code> so it does not overwrite the sound archive from CD 1</li>"
		"</ul>"
		"<p>After both discs have been combined, select the prepared main game folder here.</p>"
	);

	ScrollableMessageBox::information(this, tr("Existing game installation"), message);
}

void FirstLaunchView::on_pushButtonGogInstall_clicked()
{
	// iOS can't display modal dialogs when called directly on button press
	// https://bugreports.qt.io/browse/QTBUG-98651
	MessageBoxCustom::showDialog(this, [this]{extractGogData();});
}

void FirstLaunchView::on_pushButtonGogHelp_clicked()
{
	const std::string selectedLanguage = settings["general"]["language"].String();
	const bool hasLocalizedInstaller = selectedLanguage == "french" || selectedLanguage == "polish" || selectedLanguage == "russian";
	const std::string installerLanguageID = hasLocalizedInstaller ? selectedLanguage : "english";
	const auto & installerLanguage = Languages::getLanguageOptions(installerLanguageID);
	const QString installerLanguageName = Languages::generateLanguageName(installerLanguage);

	const QString downloadBase = QStringLiteral("https://www.gog.com/downloads/heroes_of_might_and_magic_3_complete_edition/%1%2").arg(QString::fromStdString(installerLanguage.tagIETF), QStringLiteral("1"));

	const QString message = tr(
		"<p>Use the <b>offline backup installer</b> for Heroes III Complete. "
		"Do not use the GOG Galaxy installer.</p>"
		"<p>If the game is already installed through GOG Galaxy, return to this page and use <b>Existing game installation</b> instead.</p>"
		"<p><b>Download the installer</b></p>"
		"<p>The links below use the %1 version. They work only when you are signed in to GOG.com in a browser with an account that owns the game.</p>"
		"<ul>"
		"<li><a href=\"%2installer0\">Download the EXE installer</a></li>"
		"<li><a href=\"%2installer1\">Download the BIN data file</a></li>"
		"</ul>"
		"<p>Both files are required. Keep them in the same folder, then select both files using <b>Select installer files</b>.</p>"
		"<p><b>Do not own the game?</b></p>"
		"<p>You can <a href=\"https://www.gog.com/en/game/heroes_of_might_and_magic_3_complete_edition\">buy Heroes of Might and Magic III Complete on GOG.com</a>.</p>"
	).arg(installerLanguageName, downloadBase);

	ScrollableMessageBox::information(this, tr("GOG offline installer"), message);
}

void FirstLaunchView::on_pushButtonDemo_clicked()
{
	demoOverlay = createOverlay(tr("Downloading Heroes III demo..."), false);
	demoOverlay->setRange(100);
	demoOverlay->setValue(0);

	if(!demo)
		demo = std::make_unique<DemoInstaller>(this);
	demo->download();
}

void FirstLaunchView::on_pushButtonDemoHelp_clicked()
{
	const QString message = tr(
		"<p>The free demo lets you try VCMI without owning the full version of Heroes III. "
		"It uses the official Linux demo released by Loki Software on January 26, 2000 and is based on Heroes of Might and Magic III: The Restoration of Erathia.</p>"
		"<p><b>Available content</b></p>"
		"<ul>"
		"<li>One single-player scenario: <b>Dead and Buried</b></li>"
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

	ScrollableMessageBox::information(this, tr("Free demo"), message);
}

void FirstLaunchView::onInstallFinished()
{
	demoOverlay->deleteLater();
	demoOverlay = nullptr;
	if(heroesDataUpdate(true))
		on_pushButtonDataNext_clicked();
}

void FirstLaunchView::onInstallError()
{
	demoOverlay->deleteLater();
	demoOverlay = nullptr;
	MessageBoxCustom::critical(this, tr("Failed to install demo"), tr("The demo could not be downloaded, verified or installed. Check your internet connection and available storage, then try again."));
}

void FirstLaunchView::onInstallProgress(float percent)
{
	demoOverlay->setValue(static_cast<int>(percent * 100));
	qApp->processEvents();
}

void FirstLaunchView::onDemoAvailabilityChecked(bool available)
{
	setDemoDownloadAvailable(available);
}

void FirstLaunchView::checkDemoDownloadAvailability()
{
	setDemoDownloadAvailable(false);
	demo = std::make_unique<DemoInstaller>(this);
	demo->checkAvailability();
}

void FirstLaunchView::setDemoDownloadAvailable(bool available)
{
	demoDownloadAvailable = available;
	if(ui->installerTabs->currentWidget() == ui->pageDataFiles && !ui->pushButtonDataNext->isEnabled())
		ui->groupBoxDataDemo->setVisible(available);
}

void FirstLaunchView::enterSetup(bool showGameData)
{
	Languages::fillLanguages(ui->listWidgetLanguage, false);
	if(!demoAvailabilityCheckStarted)
	{
		demoAvailabilityCheckStarted = true;
		checkDemoDownloadAvailability();
	}
	if(showGameData)
		activateTabHeroesData(false);
	else
		activateTabLanguage();
}

void FirstLaunchView::activateTabLanguage()
{
	ui->installerTabs->setCurrentWidget(ui->pageLanguageSelect);
}

void FirstLaunchView::activateTabWelcome()
{
	ui->installerTabs->setCurrentWidget(ui->pageWelcome);
}

void FirstLaunchView::activateTabDataMigration()
{
	ui->installerTabs->setCurrentWidget(ui->pageDataMigration);

	dataMigrationUpdate();
}

void FirstLaunchView::activateTabHeroesData(bool autoAdvance)
{
	ui->installerTabs->setCurrentWidget(ui->pageDataFiles);

	if(heroesDataUpdate(false) && !demoDataActive)
	{
		if(autoAdvance)
			activateTabModPreset();
		return;
	}

	detectedHeroesInstallPath = getHeroesInstallDir();
	ui->groupBoxDataDetected->setVisible(!detectedHeroesInstallPath.isEmpty());
}

void FirstLaunchView::activateTabModPreset()
{
	ui->installerTabs->setCurrentWidget(ui->pageModPreset);

	modPresetUpdate();
}

void FirstLaunchView::activateTabFinish()
{
	ui->installerTabs->setCurrentWidget(ui->pageFinish);
}

void FirstLaunchView::exitSetup(bool goToMods)
{
	mainWindow->exitSetup(goToMods);
}

// Tab Data Migration
void FirstLaunchView::dataMigrationUpdate()
{
	auto showBlocker = [](QPushButton * button, QLabel * description, const QString & available, const QString & blocker)
	{
		button->setEnabled(blocker.isEmpty());
		description->setText(blocker.isEmpty() ? available : blocker);
	};

	// descriptions are set only here, since they are replaced with blocker reasons that retranslateUi would not restore
	try
	{
		QString copyBlocker = dataMigrationBlockerText(dataMigration->copyBlocker());
		if(copyBlocker.isEmpty())
		{
			const auto required = dataMigration->bytesToCopy();
			if(required > dataMigration->availableSpace())
				copyBlocker = tr("Not available: %1 of free space is required.").arg(QLocale().formattedDataSize(required));
		}

		showBlocker(ui->pushButtonMigrationMove, ui->labelMigrationMoveDescr, tr("Recommended. Moves all data to the new location instantly."), dataMigrationBlockerText(dataMigration->moveBlocker()));
		showBlocker(ui->pushButtonMigrationCopy, ui->labelMigrationCopyDescr, tr("Copies all data to the new location. Old data remains in the Documents folder and can be removed manually."), copyBlocker);
	}
	catch(const std::exception & e)
	{
		logGlobal->error("Failed to check legacy data location: %s", e.what());
		const QString error = tr("Not available: failed to access old location (%1).").arg(QString::fromStdString(e.what()));
		ui->pushButtonMigrationMove->setEnabled(false);
		ui->pushButtonMigrationCopy->setEnabled(false);
		ui->labelMigrationMoveDescr->setText(error);
		ui->labelMigrationCopyDescr->setText(error);
	}
}

QString FirstLaunchView::dataMigrationBlockerText(DataMigration::Blocker blocker) const
{
	switch(blocker)
	{
		case DataMigration::Blocker::LEGACY_UNAVAILABLE:
			return tr("Not available: the old location links to a folder that cannot be accessed. Connect the drive containing this folder and restart the launcher.");
		case DataMigration::Blocker::DIFFERENT_VOLUME:
			return tr("Not available: old and new locations are on different drives.");
		case DataMigration::Blocker::TARGET_NOT_EMPTY:
			return tr("Not available: new location already contains data.");
		case DataMigration::Blocker::NONE:
			break;
	}
	return {};
}

void FirstLaunchView::restartAfterDataMigration()
{
	// settings in memory are from the new location, saving them on exit would overwrite transferred ones
	Helper::loadSettings();
#ifndef VCMI_MOBILE // QProcess is not available on mobile, but migration is never offered there
	QProcess::startDetached(QCoreApplication::applicationFilePath(), QCoreApplication::arguments().mid(1));
#endif
	qApp->quit();
}

void FirstLaunchView::on_pushButtonMigrationMove_clicked()
{
	try
	{
		dataMigration->move();
	}
	catch(const std::exception & e)
	{
		logGlobal->error("Failed to move user data: %s", e.what());
		MessageBoxCustom::critical(this, tr("Failed to move data"), tr("Please close all other VCMI windows and try again. Data that was already moved is in the new location, the rest remains in the old one.\n\n%1").arg(QString::fromStdString(e.what())));
		dataMigrationUpdate();
		return;
	}
	restartAfterDataMigration();
}

void FirstLaunchView::on_pushButtonMigrationCopy_clicked()
{
	QScopedPointer<ProgressOverlay> overlay(createOverlayWidget(this, tr("Copying data..."), false));
	overlay->setRange(100);
	try
	{
		dataMigration->copy([&overlay](float progress)
		{
			overlay->setValue(static_cast<int>(progress * 100));
			qApp->processEvents();
		});
	}
	catch(const std::exception & e)
	{
		overlay.reset();
		logGlobal->error("Failed to copy user data: %s", e.what());
		MessageBoxCustom::critical(this, tr("Failed to copy data"), tr("Please make sure that all files in the old location are available and try again. Files that were already copied will not be copied again.\n\n%1").arg(QString::fromStdString(e.what())));
		dataMigrationUpdate();
		return;
	}
	restartAfterDataMigration();
}

void FirstLaunchView::on_pushButtonMigrationFresh_clicked()
{
	activateTabHeroesData();
}

void FirstLaunchView::on_pushButtonMigrationBack_clicked()
{
	activateTabWelcome();
}

// Tab Language
void FirstLaunchView::languageSelected(const QString & selectedLanguage)
{
	Settings node = settings.write["general"]["language"];
	node->String() = selectedLanguage.toStdString();

	mainWindow->updateTranslation();
}

bool FirstLaunchView::heroesDataUpdate(bool checkDemo)
{
	bool detected = heroesDataDetect(checkDemo);
	mergedDemoDataActive = CModListView::isMergedDemoDataPresent();
	demoDataActive = CModListView::isDemoDataPresent() || mergedDemoDataActive;
	detected = detected || demoDataActive;

	if(detected)
		heroesDataDetected();
	else
		heroesDataMissing();
	return detected;
}

void FirstLaunchView::heroesDataMissing()
{
	demoDataActive = false;
	mergedDemoDataActive = false;
	ui->toolButtonDataAdvanced->setVisible(true);
	ui->frameDataAdvanced->setVisible(ui->toolButtonDataAdvanced->isChecked());

	const bool canUseDataCopy = Helper::canUseFolderPicker();

	ui->groupBoxDataCopy->setVisible(canUseDataCopy);

#ifdef ENABLE_INNOEXTRACT
	ui->groupBoxDataGog->setVisible(true);
#endif

	ui->labelDataFound->setVisible(false);
	ui->pushButtonDataNext->setEnabled(false);
	ui->groupBoxDataDemo->setVisible(demoDownloadAvailable);
}

void FirstLaunchView::heroesDataDetected()
{
	if(demoDataActive)
	{
		heroesDemoDataDetected();
		return;
	}

	ui->toolButtonDataAdvanced->setVisible(false);
	ui->frameDataAdvanced->setVisible(false);
	ui->groupBoxDataCopy->setVisible(false);
	ui->groupBoxDataDetected->setVisible(false);

#ifdef ENABLE_INNOEXTRACT
	ui->groupBoxDataGog->setVisible(false);
#endif

	ui->labelDataFound->setVisible(false);
	ui->pushButtonDataNext->setEnabled(true);
	ui->groupBoxDataDemo->setVisible(false);

	CGeneralTextHandler::detectInstallParameters();
}

void FirstLaunchView::heroesDemoDataDetected()
{
	ui->toolButtonDataAdvanced->setVisible(true);
	ui->frameDataAdvanced->setVisible(ui->toolButtonDataAdvanced->isChecked());
	ui->groupBoxDataCopy->setVisible(Helper::canUseFolderPicker());
#ifdef ENABLE_INNOEXTRACT
	ui->groupBoxDataGog->setVisible(true);
#endif
	ui->labelDataFound->setVisible(true);
	ui->labelDataFound->setText(tr("You are currently using demo game data. Import Heroes III Complete or Shadow of Death to access the full game."));
	ui->pushButtonDataNext->setEnabled(true);
	ui->groupBoxDataDemo->setVisible(false);

	CGeneralTextHandler::detectInstallParameters();
}

// Tab Heroes III Data
bool FirstLaunchView::heroesDataDetect(bool checkDemo)
{
	// user might have copied files to one of our data path.
	// perform full reinitialization of virtual filesystem
	CResourceHandler::destroy();
	CResourceHandler::initialize();
	CResourceHandler::load("config/filesystem.json");

	// use file from lod archive to check presence of H3 data. Very rough estimate, but will work in majority of cases
	bool heroesDataFoundROE = CResourceHandler::get()->existsResource(ResourcePath("DATA/GENRLTXT.TXT"));
	bool heroesDataFoundSOD = CResourceHandler::get()->existsResource(ResourcePath("DATA/TENTCOLR.TXT"));

	return heroesDataFoundROE && (heroesDataFoundSOD || checkDemo);
}

QString FirstLaunchView::getHeroesInstallDir()
{
#ifdef VCMI_WINDOWS
	enum class InstallSource
	{
		GOG,
		Retail,
		Ubisoft
	};

	struct RegistryInstall
	{
		const char * key;
		const char * value;
		InstallSource source;
	};

	const std::array regKeys = {
		RegistryInstall{"HKEY_LOCAL_MACHINE\\SOFTWARE\\GOG.com\\Games\\1207658787",	                                           "path",       InstallSource::GOG     }, // on x86 system
		RegistryInstall{"HKEY_LOCAL_MACHINE\\SOFTWARE\\WOW6432Node\\GOG.com\\Games\\1207658787",                               "path",       InstallSource::GOG     }, // on x64 system
		RegistryInstall{"HKEY_LOCAL_MACHINE\\SOFTWARE\\New World Computing\\Heroes of Might and Magic® III\\1.0",              "AppPath",    InstallSource::Retail  }, // on x86 system
		RegistryInstall{"HKEY_LOCAL_MACHINE\\SOFTWARE\\WOW6432Node\\New World Computing\\Heroes of Might and Magic® III\\1.0", "AppPath",    InstallSource::Retail  }, // on x64 system
		RegistryInstall{"HKEY_LOCAL_MACHINE\\SOFTWARE\\New World Computing\\Heroes of Might and Magic III\\1.0",               "AppPath",    InstallSource::Retail  }, // on x86 system
		RegistryInstall{"HKEY_LOCAL_MACHINE\\SOFTWARE\\WOW6432Node\\New World Computing\\Heroes of Might and Magic III\\1.0",  "AppPath",    InstallSource::Retail  }, // on x64 system
		// Epic Store or Xbox Store versions is still same Ubisoft version
		RegistryInstall{"HKEY_LOCAL_MACHINE\\SOFTWARE\\Ubisoft\\Launcher\\Installs\\353",                                      "InstallDir", InstallSource::Ubisoft }, // on x86 system
		RegistryInstall{"HKEY_LOCAL_MACHINE\\SOFTWARE\\WOW6432Node\\Ubisoft\\Launcher\\Installs\\353",                         "InstallDir", InstallSource::Ubisoft }, // on x64 system
	};

	auto setDetectedMetadata = [this](InstallSource source)
	{
		detectedHeroesInstallEdition = source == InstallSource::GOG	? tr("Heroes III Complete") : tr("Heroes III Complete or Shadow of Death");

		switch(source)
		{
			case InstallSource::GOG:
				detectedHeroesInstallSource = tr("GOG.com");
				break;
			case InstallSource::Retail:
				detectedHeroesInstallSource = tr("Original retail installation");
				break;
			case InstallSource::Ubisoft:
				detectedHeroesInstallSource = tr("Ubisoft Connect");
				break;
		}
	};

	for(const auto & regKey : regKeys)
	{
		QSettings registry(QString::fromLatin1(regKey.key), QSettings::NativeFormat);
		const QString path = registry.value(QString::fromLatin1(regKey.value)).toString();
		if(!path.isEmpty())
		{
			setDetectedMetadata(regKey.source);
			return path;
		}
	}

	// Original Complete re-release, not Heroes III HD Edition.
	const QString steamPath = Helper::findSteamGameInstallDir("4921760", "Heroes of Might and Magic III");
	if(!steamPath.isEmpty())
	{
		detectedHeroesInstallSource = tr("Steam");
		detectedHeroesInstallEdition = tr("Heroes III Complete");
		return steamPath;
	}
#endif
	detectedHeroesInstallSource.clear();
	detectedHeroesInstallEdition.clear();
	return QString{};
}
	
static QString defaultStartDirForOpen()
{
#if defined(VCMI_MOBILE)
	const std::array mobilePrefs = {
		QStandardPaths::HomeLocation
	};
	for(auto location : mobilePrefs)
	{
		for(const QString &path : QStandardPaths::standardLocations(location))
			if(QDir(path).exists() && !path.isEmpty())
				return path;
	}
	return QDir::homePath();
#else
	// Desktop: prefer Downloads, then Home, then Desktop
	const QStandardPaths::StandardLocation desktopPrefs[] = {
		QStandardPaths::DownloadLocation,
		QStandardPaths::HomeLocation,
		QStandardPaths::DesktopLocation
	};
	for(auto location : desktopPrefs)
	{
		for(const QString &path : QStandardPaths::standardLocations(location))
			if(QDir(path).exists() && !path.isEmpty())
				return path;
	}
	return QDir::homePath();
#endif
}


QString FirstLaunchView::checkFileMagic(const QString &filename, const QString &filter, const QByteArray &magic, const QString &ext, bool &openFailed) const
{
	QFile file(filename);
	if(!file.open(QIODevice::ReadOnly))
	{
		if(openFailed)
		{
			return tr("Failed to open file: %1").arg(file.errorString());
		}
		else
		{
			// Some systems can't access selected file for read, but can copy it, postpone fail fast for next run
			logGlobal->warn("checkMagic: open failed for '%s': %s", filename.toStdString(), file.errorString().toStdString());
			openFailed = true;
			return {};
		}
	}

	QFileInfo fileInfo(filename);
	quint64 fileSize = fileInfo.size();

	QString realFilename = Helper::getRealPath(filename);

	logGlobal->info("Checking %s with size: %llu", realFilename.toStdString(), fileSize);

#if defined(VCMI_MOBILE)
	if(!realFilename.endsWith(ext, Qt::CaseInsensitive))
		return tr("Select a %1 file.", "param is file extension").arg(ext);
#endif

	if(realFilename.endsWith(".exe", Qt::CaseInsensitive))
	{
		if(fileSize > 1500000) // 1.5MB
		{
			logGlobal->info("Unknown installer selected: %s", filename.toStdString());
			return tr("The selected file is not a supported installer.\nSelect the offline GOG installer.");
		}

		const QByteArray data = file.peek(fileSize);

		constexpr std::u16string_view galaxyID = u"GOG Galaxy";
		const auto galaxyIDBytes = reinterpret_cast<const char*>(galaxyID.data());
		const auto magicId = QByteArray::fromRawData(galaxyIDBytes, galaxyID.size() * sizeof(decltype(galaxyID)::value_type));

		if(data.contains(magicId))
		{
			logGlobal->info("GOG Galaxy detected! Aborting...");
			return tr("The selected file is a GOG Galaxy installer and does not contain the game. Download the offline backup installer instead.");
		}
	}

	const QByteArray magicFile = file.peek(magic.length());
	if(!magicFile.startsWith(magic))
		return tr("Select a %1 file.", "param is file extension").arg(filter);

	return {};
}

void FirstLaunchView::extractGogData()
{
#ifdef ENABLE_INNOEXTRACT
	auto fileSelection = [this](const QString &title,  QString filter, const QString &startPath = {}) {
#if defined(VCMI_MOBILE)
		filter = tr("GOG file (*.*)");
		QMessageBox::information(this, tr("File selection"), title);
#endif
		QString file = QFileDialog::getOpenFileName(this, title, startPath.isEmpty() ? defaultStartDirForOpen() : startPath, filter);
		if(file.isEmpty())
			return QString{};
		return file;
	};

	needPostCopyCheckExe = false;
	needPostCopyCheckBin = false;

	QString filterExe = tr("GOG installer") + " (*.exe)";
	QString titleExe  = tr("Select the offline GOG installer (.exe)");

	QString fileExe = fileSelection(titleExe, filterExe);
	if(fileExe.isEmpty())
		return;

	QString errorText = checkFileMagic(fileExe, filterExe, QByteArray{"MZP"}, "EXE", needPostCopyCheckExe);
	if(!errorText.isEmpty())
	{
		QMessageBox::critical(this, tr("Invalid file selected"), errorText);
		return;
	}

	QFileInfo exeInfo(fileExe);
	QString expectedBinName = exeInfo.completeBaseName() + "-1.bin";
	QString filterBin = tr("GOG data") + " (*.bin)";
	QString titleBin = tr("Select the offline GOG installer data file: %1", "param is file name").arg(expectedBinName);

	// Try to access BIN based on selected EXE
	QString fileBinCandidate = exeInfo.absoluteDir().filePath(expectedBinName);
	bool haveCandidate = false;

	QFile file(fileBinCandidate);
	if(file.open(QIODevice::ReadOnly))
	{
		haveCandidate = true;
		file.close();
	}

	QString fileBin = haveCandidate ? fileBinCandidate : fileSelection(titleBin, filterBin, exeInfo.absolutePath());
	if(fileBin.isEmpty())
		return;

	errorText = checkFileMagic(fileBin, filterBin, QByteArray{"idska32"}, "BIN", needPostCopyCheckBin);
	if(!errorText.isEmpty())
	{
		QMessageBox::critical(this, tr("Invalid data file"), errorText);
		return;
	}

	QTimer::singleShot(100, this, [this, fileBin, fileExe](){ // background to make sure FileDialog is closed...
		extractGogDataAsync(fileBin, fileExe);
		setEnabled(true);
		heroesDataUpdate(false);
	});
#endif
}

bool FirstLaunchView::performCopyFlow(const QString& path, ProgressOverlay* overlay, bool removeSource)
{
	// 1) Scan -> "Source \t Target \t Name"
	overlay->setIndeterminate(true);

	const QStringList items = Helper::findFilesForCopy(path);
	if(items.isEmpty())
	{
		QMessageBox::critical(this, tr("Heroes III data not found"), tr("No valid Heroes III data was found in the selected folder.\nSelect the folder containing your Heroes III installation."));
		return false;
	}

	// 2) Validate signature
	// TODO: Find proper way for pure SoD check in import or way to block pure RoE / AB
	//	     Or prepare RoE / AB Ban mod and allow VCMI to go with any H3 version
	auto validate = [](const QStringList &items)->QString {
		bool anyLOD=false;
		bool anySOD=false;
		bool anyHD=false;

		for(const QString &line : items)
		{
			const auto part = line.split('\t');
			if(part[1].compare("Data", Qt::CaseInsensitive) != 0)
				continue;

			const QString &name = part[2];
			if(name.endsWith(".lod", Qt::CaseInsensitive))
			{
				anyLOD = true;
				if(name.startsWith("H3ab", Qt::CaseInsensitive))
					anySOD = true;
			}

			if(name.endsWith(".pak", Qt::CaseInsensitive))
				anyHD = true;
		}

		if(anySOD) return {};

		if(!anyLOD)
			return tr("No valid Heroes III data was found in the selected folder.\nSelect the folder containing your Heroes III installation.");

		if(anyHD)
			return tr("Heroes III HD Edition files are not supported by VCMI.\nSelect the folder containing Heroes III Complete or Shadow of Death.");

		return tr("An unknown or unsupported version of Heroes III was found.\nSelect the folder containing Heroes III Complete or Shadow of Death.");
	};

	const QString err = validate(items);
	if(!err.isEmpty())
	{
		QMessageBox::critical(this, tr("Heroes III data not found"), err);
		return false;
	}

	QDir targetRoot = pathToQString(VCMIDirs::get().userDataPath());
	if(demoDataActive)
	{
		for(const QString folder : {"Data", "Maps", "Mp3", "Video"})
		{
			QDir demoDir(targetRoot.filePath(folder));
			if(demoDir.exists() && !demoDir.removeRecursively())
			{
				MessageBoxCustom::critical(this, tr("Failed to replace demo data"), tr("VCMI could not remove the existing demo data. Check that the data directory is writable and try again."));
				return false;
			}
		}
		heroesDataMissing();
	}

	// 3) Plan destination, create target dirs on demand
	QSet<QString> created;

	struct CopyItem { QString source, destination; };
	QVector<CopyItem> plan;
	plan.reserve(items.size());
	qint64 totalBytes = 0;

	for(const QString &line : items)
	{
		const auto part = line.split('\t');

		const QString &source = part[0];
		const QString &target = part[1]; // Data / Maps / Mp3
		const QString &file   = part[2];

		if(!created.contains(target))
		{
			if(!QDir{}.mkpath(targetRoot.filePath(target)))
			{
				MessageBoxCustom::critical(this, tr("Failed to import game data"), tr("VCMI could not create the destination folder. Check that the data directory is writable and try again."));
				return false;
			}
			created.insert(target);
		}

		const QDir destinationDir = targetRoot.filePath(target);
		plan.push_back({ source, destinationDir.filePath(file) });
		if(totalBytes >= 0)
		{
			const qint64 size = Helper::getCopySourceSize(source);
			totalBytes = size < 0 ? -1 : totalBytes + size;
		}
	}

	// 4) Copy with progress
	logGlobal->info("Importing Heroes III data...");
	overlay->setTitle(tr("Importing Heroes III data..."));
	CopyProgress progress(overlay, totalBytes);
	QPointer<FirstLaunchView> alive(this);

	for(const auto & item : plan)
	{
		const auto name = QFileInfo(item.destination).fileName();
		logGlobal->info("Copying '%s' -> '%s'", item.source.toStdString(), item.destination.toStdString());
		const bool copied = progress.copy(item.source, item.destination, name);
		if(!alive)
			return false;
		if(!copied)
		{
			logGlobal->error("Failed to copy '%s' -> '%s'", item.source.toStdString(), item.destination.toStdString());
			MessageBoxCustom::critical(this, tr("Failed to import game data"), tr("VCMI could not copy %1. Check that the source files are accessible, that the data directory is writable and that enough storage space is available.").arg(name));
			return false;
		}
	}
	progress.finish();

	// 5) Optional cleanup
	if(removeSource)
		QDir(path).removeRecursively();

	if(!CModListView::isMergedDemoDataPresent() && !CModListView::isDemoDataPresent())
	{
		if(getModView()->isModEnabled("roe-demo"))
			getModView()->disableModByName("roe-demo");

		getModView()->doUninstallMod("demo-support", true);
	}

	return true;
}

void FirstLaunchView::extractGogDataAsync(QString filePathBin, QString filePathExe)
{
	logGlobal->info("Extracting gog data from '%s' and '%s'", filePathBin.toStdString(), filePathExe.toStdString());

#ifdef ENABLE_INNOEXTRACT
	// Defer heavy work to next event-loop tick to ensure overlay is painted
	QTimer::singleShot(0, this, [this, filePathBin, filePathExe]()
	{
		// Lambda yields to the event loop several times (processEvents, ev.exec,
		// Innoextract progress callback). If user quits the launcher mid-flight,
		// MainWindow's destruction cascades to ~FirstLaunchView and our captured
		// 'this' becomes dangling. Use a QPointer to detect that and abort.
		QPointer<FirstLaunchView> alive(this);
		if(!alive)
			return;

		QPointer<ProgressOverlay> overlay = alive->createOverlay(tr("Preparing installer..."), true);
		const auto cleanupOverlay = qScopeGuard([overlay]()
		{
			if(overlay)
				overlay->deleteLater();
		});
		if(!alive || !overlay)
			return;

		const QString exeName = QFileInfo(Helper::getRealPath(filePathExe)).fileName();
		overlay->setFileName(exeName);
		overlay->raise();
		qApp->processEvents();

		// Some Android event dispatchers need one queued event-loop iteration before
		// a newly shown overlay is painted.
		QEventLoop ev;
		QTimer::singleShot(0, &ev, &QEventLoop::quit);
		ev.exec();

		if(!alive || !overlay)
			return;

		// 1) Prepare temp dir
		QDir tempDir(pathToQString(VCMIDirs::get().userDataPath()));
		if(tempDir.cd("tmp"))
		{
			logGlobal->info("Cleaning up old temp data");
			tempDir.removeRecursively(); // remove if already exists (e.g. previous crash)
			tempDir.cdUp();
		}
		tempDir.mkdir("tmp");
		if(!tempDir.cd("tmp"))
		{
			return; // should not happen - but avoid deleting wrong folder in any case
		}

		logGlobal->info("Using '%s' as temporary directory", tempDir.path().toStdString());

		const QString tmpFileExe = tempDir.filePath("h3_gog.exe");
		const QString tmpFileBin = tempDir.filePath("h3_gog-1.bin");

		// 2) Copy selected files into tmp
		logGlobal->info("Preparing GOG installer files");
		const qint64 exeSize = Helper::getCopySourceSize(filePathExe);
		const qint64 binSize = Helper::getCopySourceSize(filePathBin);
		CopyProgress preparation(overlay.data(), exeSize < 0 || binSize < 0 ? -1 : exeSize + binSize);
		const bool exeCopied = preparation.copy(filePathExe, tmpFileExe, exeName);
		if(!alive || !overlay)
			return;
		if(!exeCopied)
		{
			MessageBoxCustom::critical(this, tr("Failed to prepare installer"), tr("VCMI could not copy the selected installer to its temporary directory. Check that the file is accessible and that enough storage space is available."));
			tempDir.removeRecursively();
			return;
		}

		if(needPostCopyCheckExe)
		{
			const QString err = checkFileMagic(tmpFileExe, tr("GOG installer") + " (*.exe)", QByteArray{"MZP"}, "EXE", needPostCopyCheckExe);
			if(!err.isEmpty())
			{
				MessageBoxCustom::critical(this, tr("Invalid file selected"), err);
				tempDir.removeRecursively();
				return;
			}
		}

		const bool binCopied = preparation.copy(filePathBin, tmpFileBin, QFileInfo(Helper::getRealPath(filePathBin)).fileName());
		if(!alive || !overlay)
			return;
		if(!binCopied)
		{
			MessageBoxCustom::critical(this, tr("Failed to prepare installer"), tr("VCMI could not copy the selected installer data to its temporary directory. Check that the file is accessible and that enough storage space is available."));
			tempDir.removeRecursively();
			return;
		}

		if(needPostCopyCheckBin)
		{
			const QString err = checkFileMagic(tmpFileBin, tr("GOG data") + " (*.bin)", QByteArray{"idska32"}, "BIN", needPostCopyCheckBin);
			if(!err.isEmpty())
			{
				MessageBoxCustom::critical(this, tr("Invalid data file"), err);
				tempDir.removeRecursively();
				return;
			}
		}

		preparation.finish();
		logGlobal->info("GOG installer files prepared");

		// 3) Extract
		overlay->setTitle(tr("Extracting installer..."));
		overlay->setIndeterminate(false);
		overlay->setRange(100);
		overlay->setValue(0);

		logGlobal->info("Performing extraction using innoextract...");

		QString errorText;

		errorText = Innoextract::extract(tmpFileExe, tempDir.path(), [overlayGuard = QPointer<ProgressOverlay>(overlay.data())](float progress) {
			// Overlay is parented to FirstLaunchView; if 'this' was destroyed
			// mid-extract, the overlay is gone too. Skip the UI update silently.
			if(!overlayGuard)
				return;
			overlayGuard->setValue(static_cast<int>(progress * 100));
			qApp->processEvents();
		});

		logGlobal->info("Extraction done!");

		if(!alive || !overlay)
		{
			tempDir.removeRecursively();
			return;
		}

		// 4) Post-extract verification and error reporting
		QString hashError;
		if(!errorText.isEmpty())
			hashError = Innoextract::getHashError(tmpFileExe, tmpFileBin, filePathExe, filePathBin);

		QStringList dirData = tempDir.entryList({"data"}, QDir::Filter::Dirs);
		if(!errorText.isEmpty() || dirData.empty() || QDir(tempDir.filePath(dirData.front())).entryList({"*.lod"}, QDir::Filter::Files).empty())
		{
			if(!errorText.isEmpty())
			{
				logGlobal->error("GOG installer extraction failure! Reason: %s", errorText.toStdString());
				MessageBoxCustom::critical(this, tr("Failed to extract installer"), errorText, QMessageBox::Ok, QMessageBox::Ok);
				if(!hashError.isEmpty())
				{
					logGlobal->error("Hash error: %s", hashError.toStdString());
					MessageBoxCustom::critical(this, tr("Failed to verify files"), hashError, QMessageBox::Ok, QMessageBox::Ok);
				}
			}
			else
				MessageBoxCustom::critical(this, tr("Heroes III data not found"), tr("The selected files do not contain Heroes III data."), QMessageBox::Ok, QMessageBox::Ok);
			tempDir.removeRecursively();
			return;
		}

		// 5) Reuse overlay for copy phase
		if(!alive || !overlay)
			return;

		overlay->setTitle(tr("Importing Heroes III data..."));
		overlay->setFileName({});

		if(performCopyFlow(tempDir.path(), overlay.data(), true))
			if(heroesDataUpdate(false))
				activateTabModPreset();
	});
#endif
}

void FirstLaunchView::copyHeroesData(const QString &path, bool removeSource)
{
	QPointer<ProgressOverlay> overlay = createOverlay(tr("Scanning selected folder..."), true);
	overlay->raise();
	auto work = [this, path, removeSource, overlay, alive = QPointer<FirstLaunchView>(this)]() {
		if(alive && overlay && performCopyFlow(path, overlay, removeSource))
			if(heroesDataUpdate(false))
				activateTabModPreset();

		if(overlay)
			overlay->deleteLater();
	};

#ifdef VCMI_IOS
	// iOS needs to make synchronous call for the SelectDirectory object to be still alive
	// as it calls stopAccessingSecurityScopedResource on the user selected directory URL upon destruction
	qApp->processEvents();
	work();
#else
	QTimer::singleShot(0, this, work);
#endif
}

// Tab Mod Preset
void FirstLaunchView::loadModPresets()
{
	modPresets = {
		{
			"demo-support",
			QT_TRANSLATE_NOOP("FirstLaunchView", "Heroes III Merged Demo"),
			QT_TRANSLATE_NOOP("FirstLaunchView", "Adds support for the Heroes III demo that combines data from the Windows and macOS demos."),
			true
		},
		{
			"vcmi-extras",
			QT_TRANSLATE_NOOP("FirstLaunchView", "VCMI Extras"),
			QT_TRANSLATE_NOOP("FirstLaunchView", "Adds interface and gameplay improvements. These include a better random map interface, revisit and search buttons on the adventure map, quick hero exchange, bonus and immunity icons and additional battle actions"),
			true
		},
		{
			"hota",
			QT_TRANSLATE_NOOP("FirstLaunchView", "Horn of the Abyss"),
			QT_TRANSLATE_NOOP("FirstLaunchView", "A polished fan-made expansion that adds Cove, Factory and Bulwark towns, new campaigns, heroes, artifacts, map objects, Interference and Runes skills, balance fixes and new terrains while staying faithful to Heroes III")
		},
		{
			"wake-of-gods",
			QT_TRANSLATE_NOOP("FirstLaunchView", "In The Wake of Gods"),
			QT_TRANSLATE_NOOP("FirstLaunchView", "Deepens Heroes III with Commanders, stack experience, stack artifacts, many new hero and commander artifacts, extra progression systems and interactive adventure map objects")
		},
		{
			"tides-of-war",
			QT_TRANSLATE_NOOP("FirstLaunchView", "Tides of War"),
			QT_TRANSLATE_NOOP("FirstLaunchView", "A feature-rich expansion that broadens gameplay with an alternative unit for each of the 9 standard towns, plus new neutral creatures, creature banks, skills and spells")
		},
		{
			"fallen-of-the-depth",
			QT_TRANSLATE_NOOP("FirstLaunchView", "Fallen of the Depth"),
			QT_TRANSLATE_NOOP("FirstLaunchView", "Descend into the underground realm and discover Casemate, a faction that uses mushrooms, stone and rune magic to thrive in the dark")
		},
		{
			"tears-of-ashan",
			QT_TRANSLATE_NOOP("FirstLaunchView", "Tears of Ashan"),
			QT_TRANSLATE_NOOP("FirstLaunchView", "A fan-made expansion inspired by Heroes V that adds alternate creature upgrades, Light and Dark Magic, Gating, a higher secondary skill cap and redesigned Conflux gameplay to Heroes III")
		}
	};
}

void FirstLaunchView::createModPresetWidgets()
{
	requiredPresetGroup = std::make_unique<QButtonGroup>();
	requiredTranslationGroup = std::make_unique<QButtonGroup>();
	int row = 2;
	for(auto & preset : modPresets)
	{
		auto button = std::make_unique<QToolButton>(ui->scrollAreaPresetModsContents);
		button->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
		button->setMinimumHeight(32);
		QFont buttonFont = button->font();
		buttonFont.setBold(true);
		button->setFont(buttonFont);
		QIcon icon;
		icon.addFile(":/icons/mod-disabled.png", QSize(), QIcon::Normal, QIcon::Off);
		icon.addFile(":/icons/mod-enabled.png", QSize(), QIcon::Normal, QIcon::On);
		button->setIcon(icon);
		button->setCheckable(true);
		button->setChecked(preset.checkedByDefault);
		button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
		button->setAutoRaise(false);
		if(preset.modID == "demo-support")
			requiredPresetGroup->addButton(button.get());

		auto description = std::make_unique<QLabel>(ui->scrollAreaPresetModsContents);
		description->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
		description->setWordWrap(true);
		description->setProperty("wizardPanel", true);
		description->setMargin(8);

		ui->gridLayoutModsPreset->addWidget(button.get(), row, 0);
		ui->gridLayoutModsPreset->addWidget(description.get(), row, 1);

		preset.button = button.release();
		preset.descriptionLabel = description.release();

		++row;
	}
	ui->gridLayoutModsPreset->setRowStretch(row, 1);

	updateModPresetTexts();
}

void FirstLaunchView::updateModPresetTexts()
{
	for(const auto & preset : modPresets)
	{
		preset.button->setText(tr(preset.name));
		preset.descriptionLabel->setText(tr(preset.description));
	}
}

void FirstLaunchView::modPresetUpdate()
{
	bool translationExists = !findTranslationModName().isEmpty();
	auto * mainWindow = dynamic_cast<MainWindow *>(QApplication::activeWindow());
	const bool nativeLanguage = mainWindow && mainWindow->getTranslationStatus() == ETranslationStatus::NATIVE_LANGUAGE;
	if(nativeLanguage)
		requiredTranslationGroup->removeButton(ui->buttonPresetLanguage);
	else
	{
		ui->buttonPresetLanguage->setChecked(true);
		requiredTranslationGroup->addButton(ui->buttonPresetLanguage);
	}

	ui->labelPresetLanguageDescr->setVisible(translationExists);
	ui->buttonPresetLanguage->setVisible(translationExists);
	ui->labelPresetLanguageDescr->setText(nativeLanguage ? tr("Installs an improved version of your existing Heroes III translation with text corrections, expanded translations and other language improvements.") : tr("Play Heroes III in your preferred language"));

	bool canTrans  = checkCanInstallTranslation();
	bool canInstallPreset = false;

	ui->buttonPresetLanguage->setVisible(canTrans);
	ui->labelPresetLanguageDescr->setVisible(canTrans);

	for(const auto & preset : modPresets)
	{
		const bool canInstall = checkCanInstallPreset(preset.modID);
		preset.button->setVisible(canInstall);
		preset.descriptionLabel->setVisible(canInstall);
		canInstallPreset |= canInstall;
	}

	modPresetAvailable = canTrans || canInstallPreset;

	// Skip an empty selection page, but keep the final setup summary available.
	if(!modPresetAvailable)
		activateTabFinish();
}

QString FirstLaunchView::findTranslationModName()
{
	auto status = mainWindow->getTranslationStatus();

	if(status == ETranslationStatus::ACTIVE || status == ETranslationStatus::NOT_AVAILABLE)
		return QString();

	QString preferredlanguage = QString::fromStdString(settings["general"]["language"].String());
	return getModView()->getTranslationModName(preferredlanguage);
}

bool FirstLaunchView::checkCanInstallTranslation()
{
	QString modName = findTranslationModName();

	if(modName.isEmpty())
		return false;

	return checkCanInstallMod(modName);
}

bool FirstLaunchView::checkCanInstallPreset(const QString & modID)
{
	if(modID == "demo-support")
		return checkCanInstallMergedDemo();
	if(demoDataActive && !mergedDemoDataActive)
		return false;

	return checkCanInstallMod(modID);
}

bool FirstLaunchView::checkCanInstallMergedDemo()
{
	return mergedDemoDataActive && checkCanInstallMod("demo-support");
}

CModListView * FirstLaunchView::getModView()
{
	return mainWindow->getModView();
}

bool FirstLaunchView::checkCanInstallMod(const QString & modID)
{
	return getModView()->isModAvailable(modID);
}

void FirstLaunchView::on_pushButtonPresetBack_clicked()
{
	if(demoDataActive)
		activateTabHeroesData(false);
	else
		on_pushButtonDataBack_clicked();
}

void FirstLaunchView::on_pushButtonPresetNext_clicked()
{
	activateTabFinish();
}

void FirstLaunchView::on_pushButtonFinishBack_clicked()
{
	if(modPresetAvailable)
		activateTabModPreset();
	else if(demoDataActive)
		activateTabHeroesData(false);
	else
		on_pushButtonDataBack_clicked();
}

void FirstLaunchView::on_pushButtonFinish_clicked()
{
	QStringList modsToInstall;

	if(ui->buttonPresetLanguage->isChecked() && checkCanInstallTranslation())
		modsToInstall.push_back(findTranslationModName());

	for(const auto & preset : modPresets)
		if(preset.button->isChecked() && checkCanInstallPreset(preset.modID))
			modsToInstall.push_back(preset.modID);

	bool goToMods = !modsToInstall.empty();
	exitSetup(goToMods);

	for(auto const & modName : modsToInstall)
		getModView()->doInstallMod(modName);
}

void FirstLaunchView::on_pushButtonDiscord_clicked()
{
	QDesktopServices::openUrl(QUrl("https://discord.gg/chBT42V"));
}

void FirstLaunchView::on_pushButtonGithub_clicked()
{
	QDesktopServices::openUrl(QUrl("https://github.com/vcmi/vcmi"));
}

void FirstLaunchView::on_pushButtonDocumentation_clicked()
{
	QDesktopServices::openUrl(QUrl("https://vcmi.eu/faq/"));
}

void FirstLaunchView::on_pushButtonBugreport_clicked()
{
	QDesktopServices::openUrl(QUrl("https://github.com/vcmi/vcmi/issues"));
}
