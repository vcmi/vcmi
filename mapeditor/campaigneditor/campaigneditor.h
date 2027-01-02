/*
 * campaigneditor.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once
#include <QWidget>

#include "campaignview.h"

#include "../StdInc.h"
#include "../../lib/constants/EntityIdentifiers.h"

class Campaign;
class CMap;
class EditorCallback;


namespace Ui {
class CampaignEditor;
}

class CampaignEditor : public QWidget
{
	Q_OBJECT

public:
	explicit CampaignEditor(EditorCallback * cb, QWidget * mainWindow);
	~CampaignEditor();

	void redraw();

	static void showCampaignEditor(QWidget *parent, EditorCallback * cb);
	static void showCampaignEditor(QWidget *parent, const QString &campaignFile, EditorCallback * cb);
	static std::unique_ptr<CMap> tryToOpenMap(QWidget* parent, std::shared_ptr<Campaign> state, CampaignScenarioID scenario, EditorCallback * cb);

private slots:
	void on_actionOpen_triggered();
	void on_actionOpenSet_triggered();
	void on_actionSave_as_triggered();
	void on_actionNew_triggered();
	void on_actionSave_triggered();
	void on_actionCampaignProperties_triggered();
	void on_actionScenarioProperties_triggered();
    void on_actionExit_triggered();

private:
	bool getAnswerAboutUnsavedChanges();
	void setTitle();
	void changed();
	bool validate();
	void saveCampaign();
	void loadCampaignFile(const QString & filenameSelect);
	/// Swaps in the campaign being edited, keeping its texts installed in the editor translator
	void setCampaign(std::shared_ptr<Campaign> newState);

	void closeEvent(QCloseEvent *event) override;
	void changeEvent(QEvent *event) override;
	void dragEnterEvent(QDragEnterEvent *event) override;
	void dropEvent(QDropEvent *event) override;

	/// Shown again on close. Not a parent: Windows gives no taskbar button to windows owned by a hidden one
	QPointer<QWidget> mainWindow;
	Ui::CampaignEditor *ui;

	std::unique_ptr<CampaignScene> campaignScene;

	QString filename;
	bool unsaved = false;
	CampaignScenarioID selectedScenario;
	std::shared_ptr<Campaign> campaign;
	EditorCallback * cb;
};
