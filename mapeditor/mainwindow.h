#pragma once

#include <QMainWindow>
#include <QGraphicsScene>
#include <QStandardItemModel>
#include <QTableWidgetItem>
#include <QComboBox>
#include <QTranslator>
#include "mapcontroller.h"
#include "resourceExtractor/ResourceConverter.h"
#include "editorstartup.h"

class ObjectBrowser;
class ObjectBrowserProxyModel;
class MapSettings;

class CGObjectInstance;

namespace Ui
{
	class EditorMainWindow;
	const QString appName = "mapeditor";
}

class EditorMainWindow : public QMainWindow
{
	Q_OBJECT

	const QString mainWindowSizeSetting = "MainWindow/Size";
	const QString mainWindowPositionSetting = "MainWindow/Position";
	const QString lastDirectorySetting = "MainWindow/Directory";
	const QString recentlyOpenedFilesSetting = "MainWindow/RecentlyOpenedFiles";
	const QString objectBrowserListSetting = "MainWindow/ObjectBrowserList";
	const QString objectBrowserIconSizeSetting = "MainWindow/ObjectBrowserIconSize";

#ifdef ENABLE_QT_TRANSLATIONS
#endif

	EditorStartup startup;

public:
	explicit EditorMainWindow(QWidget *parent = nullptr);
	~EditorMainWindow();

	void initializeMap(bool isNew);

	void saveMap(bool force = false);
	bool openMap(const QString &);
	void openCampaign(const QString &);
	
	//MapView * mapView();

	void loadObjectsTree();

	void setStatusMessage(const QString & status);

	int getMapLevel() const {return mapLevel;}
	
	MapController controller;

	void loadTranslation();

	QAction * getActionPlayer(const PlayerColor &);

public slots:
	void switchDefaultPlayer(const PlayerColor &);

private slots:
	void on_actionOpen_triggered();
	
	void on_actionOpenRecent_triggered();

	void on_menuOpenRecent_aboutToShow();

	void on_actionSave_as_triggered();

	void on_actionCampaignEditor_triggered();

	void on_actionTemplateEditor_triggered();

	void on_actionNew_triggered();

	void on_actionSave_triggered();

	void on_actionErase_triggered();
	
	void on_actionUndo_triggered();

	void on_actionRedo_triggered();

	void on_actionPass_triggered(bool checked);

	void on_actionGrid_triggered(bool checked);

	void terrainButtonClicked(TerrainId terrain);
	void roadOrRiverButtonClicked(ui8 type, bool isRoad);
	void currentCoordinatesChanged(int x, int y);

	void on_filter_textChanged(const QString &arg1);

	void on_viewModeButton_toggled(bool checked);

	void on_zoomOutButton_clicked();

	void on_zoomInButton_clicked();

	void on_actionFill_triggered();

	void on_inspectorWidget_itemChanged(QTableWidgetItem *item);

	void on_actionMapSettings_triggered();

	void on_actionPlayers_settings_triggered();

	void on_actionValidate_triggered();

	void on_actionUpdate_appearance_triggered();

	void on_actionRecreate_obstacles_triggered();

	void on_actionMapLayer_triggered();
	void on_actionAddLevel_triggered();

	void on_actionCut_triggered();

	void on_actionCopy_triggered();

	void on_actionPaste_triggered();

	void on_actionExport_triggered();

	void on_actionTranslations_triggered();
	
	void on_actionh3m_converter_triggered();

	void on_actionh3c_converter_triggered();

    void on_actionExit_triggered();

    void on_actionLock_triggered();

	void on_actionUnlock_triggered();

	void on_actionZoom_in_triggered();

	void on_actionZoom_out_triggered();

	void on_actionZoom_reset_triggered();

	void on_toolLine_toggled(bool checked);

	void on_toolBrush2_toggled(bool checked);

	void on_toolBrush_toggled(bool checked);

	void on_toolBrush4_toggled(bool checked);

	void on_toolLasso_toggled(bool checked);

	void on_toolArea_toggled(bool checked);

	void on_toolFill_toggled(bool checked);

	void on_toolSelect_toggled(bool checked);

public slots:

	void objectBrowserSelected(const QModelIndex &selected);
	void loadInspector(CGObjectInstance * obj, bool switchTab);
	void mapChanged();
	void enableUndo(bool enable);
	void enableRedo(bool enable);
	void onSelectionMade(int level, bool anythingSelected);
	void onPlayersChanged();

	void displayStatus(const QString& message, int timeout = 2000);

private:
	void preparePreview(const QModelIndex & index);
	void addGroupIntoCatalog(const QString & groupName, bool staticOnly);
	void addGroupIntoCatalog(const QString & groupName, bool useCustomName, bool staticOnly, int ID);
	void addHandlerIntoCatalog(const QString & groupName, const std::string & handler);

	void updateToolIcons();
	void changeBrushState(int idx);
	void setTitle();
	
	void changeEvent(QEvent * event) override;
	void closeEvent(QCloseEvent *event) override;
	
	bool getAnswerAboutUnsavedChanges();

	void loadUserSettings();
	void saveUserSettings();

	void parseCommandLine(ExtractionOptions & extractionOptions);

	void updateRecentMenu(const QString & filenameSelect);
	void refreshLevelComboBoxes();

private:
	Ui::EditorMainWindow * ui;
	ObjectBrowserProxyModel * objectBrowser = nullptr;
	QGraphicsScene * scenePreview;
	MapSettings * mapSettings = nullptr;

	QList<QComboBox*> levelComboBoxes;
	
	QString filename;
	QString lastSavingDir;
	bool unsaved = false;

	QStandardItemModel objectsModel;

	int mapLevel = 0;
	QRectF initialScale;

	std::set<int> catalog;

	// command line options
	QString mapFilePath;			// FilePath to the H3 or VCMI map to open

	QTranslator translator;

	void dragEnterEvent(QDragEnterEvent* event) override;
	void dropEvent(QDropEvent* event) override;
};

