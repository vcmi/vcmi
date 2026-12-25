/*
 * StartGameTab.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include <QWidget>

namespace Ui
{
class StartGameTab;
}

enum class ETranslationStatus : int8_t;

class MainWindow;

class StartGameTab : public QWidget
{
	Q_OBJECT

	void refreshUpdateStatus();
	void refreshTranslation(ETranslationStatus status);
	void refreshMods();
	void refreshPresets();
	void refreshGameData();

	void changeEvent(QEvent *event) override;
	bool eventFilter(QObject * watched, QEvent * event) override;
	void updatePresetManagementLayout();
public:
	explicit StartGameTab(QWidget * parent = nullptr);
	~StartGameTab();

	void refreshState();

private slots:
	void on_buttonGameStart_clicked();
	void on_buttonUpdateCheck_clicked();
	void on_buttonUpdateAvailable_clicked();
	void on_buttonUpdateStatusHelp_clicked();
	void on_buttonGameEditor_clicked();
	void on_buttonImportFiles_clicked();
	void on_buttonInstallTranslation_clicked();
	void on_buttonActivateTranslation_clicked();
	void on_buttonUpdateMods_clicked();
	void on_buttonGameDataHelp_clicked();
	void on_buttonHelpImportFiles_clicked();
	void on_buttonInstallTranslationHelp_clicked();
	void on_buttonActivateTranslationHelp_clicked();
	void on_buttonUpdateModsHelp_clicked();
	void on_buttonChroniclesHelp_clicked();
	void on_buttonMissingSoundtrackHelp_clicked();
	void on_buttonMissingVideoHelp_clicked();
	void on_buttonMissingFilesHelp_clicked();
	void on_buttonMissingCampaignsHelp_clicked();
	void on_buttonInstallHdEditionHelp_clicked();
	void on_buttonInstallHdEdition_clicked();
	void on_buttonPresetExport_clicked();
	void on_buttonPresetImport_clicked();
	void on_buttonPresetNew_clicked();
	void on_buttonPresetDelete_clicked();
	void on_comboBoxModPresets_currentTextChanged(const QString &arg1);
	void on_buttonPresetRename_clicked();
	void on_buttonInstallGame_clicked();

	void clipboardDataChanged();
private:
	QStringList selectImportFiles();
	QStringList stageUnreadableFiles(const QStringList & files);
	void importPreparedFiles(const QStringList & files);
	QString missingGameDataMessage(const QLabel * label) const;

	/// labels of game data problems found by the last refresh
	QList<QLabel *> missingGameData;

	Ui::StartGameTab * ui;
};
