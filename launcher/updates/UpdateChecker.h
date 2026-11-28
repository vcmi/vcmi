/*
 * UpdateChecker.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include <QObject>
#include <QUrl>

class CDownloadManager;

/// Source the running build was installed from, as reported to the update service
enum class EUpdateDistribution : int8_t
{
	INSTALLER,
	PACKAGE,
	GOOGLE_PLAY,
	FDROID,
	FLATPAK,
	TESTFLIGHT,
	UNKNOWN
};

enum class EUpdateAction : int8_t
{
	INSTALL,
	DOWNLOAD,
	EXTERNAL ///< update happens outside of the launcher, e.g. through a store
};

enum class EUpdateCheckState : int8_t
{
	DISABLED, ///< see UpdateChecker::isEnabled
	NOT_CHECKED,
	CHECKING,
	FAILED,
	NO_UPDATE,
	UPDATE_AVAILABLE
};

struct UpdateInfo
{
	QString version;
	QString date;
	EUpdateAction action = EUpdateAction::EXTERNAL;
	QUrl url; ///< file to download, set for INSTALL and DOWNLOAD
	QString sha256; ///< hash of the file, set for INSTALL
	qint64 size = 0; ///< size of the file, set for INSTALL
	QStringList notes;
	QString changelog; ///< Markdown
	QUrl changelogUrl;
};

/// Installation made by the VCMI Windows installer
struct InstallerRegistration
{
	QString location; ///< InstallLocation of the uninstall key
	bool allUsers = false; ///< registered for all users of the computer instead of only the current user
};

/// Queries the update service for a newer version of VCMI
class UpdateChecker : public QObject
{
	Q_OBJECT

	std::unique_ptr<CDownloadManager> downloadManager;
	EUpdateCheckState state;
	UpdateInfo update;
	QString errorMessage;

	void setState(EUpdateCheckState newState);
	void onDownloadFinished(const QStringList & savedFiles, const QStringList & errors);
	void parseResponse(const QByteArray & data);

public:
	explicit UpdateChecker(QObject * parent);
	~UpdateChecker() override;

	/// false for builds of a channel other than stable, or for a platform unknown to the update service
	static bool isEnabled();

	/// starts a check, unless checks are disabled or a check is already running
	void check();

	EUpdateCheckState getState() const;
	/// valid in UPDATE_AVAILABLE state
	const UpdateInfo & getUpdate() const;
	/// valid in FAILED state
	const QString & getErrorMessage() const;

	static EUpdateDistribution getDistribution();
	/// returns nullopt if the running build was not installed by the Windows installer
	static std::optional<InstallerRegistration> findInstallerRegistration();

signals:
	void stateChanged();
};
