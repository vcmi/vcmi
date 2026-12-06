/*
 * UpdateInstaller.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include <QObject>

#include "UpdateChecker.h"

class CDownloadManager;

enum class EUpdateInstallState : int8_t
{
	IDLE,
	DOWNLOADING,
	FAILED
};

/// Downloads the installer of an update with the INSTALL action, verifies it and runs it, closing the launcher
class UpdateInstaller : public QObject
{
	Q_OBJECT

	std::unique_ptr<CDownloadManager> downloadManager;
	EUpdateInstallState state = EUpdateInstallState::IDLE;
	UpdateInfo update;
	QString errorMessage;

	static QString installerPath();

	void setState(EUpdateInstallState newState);
	void fail(const QString & message);
	void onDownloadFinished(const QStringList & savedFiles, const QStringList & errors);
	QString verifyInstaller(const QString & path) const;
	bool runInstaller(const QString & path);

public:
	/// removes the installer left over from a previous update
	explicit UpdateInstaller(QObject * parent);
	~UpdateInstaller() override;

	void install(const UpdateInfo & update);
	/// aborts the download and removes the partially downloaded file
	void cancel();

	EUpdateInstallState getState() const;
	/// valid in FAILED state
	const QString & getErrorMessage() const;

signals:
	void stateChanged();
	void downloadProgress(qint64 received, qint64 total);
};
