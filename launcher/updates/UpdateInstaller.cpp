/*
 * UpdateInstaller.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "UpdateInstaller.h"

#include "../modManager/cdownloadmanager_moc.h"
#include "../../vcmiqt/launcherdirs.h"

#include "../../lib/VCMIDirs.h"

#ifdef VCMI_WINDOWS
#include <QProcess>
#endif

static const QString installerFileName = "vcmi-update-installer.exe";

UpdateInstaller::UpdateInstaller(QObject * parent)
	: QObject(parent)
{
	// the installer may still be running when it restarts the launcher; it is then removed on the next start
	if(QFile::exists(installerPath()) && !QFile::remove(installerPath()))
		logGlobal->info("Could not remove installer of a previous update: %s", installerPath().toStdString());
}

UpdateInstaller::~UpdateInstaller() = default;

QString UpdateInstaller::installerPath()
{
	return QString{QLatin1String{"%1/%2"}}.arg(CLauncherDirs::downloadsPath(), installerFileName);
}

void UpdateInstaller::install(const UpdateInfo & newUpdate)
{
	if(newUpdate.action != EUpdateAction::INSTALL)
		throw std::runtime_error("Update can not be installed by the launcher");
	if(state == EUpdateInstallState::DOWNLOADING)
		return;

	update = newUpdate;
	logGlobal->info("Downloading update installer: %s", update.url.toString().toStdString());

	// download manager does not reset its list of downloads and errors
	downloadManager = std::make_unique<CDownloadManager>();
	connect(downloadManager.get(), &CDownloadManager::downloadProgress, this, [this](const QString &, qint64 received, qint64 total)
	{
		emit downloadProgress(received, total);
	});
	connect(downloadManager.get(), &CDownloadManager::finished, this, [this](const QStringList & savedFiles, const QStringList &, const QStringList & errors)
	{
		onDownloadFinished(savedFiles, errors);
	});
	downloadManager->downloadFile(update.url, installerFileName, update.size);
	setState(EUpdateInstallState::DOWNLOADING);
}

void UpdateInstaller::cancel()
{
	if(state != EUpdateInstallState::DOWNLOADING)
		return;

	logGlobal->info("Update download cancelled");
	downloadManager.reset();
	setState(EUpdateInstallState::IDLE);
}

void UpdateInstaller::onDownloadFinished(const QStringList & savedFiles, const QStringList & errors)
{
	if(savedFiles.isEmpty())
	{
		fail(errors.join("\n"));
		return;
	}

	const QString problem = verifyInstaller(savedFiles.front());
	if(!problem.isEmpty())
	{
		QFile::remove(savedFiles.front());
		fail(problem);
		return;
	}

	if(runInstaller(savedFiles.front()))
		QCoreApplication::quit();
}

QString UpdateInstaller::verifyInstaller(const QString & path) const
{
	QFile file(path);
	if(!file.open(QFile::ReadOnly))
		return file.errorString();

	if(file.size() != update.size)
		return tr("Downloaded file has size %1 instead of %2").arg(file.size()).arg(update.size);

	QCryptographicHash hash(QCryptographicHash::Sha256);
	if(!hash.addData(&file))
		return file.errorString();

	if(QString::fromLatin1(hash.result().toHex()) != update.sha256)
		return tr("Downloaded file is damaged");

	return {};
}

bool UpdateInstaller::runInstaller(const QString & path)
{
#ifdef VCMI_WINDOWS
	const auto registration = UpdateChecker::findInstallerRegistration();
	if(!registration)
	{
		fail(tr("VCMI installation was not found"));
		return false;
	}

	const QString logPath = pathToQString(VCMIDirs::get().userLogsPath() / "VCMI_update.log");

	// /LAUNCH restarts the launcher once the installer finishes; restarting closed applications as well would start a second one
	const QStringList arguments = {
		"/SILENT",
		"/LAUNCH",
		"/NORESTART",
		"/NORESTARTAPPLICATIONS",
		registration->allUsers ? "/ALLUSERS" : "/CURRENTUSER",
		"/DIR=" + QDir::toNativeSeparators(registration->location),
		"/LOG=" + QDir::toNativeSeparators(logPath),
	};

	logGlobal->info("Starting update installer: %s %s", path.toStdString(), arguments.join(" ").toStdString());
	if(!QProcess::startDetached(path, arguments))
	{
		fail(tr("Failed to start the installer"));
		return false;
	}
	return true;
#else
	// QProcess is not available on iOS, and installers exist only for Windows
	fail(tr("VCMI installation was not found"));
	return false;
#endif
}

void UpdateInstaller::fail(const QString & message)
{
	errorMessage = message;
	logGlobal->warn("Failed to install update: %s", message.toStdString());
	setState(EUpdateInstallState::FAILED);
}

void UpdateInstaller::setState(EUpdateInstallState newState)
{
	state = newState;
	emit stateChanged();
}

EUpdateInstallState UpdateInstaller::getState() const
{
	return state;
}

const QString & UpdateInstaller::getErrorMessage() const
{
	return errorMessage;
}
