/*
 * modstatecontroller.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "modstatecontroller.h"

#include "modstatemodel.h"

#include "../../lib/VCMIDirs.h"
#include "../../lib/CConfigHandler.h"
#include "../../lib/ScopeGuard.h"
#include "../../lib/filesystem/Filesystem.h"
#include "../../lib/filesystem/CZipLoader.h"
#include "../../lib/modding/CModHandler.h"
#include "../../lib/modding/IdentifierStorage.h"
#include "../../lib/modding/ModScope.h"
#include "../../lib/json/JsonNode.h"
#include "../../lib/texts/Languages.h"

#include "../../vcmiqt/jsonutils.h"
#include "../../vcmiqt/launcherdirs.h"

#include <QRegularExpression>

namespace
{
bool isSafeArchivePath(const std::string & path)
{
	// ZIP paths use forward slashes on every platform.
	if(path.empty() || path.front() == '/' || path.find_first_of("\\:") != std::string::npos)
		return false;

	return path != ".." && !path.starts_with("../") && !path.ends_with("/..")
		&& path.find("/../") == std::string::npos;
}

void findContentArchives(const QDir & currentDir, QVector<QString> & archives)
{
	const QFileInfoList entries = currentDir.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);
	for(const QFileInfo & entry : entries)
	{
		if(entry.isDir())
		{
			findContentArchives(QDir(entry.absoluteFilePath()), archives);
			continue;
		}

		if(entry.fileName().compare("content.zip", Qt::CaseInsensitive) == 0)
			archives.push_back(entry.absoluteFilePath());
	}
}

bool extractContentArchives(ModStateController * controller, const QString & modName, const QString & modPath)
{
	QVector<QString> archives;
	findContentArchives(QDir(modPath), archives);

	for(qint64 archiveIndex = 0; archiveIndex < archives.size(); ++archiveIndex)
	{
		controller->contentExtractionProgress(modName, archiveIndex + 1, archives.size());
		qApp->processEvents();

		const QString archivePath = archives[archiveIndex];
		const QFileInfo archiveInfo(archivePath);
		const QString contentDirPath = archiveInfo.dir().filePath("content");

		QDir contentDir(contentDirPath);
		if(!contentDir.exists() && !archiveInfo.dir().mkpath("content"))
		{
			logGlobal->error("Failed to create content directory for '%s'", archivePath.toStdString().c_str());
			return false;
		}

		auto futureExtract = std::async(std::launch::async, [archivePath, contentDirPath]()
		{
			ZipArchive archive(qstringToPath(archivePath));
			for(const auto & file : archive.listFiles())
			{
				if(!isSafeArchivePath(file) || !archive.extract(qstringToPath(contentDirPath), file))
				{
					logGlobal->error("Failed to extract '%s' from '%s'", file, archivePath.toStdString().c_str());
					return false;
				}
			}
			return true;
		});

		while(futureExtract.wait_for(std::chrono::milliseconds(10)) != std::future_status::ready)
		{
			qApp->processEvents();
		}

		if(!futureExtract.get())
			return false;

		if(!QFile::remove(archivePath))
		{
			logGlobal->error("Failed to remove extracted archive '%s'", archivePath.toStdString().c_str());
			return false;
		}
	}

	controller->contentExtractionProgress(modName, archives.size(), archives.size());
	qApp->processEvents();
	return true;
}

bool extractNestedModArchives(ModStateController * controller, const QString & modName, const QString & modPath)
{
	try
	{
		return extractContentArchives(controller, modName, modPath);
	}
	catch(const std::runtime_error & e)
	{
		logGlobal->error("Failed to extract nested mod archive. Reason: %s", e.what());
		return false;
	}
}
}

std::vector<ModStateController::ArchiveMod> ModStateController::detectMods(const std::vector<std::string> & files,
                                                                        const QString & archiveId)
{
	std::set<std::string> roots;
	for(const auto & file : files)
	{
		const auto slash = file.rfind('/');
		const auto nameStart = slash == std::string::npos ? 0 : slash + 1;
		if(boost::iequals(std::string_view{file}.substr(nameStart), "mod.json"))
			roots.insert(file.substr(0, nameStart));
	}

	std::vector<ArchiveMod> mods;
	std::string parent;
	for(const auto & root : roots)
	{
		// Sorted prefixes put a mod before all of its submods, even in a mixed-depth collection.
		if(!mods.empty() && root.starts_with(parent))
			continue;
		parent = root;

		// ZipArchive lists files in name order, so each mod occupies one contiguous range.
		const auto first = std::lower_bound(files.begin(), files.end(), root);
		const auto last = std::find_if_not(first, files.end(), [&root](const auto & file)
		{
			return file.starts_with(root);
		});
		QString directory = QString::fromStdString(root);
		directory.chop(1); // Remove the trailing slash.
		mods.push_back({directory.section('/', -1).toLower(), directory, {first, last}});
	}

	// Single-mod downloads use the archive name unless explicitly packaged under Mods/.
	if(mods.size() == 1)
	{
		auto & mod = mods.front();
		const QString parentPath = mod.directory.section('/', 0, -2);
		if(!parentPath.split('/').contains("Mods", Qt::CaseInsensitive))
			mod.id = archiveId;
	}
	return mods;
}


std::vector<std::string> ModStateController::detectConfigFiles(const std::vector<std::string> & files,
                                                             const std::vector<ArchiveMod> & mods)
{
	std::map<std::string, std::vector<std::string>> candidates;
	size_t minDepth = std::string::npos;
	for(const auto & file : files)
	{
		if(!boost::iends_with(file, ".json"))
			continue;

		const auto slash = file.rfind('/');
		const auto nameStart = slash == std::string::npos ? 0 : slash + 1;
		const auto name = std::string_view{file}.substr(nameStart);
		if(!boost::iequals(name, "settings.json") && !boost::iequals(name, "persistentStorage.json")
			&& !boost::iequals(name, "modSettings.json"))
			continue;

		if(!isSafeArchivePath(file))
		{
			logGlobal->warn("Ignoring unsafe configuration path '%s'", file);
			continue;
		}

		const auto root = file.substr(0, nameStart);
		const auto depth = static_cast<size_t>(std::count(root.begin(), root.end(), '/'));
		if(depth > minDepth)
			continue;

		// A backup at the archive root may coexist with a separate Mods/ directory.
		const auto belongsToMod = [&root](const ArchiveMod & mod)
		{
			if(mod.directory.isEmpty())
				return true;
			const auto prefix = mod.directory.toStdString() + '/';
			return !root.empty() && (root.starts_with(prefix) || prefix.starts_with(root));
		};
		if(std::any_of(mods.begin(), mods.end(), belongsToMod))
			continue;

		if(depth < minDepth)
		{
			minDepth = depth;
			candidates.clear();
		}
		candidates[root].push_back(file);
	}

	if(candidates.size() == 1)
		return candidates.begin()->second;
	if(!candidates.empty())
		logGlobal->warn("Archive contains configuration files in more than one directory, skipping them");
	return {};
}

QString ModStateController::modIdFromArchivePath(const QString & archivePath, bool removeGithubSuffix)
{
	// '.' separates a mod from its submods, so the game ignores mod directories that contain it
	QString name = QFileInfo(archivePath).fileName().section('.', 0, 0).toLower();
	if(removeGithubSuffix)
	{
		name.remove(QRegularExpression("-[0-9a-f]{40}$"));
		name.remove(QRegularExpression("-vcmi-.+$"));
		name.remove(QRegularExpression("-main$"));
	}
	return name;
}


ModStateController::ModStateController(std::shared_ptr<ModStateModel> modList)
	: modList(modList)
{
}

ModStateController::~ModStateController() = default;

void ModStateController::setRepositoryData(const JsonNode & repomap)
{
	modList->setRepositoryData(repomap);
}

bool ModStateController::addError(QString modname, QString message)
{
	recentErrors.push_back(QString("%1: %2").arg(modname).arg(message));
	return false;
}

QStringList ModStateController::getErrors()
{
	QStringList ret = recentErrors;
	recentErrors.clear();
	return ret;
}

bool ModStateController::uninstallMod(QString modname)
{
	return canUninstallMod(modname) && doUninstallMod(modname);
}

bool ModStateController::enableMods(QStringList modlist)
{
	for (const auto & modname : modlist)
		if (!canEnableMod(modname))
			return false;

	modList->doEnableMods(modlist);
	return true;
}

bool ModStateController::disableMod(QString modname)
{
	if (!canDisableMod(modname))
		return false;
	modList->doDisableMod(modname);
	return true;
}

bool ModStateController::canUninstallMod(QString modname)
{
	auto mod = modList->getMod(modname);

	if(mod.isSubmod())
		return addError(modname, tr("Can not uninstall submod"));

	if(!mod.isInstalled())
		return addError(modname, tr("Mod is not installed"));

	if(!isModManageable(modname))
		return addError(modname, getUnmanageableReason(modname));

	return true;
}

QString ModStateController::getUnmanageableReason(const QString & modname)
{
	const QString modDirectory = findModDirectory(modname.section('.', 0, 0));

	if(modDirectory.isEmpty())
		return tr("Mod is not located in user data directory and can not be managed by launcher");

	// .git may also be a file, in case of git worktrees and submodules
	if(QFileInfo::exists(modDirectory + "/.git"))
		return tr("Mod directory is a git repository and can not be managed by launcher");

	return {};
}

bool ModStateController::isModManageable(QString modname)
{
	return getUnmanageableReason(modname).isEmpty();
}

bool ModStateController::canEnableMod(QString modname)
{
	if (!modList->isModExists(modname))
		return false;

	auto mod = modList->getMod(modname);

	if(modList->isModEnabled(modname))
		return addError(modname, tr("Mod is already enabled"));

	if(!mod.isInstalled())
		return addError(modname, tr("Mod must be installed first"));

	//check for compatibility
	if(!mod.isCompatible())
		return addError(modname, tr("Mod is not compatible, please update VCMI and check the latest mod revisions"));

	if (mod.isTranslation() && Languages::getPreferredLanguage() != mod.getBaseLanguage().toStdString())
		return addError(modname, tr("Can not enable translation mod for a different language!"));

	for(const auto & modEntry : mod.getDependencies())
	{
		if(!modList->isModExists(modEntry)) // required mod is not available
			return addError(modname, tr("Required mod %1 is missing").arg(modEntry));
	}

	return true;
}

bool ModStateController::canDisableMod(QString modname)
{
	auto mod = modList->getMod(modname);

	if(!modList->isModEnabled(modname))
		return addError(modname, tr("Mod is already disabled"));

	if(!mod.isInstalled())
		return addError(modname, tr("Mod must be installed first"));

	return true;
}

QString ModStateController::getStagingPath(const QString & modname)
{
	return CLauncherDirs::modsPath() + "/." + modname + ".staging";
}

QString ModStateController::getBackupPath(const QString & modname)
{
	return CLauncherDirs::modsPath() + "/." + modname + ".backup";
}

QString ModStateController::findModDirectory(const QString & modname)
{
	const QDir modsDir(CLauncherDirs::modsPath());
	for(const auto & entry : modsDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
		if(entry.compare(modname, Qt::CaseInsensitive) == 0)
			return modsDir.filePath(entry);
	return {};
}

QStringList ModStateController::installMods(ZipArchive & archive, const std::vector<ArchiveMod> & mods)
{
	QStringList installed;
	QSet<QString> seen;
	int current = 0;
	for(const auto & mod : mods)
	{
		++current;
		if(seen.contains(mod.id))
		{
			addError(mod.id, tr("Duplicate mod ID in archive"));
			continue;
		}
		seen.insert(mod.id);

		logGlobal->info("Installing mod '%s'", mod.id.toStdString());
		emit modInstallationStarted(mod.id, current, static_cast<int>(mods.size()));
		try
		{
			if(installMod(archive, mod))
				installed.push_back(mod.id);
		}
		catch(const std::runtime_error & e)
		{
			addError(mod.id, QString::fromUtf8(e.what()));
		}
	}
	return installed;
}

bool ModStateController::installMod(ZipArchive & archive, const ArchiveMod & mod)
{
	const QString & modname = mod.id;
	if(modname.isEmpty() || modname.contains('.') || modname.contains('/') || modname.contains('\\')
		|| modname.contains(':') || ModScope::isScopeReserved(modname.toStdString()))
		return addError(modname, tr("Invalid mod ID in archive"));

	if(modList->isModInstalled(modname) && !isModManageable(modname))
		return addError(modname, getUnmanageableReason(modname));

	const QString stagingPath = getStagingPath(modname);
	const QString backupPath = getBackupPath(modname);

	// leftovers of an installation that was interrupted, e.g. by a crash
	for(const auto & path : {stagingPath, backupPath})
		if(QDir(path).exists() && !removeModDir(path))
			return addError(modname, tr("Failed to remove directory %1").arg(path));

	if(!QDir().mkpath(stagingPath))
		return addError(modname, tr("Failed to create directory %1").arg(stagingPath));

	auto removeStaging = vstd::makeScopeGuard([this, &stagingPath]()
	{
		if(QDir(stagingPath).exists() && !removeModDir(stagingPath))
			logGlobal->error("Failed to remove directory '%s'", stagingPath.toStdString());
	});

	std::atomic<int> filesCounter = 0;
	const auto & filesToExtract = mod.files;

	auto futureExtract = std::async(std::launch::async, [&archive, &stagingPath, &filesCounter, &filesToExtract]()
	{
		const auto destDirFsPath = qstringToPath(stagingPath);
		for(const auto & file : filesToExtract)
		{
			if(!isSafeArchivePath(file) || !archive.extract(destDirFsPath, file))
				return false;
			++filesCounter;
		}
		return true;
	});

	while(futureExtract.wait_for(std::chrono::milliseconds(10)) != std::future_status::ready)
	{
		extractionProgress(filesCounter, filesToExtract.size());
		qApp->processEvents();
	}

	const QDir extractedDir(stagingPath + '/' + mod.directory);

	if(!futureExtract.get())
		return addError(modname, tr("Failed to extract mod data"));
	extractionProgress(filesToExtract.size(), filesToExtract.size());

	if(settings["launcher"]["fullModExtraction"].Bool() && !extractNestedModArchives(this, modname, extractedDir.path()))
		return addError(modname, tr("Failed to extract mod data"));

	QDir githubDir(extractedDir.filePath(".github"));
	if (githubDir.exists())
		githubDir.removeRecursively();

	// Existing mod is renamed instead of deleted, so a locked directory fails without leaving a partially removed mod
	const QString lockedDirectoryError = tr("Failed to replace directory %1. Close all applications that may be using it, such as file explorer, and try again.");
	const QString existingDirectory = findModDirectory(modname);
	const QString targetDirectory = CLauncherDirs::modsPath() + '/' + modname;

	if(!existingDirectory.isEmpty() && !QDir().rename(existingDirectory, backupPath))
		return addError(modname, lockedDirectoryError.arg(existingDirectory));

	if(!QDir().rename(extractedDir.path(), targetDirectory))
	{
		if(!existingDirectory.isEmpty() && !QDir().rename(backupPath, existingDirectory))
			logGlobal->error("Failed to restore previous version of mod '%s' from '%s'", modname.toStdString(), backupPath.toStdString());
		return addError(modname, lockedDirectoryError.arg(targetDirectory));
	}

	if(!existingDirectory.isEmpty() && !removeModDir(backupPath))
		logGlobal->error("Failed to remove previous version of mod '%s' from '%s'", modname.toStdString(), backupPath.toStdString());

	return true;
}

bool ModStateController::doUninstallMod(QString modname)
{
	ResourcePath resID(std::string("Mods/") + modname.toStdString(), EResType::DIRECTORY);
	// Get location of the mod, in case-insensitive way
	QString modDir = pathToQString(*CResourceHandler::get()->getResourceName(resID));

	if(!QDir(modDir).exists())
		return addError(modname, tr("Mod data was not found"));

	QDir modFullDir(modDir);
	if(!removeModDir(modDir))
		return addError(modname, tr("Mod is located in a protected directory, please remove it manually:\n") + modFullDir.absolutePath());

	return true;
}

bool ModStateController::removeModDir(QString path)
{
	// Only remove direct children of the configured Mods directory (issues 2673 and 2680).
	const QDir dir(path);
	const QString modsPath = QDir(CLauncherDirs::modsPath()).canonicalPath();
	const QString targetPath = dir.canonicalPath();
	if(modsPath.isEmpty() || targetPath.isEmpty() || QDir(modsPath).isRoot()
		|| QFileInfo(dir.absolutePath()).isSymLink())
		return false;

	QDir parentDir(targetPath);
	if(!parentDir.cdUp() || parentDir != QDir(modsPath))
		return false;

	return QDir(targetPath).removeRecursively();
}
