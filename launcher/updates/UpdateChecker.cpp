/*
 * UpdateChecker.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "UpdateChecker.h"

#include "../helper.h"
#include "../modManager/cdownloadmanager_moc.h"

#include "../../lib/CConfigHandler.h"
#include "../../lib/GameConstants.h"
#include "../../lib/json/JsonNode.h"

#ifdef VCMI_IOS
#include "iOS_utils.h"
#endif

/// returns empty string if the update service does not know this operating system
static QString operatingSystemName()
{
#if defined(VCMI_WINDOWS)
	return "windows";
#elif defined(VCMI_ANDROID)
	return "android";
#elif defined(VCMI_IOS)
	return "ios";
#elif defined(VCMI_MAC)
	return "macos";
#elif defined(Q_OS_LINUX)
	return "linux";
#else
	return {};
#endif
}

/// returns empty string if the update service does not know this architecture
static QString architectureName()
{
	static const QMap<QString, QString> names = {
		{"i386", "x86"},
		{"x86_64", "x64"},
		{"arm", "arm32"},
		{"arm64", "arm64"},
	};
	return names.value(QSysInfo::buildCpuArchitecture());
}

static QString distributionName(EUpdateDistribution distribution)
{
	switch(distribution)
	{
		case EUpdateDistribution::INSTALLER:
			return "installer";
		case EUpdateDistribution::PACKAGE:
			return "package";
		case EUpdateDistribution::GOOGLE_PLAY:
			return "googleplay";
		case EUpdateDistribution::FDROID:
			return "fdroid";
		case EUpdateDistribution::FLATPAK:
			return "flatpak";
		case EUpdateDistribution::TESTFLIGHT:
			return "testflight";
		case EUpdateDistribution::UNKNOWN:
			return "unknown";
	}
	throw std::runtime_error("Unknown update distribution");
}

#ifdef VCMI_ANDROID
static EUpdateDistribution distributionFromInstaller(const QString & installer)
{
	static const QStringList fdroidClients = {
		"org.fdroid.fdroid",
		"org.fdroid.basic",
		"com.looker.droidify",
		"com.machiav3lli.fdroid",
	};
	static const QStringList packageInstallers = {
		"com.google.android.packageinstaller",
		"com.android.packageinstaller",
	};

	if(installer == "com.android.vending")
		return EUpdateDistribution::GOOGLE_PLAY;
	if(fdroidClients.contains(installer))
		return EUpdateDistribution::FDROID;
	// installed from an APK file, e.g. through a browser or a file manager
	if(installer.isEmpty() || packageInstallers.contains(installer))
		return EUpdateDistribution::PACKAGE;
	return EUpdateDistribution::UNKNOWN;
}
#endif

/// same length as the commit in names of CI builds and in update service responses
static QString buildCommit()
{
	return QString(GameConstants::GIT_SHA1).left(7);
}

static bool isStableChannel()
{
	return QString(VCMI_UPDATE_CHANNEL) == "stable";
}

UpdateChecker::UpdateChecker(QObject * parent)
	: QObject(parent)
	, state(isEnabled() ? EUpdateCheckState::NOT_CHECKED : EUpdateCheckState::DISABLED)
{
}

bool UpdateChecker::isEnabled()
{
	// commit is "GITDIR-NOTFOUND" or similar for builds made without git
	static const QRegularExpression commitPattern("^[0-9a-f]{7}$");
	if(QString(VCMI_UPDATE_CHANNEL) == "none" || (!isStableChannel() && !commitPattern.match(buildCommit()).hasMatch()))
		return false;
	return !operatingSystemName().isEmpty() && !architectureName().isEmpty();
}

UpdateChecker::~UpdateChecker() = default;

std::optional<InstallerRegistration> UpdateChecker::findInstallerRegistration()
{
#ifdef VCMI_WINDOWS
	const QString launcherDirectory = QDir(QCoreApplication::applicationDirPath()).canonicalPath();

	// the installer runs in 32-bit mode, so machine-wide installs are registered in the 32-bit registry view
	for(const bool allUsers : {false, true})
	{
		const QString root = allUsers ? QLatin1String("HKEY_LOCAL_MACHINE") : QLatin1String("HKEY_CURRENT_USER");
		QSettings uninstallKeys(root + QLatin1String(R"(\Software\Microsoft\Windows\CurrentVersion\Uninstall)"), QSettings::Registry32Format);
		for(const QString & application : uninstallKeys.childGroups())
		{
			// suffix of all applications installed by Inno Setup
			if(!application.endsWith("_is1"))
				continue;

			const QString installLocation = uninstallKeys.value(application + "/InstallLocation").toString();
			if(installLocation.isEmpty())
				continue;

			if(QDir(installLocation).canonicalPath().compare(launcherDirectory, Qt::CaseInsensitive) == 0)
				return InstallerRegistration{installLocation, allUsers};
		}
	}
#endif
	return std::nullopt;
}

EUpdateDistribution UpdateChecker::getDistribution()
{
#if defined(VCMI_WINDOWS)
	return findInstallerRegistration() ? EUpdateDistribution::INSTALLER : EUpdateDistribution::PACKAGE;
#elif defined(VCMI_ANDROID)
	return distributionFromInstaller(Helper::getInstallerPackageName());
#elif defined(VCMI_IOS)
	return iOS_utils::isTestFlightBuild() ? EUpdateDistribution::TESTFLIGHT : EUpdateDistribution::UNKNOWN;
#elif defined(VCMI_MAC)
	return EUpdateDistribution::PACKAGE;
#elif defined(VCMI_FLATPAK)
	return EUpdateDistribution::FLATPAK;
#else
	// set by the AppImage runtime
	return qEnvironmentVariableIsSet("APPIMAGE") ? EUpdateDistribution::PACKAGE : EUpdateDistribution::UNKNOWN;
#endif
}

void UpdateChecker::check()
{
	if(state == EUpdateCheckState::DISABLED || state == EUpdateCheckState::CHECKING)
		return;

	QUrlQuery query;
	query.addQueryItem("version", VCMI_VERSION_STRING);
	query.addQueryItem("os", operatingSystemName());
	query.addQueryItem("arch", architectureName());
	query.addQueryItem("dist", distributionName(getDistribution()));
	query.addQueryItem("lang", QString::fromStdString(settings["general"]["language"].String()));
	if(!isStableChannel())
	{
		query.addQueryItem("channel", VCMI_UPDATE_CHANNEL);
		query.addQueryItem("commit", buildCommit());
	}

	QUrl url(QString::fromStdString(settings["launcher"]["updateConfigUrl"].String()));
	url.setQuery(query);
	logGlobal->info("Checking for updates: %s", url.toString().toStdString());

	// download manager does not reset its list of downloads and errors
	downloadManager = std::make_unique<CDownloadManager>();
	connect(downloadManager.get(), &CDownloadManager::finished, this, [this](const QStringList & savedFiles, const QStringList &, const QStringList & errors)
	{
		onDownloadFinished(savedFiles, errors);
	});
	downloadManager->downloadFile(url, "autoupdate.json");
	setState(EUpdateCheckState::CHECKING);
}

void UpdateChecker::onDownloadFinished(const QStringList & savedFiles, const QStringList & errors)
{
	if(savedFiles.isEmpty())
	{
		errorMessage = errors.join("\n");
		logGlobal->warn("Failed to check for updates: %s", errorMessage.toStdString());
		setState(EUpdateCheckState::FAILED);
		return;
	}

	QFile file(savedFiles.front());
	if(!file.open(QFile::ReadOnly))
	{
		errorMessage = file.errorString();
		logGlobal->warn("Failed to read update information: %s", errorMessage.toStdString());
		setState(EUpdateCheckState::FAILED);
		return;
	}
	const QByteArray data = file.readAll();
	file.close();
	file.remove();

	try
	{
		parseResponse(data);
	}
	catch(const std::runtime_error & e)
	{
		errorMessage = QString::fromStdString(e.what());
		logGlobal->warn("Invalid update information: %s", e.what());
		setState(EUpdateCheckState::FAILED);
	}
}

void UpdateChecker::parseResponse(const QByteArray & data)
{
	JsonParsingSettings parserSettings;
	parserSettings.mode = JsonParsingSettings::JsonFormatMode::JSON;
	parserSettings.strict = true;

	// update service always sends valid responses, strict parsing rejects foreign pages, e.g. from captive portals
	const JsonNode response(data.data(), data.size(), parserSettings, "update information");

	if(response["status"].String() != "update")
	{
		setState(EUpdateCheckState::NO_UPDATE);
		return;
	}

	UpdateInfo result;
	result.version = QString::fromStdString(response["version"].String());
	// builds of beta and develop channels share their version, commit tells them apart
	const QString commit = QString::fromStdString(response["commit"].String());
	if(!commit.isEmpty())
		result.version += "." + commit;
	result.date = QString::fromStdString(response["date"].String());
	result.changelog = QString::fromStdString(response["changelog"].String());
	for(const auto & note : response["notes"].Vector())
		result.notes.push_back(QString::fromStdString(note.String()));

	// both URLs are opened in the browser
	const QUrl changelogUrl(QString::fromStdString(response["changelogUrl"].String()));
	if(changelogUrl.scheme() == "https")
		result.changelogUrl = changelogUrl;
	else
		logGlobal->warn("Ignoring changelog URL '%s'", changelogUrl.toString().toStdString());

	const QUrl url(QString::fromStdString(response["url"].String()));
	const bool urlAllowed = url.scheme() == "https" && url.host() == "download.vcmi.eu";
	if(!url.isEmpty() && !urlAllowed)
		logGlobal->warn("Ignoring download URL '%s'", url.toString().toStdString());

	// actions unknown to this version are handled as a download if there is a file, as an external update otherwise
	const std::string & action = response["action"].String();
	if(urlAllowed && action != "external")
	{
		result.action = EUpdateAction::DOWNLOAD;
		result.url = url;
	}

	if(result.action == EUpdateAction::DOWNLOAD && action == "install")
	{
		static const QRegularExpression sha256Pattern("^[0-9a-f]{64}$");
		const QString sha256 = QString::fromStdString(response["sha256"].String());
		const qint64 size = response["size"].Integer();

		if(sha256Pattern.match(sha256).hasMatch() && size > 0)
		{
			result.action = EUpdateAction::INSTALL;
			result.sha256 = sha256;
			result.size = size;
		}
		else
			logGlobal->warn("Installer without valid hash and size, offering download instead");
	}

	update = result;
	setState(EUpdateCheckState::UPDATE_AVAILABLE);
}

void UpdateChecker::setState(EUpdateCheckState newState)
{
	state = newState;
	emit stateChanged();
}

EUpdateCheckState UpdateChecker::getState() const
{
	return state;
}

const UpdateInfo & UpdateChecker::getUpdate() const
{
	return update;
}

const QString & UpdateChecker::getErrorMessage() const
{
	return errorMessage;
}
