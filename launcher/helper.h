/*
 * helper.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QMap>

class QObject;
class MainWindow;
class ZipArchive;

namespace Helper
{
	inline const QStringList userConfigFiles = {
		"settings.json",
		"persistentStorage.json",
		"modSettings.json",
		"keyBindingsConfig.json",
	};

	void loadSettings();
	void reLoadSettings();

	/// Collect configuration backups for one import before replacing any files.
	class ConfigImport
	{
		Q_DECLARE_TR_FUNCTIONS(Helper::ConfigImport)
		const QDir directory;
		const QStringList existing = directory.entryList(QDir::Files);
		QMap<QString, QByteArray> files;
		QMap<QString, QByteArray> replacements;
		QStringList failed;

		void readFile(const QString & path, const QString & name, bool fromArchive);

	public:
		ConfigImport();
		void addFile(const QString & path, const QString & fileName);
		bool addArchive(ZipArchive & archive, const std::vector<std::string> & entries, const QStringList & excludedDirs);
		bool confirm(QWidget * parent, bool hasOtherData);
		void apply(QWidget * parent);
	};

	void enableScrollBySwiping(QObject * scrollTarget);
	QString getRealPath(QString path);
	bool isSafeArchivePath(const std::string & path);
	bool performNativeCopy(QString src, QString dst);
	QString createFile(QString target, QString fileName, QString mime);
	void revealDirectoryInFileBrowser(QString path);
	MainWindow * getMainWindow();
	void keepScreenOn(bool isEnabled);
	/// on Android, gamepad input is handled by the activity - tell it whether starting the game is possible right now
	void allowGamepadStart(bool isEnabled);
	void openPhysicalKeyboardSettings();
	bool hasPhysicalKeyboardSettings();
	bool canUseFolderPicker();
	void nativeFolderPicker(QWidget *parent, std::function<void(QString)>&& cb);
	QStringList findFilesForCopy(const QString &treeUri);
	void sendFileToApp(QString path);
	/// looks up a Steam game's install directory by AppID (Windows only - returns empty string elsewhere or if not found)
	QString findSteamGameInstallDir(const QString & appId, const QString & fallbackInstallDir = QString());
#ifdef VCMI_ANDROID
	/// package name of the app that installed VCMI, e.g. a store; empty if not recorded
	QString getInstallerPackageName();
#endif
}
