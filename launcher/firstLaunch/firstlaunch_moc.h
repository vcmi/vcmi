/*
 * firstlaunch_moc.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once
#include "../StdInc.h"

#include "../demo.h"
#include "datamigration.h"

namespace Ui
{
class FirstLaunchView;
}

class CModListView;
class MainWindow;
class ProgressOverlay;
class QButtonGroup;

class FirstLaunchView : public QWidget, public IDemoInstallerCallback
{
	Q_OBJECT

	std::unique_ptr<DemoInstaller> demo;
	ProgressOverlay * demoOverlay = nullptr;
	bool demoDataActive = false;
	bool mergedDemoDataActive = false;
	bool demoDownloadAvailable = false;
	bool demoAvailabilityCheckStarted = false;
	bool modPresetAvailable = false;
	QString detectedHeroesInstallPath;
	QString detectedHeroesInstallSource;
	QString detectedHeroesInstallEdition;

	// IDemoInstallerCallback
	void onInstallFinished() override;
	void onInstallError() override;
	void onInstallProgress(float percent) override;
	void onDemoAvailabilityChecked(bool available) override;

	void changeEvent(QEvent *event) override;
	CModListView * getModView();

	void activateTabLanguage();
	void activateTabWelcome();
	void activateTabDataMigration();
	void activateTabHeroesData(bool autoAdvance = true);
	void activateTabModPreset();
	void activateTabFinish();
	void exitSetup(bool goToMods);
	
	// Tab Language
	void languageSelected(const QString & languageCode);

	// Tab Data Migration
	/// Set only if setup should offer transfer of data from legacy location
	std::optional<DataMigration> dataMigration;

	void dataMigrationUpdate();
	QString dataMigrationBlockerText(DataMigration::Blocker blocker) const;
	/// Exception text for log, in UTF-8
	static std::string describeError(const std::exception & e);
	void restartAfterDataMigration();

	// Tab Heroes III Data
	bool heroesDataDetect(bool checkDemo);

	void heroesDataMissing();
	void heroesDataDetected();
	void heroesDemoDataDetected();

	QString getHeroesInstallDir();
	void extractGogData();
	void extractGogDataAsync(QString filePathBin, QString filePathExe);
	ProgressOverlay * createOverlay(const QString & title, bool indeterminate = true);
	bool performCopyFlow(const QString& path, ProgressOverlay* overlay, bool removeSource);
	void copyHeroesData(const QString & path = {}, bool removeSource = false);
	void checkDemoDownloadAvailability();
	void setDemoDownloadAvailable(bool available);

	// Tab Mod Preset
	struct ModPreset
	{
		QString modID;
		const char * name;
		const char * description;
		bool checkedByDefault = false;
		QToolButton * button = nullptr;
		QLabel * descriptionLabel = nullptr;
	};

	QVector<ModPreset> modPresets;
	std::unique_ptr<QButtonGroup> requiredPresetGroup;
	std::unique_ptr<QButtonGroup> requiredTranslationGroup;

	void modPresetUpdate();
	bool checkCanInstallPreset(const QString & modID);
	void loadModPresets();
	void createModPresetWidgets();
	void updateModPresetTexts();

	QString findTranslationModName();

	bool checkCanInstallTranslation();
	bool checkCanInstallMergedDemo();
	bool checkCanInstallMod(const QString & modID);

public:
	explicit FirstLaunchView(QWidget * parent = nullptr);
	~FirstLaunchView() override;

	void setMainWindow(MainWindow * mainWindow_) { mainWindow = mainWindow_; }
	void enterSetup(bool showGameData = false);

	// Tab Heroes III Data
	bool heroesDataUpdate(bool checkDemo);

    bool needPostCopyCheckExe;
    bool needPostCopyCheckBin;

    QString checkFileMagic(const QString &filename, const QString &filter, const QByteArray &magic, const QString &ext, bool &openFailed) const;

public slots:

private slots:

	void on_listWidgetLanguage_currentRowChanged(int currentRow);
	void on_pushButtonLanguageNext_clicked();
	void on_pushButtonWelcomeBack_clicked();
	void on_pushButtonWelcomeNext_clicked();
	void on_pushButtonMigrationMove_clicked();
	void on_pushButtonMigrationCopy_clicked();
	void on_pushButtonMigrationFresh_clicked();
	void on_pushButtonMigrationBack_clicked();
	void on_pushButtonDataNext_clicked();
	void on_pushButtonDataBack_clicked();

	void on_pushButtonDataSearch_clicked();
	void on_pushButtonDataSearchHelp_clicked();
	void on_pushButtonDataUserOpen_clicked();
	void on_pushButtonDataSystemOpen_clicked();
	void on_pushButtonDataDetected_clicked();
	void on_pushButtonDataDetectedHelp_clicked();

	void on_pushButtonDemo_clicked();
	void on_pushButtonDemoHelp_clicked();

	void on_pushButtonDataCopy_clicked();
	void on_pushButtonDataCopyHelp_clicked();

	void on_pushButtonGogInstall_clicked();
	void on_pushButtonGogHelp_clicked();

	void on_pushButtonPresetBack_clicked();

	void on_pushButtonPresetNext_clicked();
	void on_pushButtonFinishBack_clicked();
	void on_pushButtonFinish_clicked();

	void on_pushButtonDiscord_clicked();

	void on_pushButtonGithub_clicked();
	void on_pushButtonDocumentation_clicked();
	void on_pushButtonBugreport_clicked();

private:
	std::unique_ptr<Ui::FirstLaunchView> ui;
	MainWindow * mainWindow;
};
