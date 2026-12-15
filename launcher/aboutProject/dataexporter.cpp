/*
 * dataexporter.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "../EnhancedMessageBox.h"
#include "aboutproject_moc.h"
#include "deviceinfo.h"
#include "ui_aboutproject_moc.h"

#include "../helper.h"

#include "../../lib/VCMIDirs.h"
#include "../../lib/filesystem/CZipSaver.h"
#include "../../lib/json/JsonUtils.h"
#include "../../lib/filesystem/Filesystem.h"

namespace
{
void addLastSaveToArchiveIfAvailable(CZipSaver & saver)
{
	const auto json = JsonUtils::assembleFromFiles("config/serverSettings.json");
	const auto lastSavePath = json["lastSaves"]["newest"].String();
	if(lastSavePath.empty())
		return;
	const auto rsave = ResourcePath(lastSavePath, EResType::SAVEGAME);
	const auto * rhandler = CResourceHandler::get();
	if(!rhandler->existsResource(rsave))
		return;

	size_t pos = lastSavePath.find_last_of("/\\");
	std::string name = (pos == std::string::npos) ? lastSavePath : lastSavePath.substr(pos + 1);

	const auto & [data, length] = rhandler->load(rsave)->readAll();
	auto stream = saver.addFile(name + ".vsgm1");
	stream->write(data.get(), length);
}
}

static void setupExportProgressDialog(QProgressDialog & progress, const QString & title, const QString & labelText, int maximum)
{
	progress.setWindowTitle(title);
	progress.setWindowModality(Qt::WindowModal);
	progress.setMinimumDuration(0);
	progress.setAutoReset(false);
	progress.setAutoClose(false);
	progress.setWindowFlag(Qt::WindowCloseButtonHint, false);
	progress.setWindowFlag(Qt::WindowContextHelpButtonHint, false);
#if defined(VCMI_MOBILE)
	progress.setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
	progress.setObjectName(QStringLiteral("contentPanel"));
	progress.setStyleSheet(QStringLiteral("QWidget#contentPanel { background: palette(window); border: 2px solid rgba(0,0,0,160); border-radius: 6px; }"));
#endif
	if(auto * progressBar = progress.findChild<QProgressBar *>())
	{
		progressBar->setRange(0, maximum);
		progressBar->setValue(0);
		progressBar->setAlignment(Qt::AlignCenter);
		progressBar->setFormat(QStringLiteral("%v / %m"));
	}
	progress.setLabelText(labelText);
}

static bool exportSavesToLocalArchive(AboutProjectView * view, const QString & outPath)
{
	QDir savesDir(pathToQString(VCMIDirs::get().userSavePath()));
	if(!savesDir.exists())
	{
		logGlobal->warn("Save export failed: saves directory does not exist at %s", savesDir.absolutePath().toStdString());
		EnhancedMessageBox::warning(view, view->tr("Error"), view->tr("Saves directory does not exist"));
		return false;
	}

	QStringList saveFiles;
	QDirIterator scanner(savesDir.absolutePath(), QDir::Files, QDirIterator::Subdirectories);
	while(scanner.hasNext())
	{
		const QString savePath = scanner.next();
		if(savePath.endsWith(".vsgm1", Qt::CaseInsensitive))
			saveFiles.push_back(savePath);
	}

	if(saveFiles.empty())
	{
		logGlobal->warn("Save export failed: no save files found in %s", savesDir.absolutePath().toStdString());
		EnhancedMessageBox::warning(view, view->tr("Error"), view->tr("No save files were found"));
		return false;
	}

	QProgressDialog progress(view->tr("Exporting saves..."), view->tr("Cancel"), 0, saveFiles.size(), view);
	setupExportProgressDialog(progress, view->tr("Save export"), view->tr("Exporting saves..."), saveFiles.size());

	bool canceled = false;
	int exportedFiles = 0;
	try
	{
		std::shared_ptr<CIOApi> api = std::make_shared<CDefaultIOApi>();
		boost::filesystem::path archivePath = qstringToPath(outPath);
		{
			CZipSaver saver(api, archivePath);

			for(int index = 0; index < saveFiles.size(); ++index)
			{
				const QString savePath = saveFiles[index];
				const QString relativePath = savesDir.relativeFilePath(savePath);

				QFile saveFile(savePath);
				if(saveFile.open(QIODevice::ReadOnly))
				{
					QByteArray data = saveFile.readAll();
					QByteArray relativePathUtf8 = relativePath.toUtf8();
					auto stream = saver.addFile(std::string(relativePathUtf8.constData(), relativePathUtf8.size()));
					stream->write(reinterpret_cast<const ui8 *>(data.constData()), data.size());
					++exportedFiles;
				}
				else
					logGlobal->warn("Save export: could not read %s", savePath.toStdString());

				progress.setValue(index + 1);
				qApp->processEvents();
				if(progress.wasCanceled())
				{
					canceled = true;
					break;
				}
			}
		}

		if(canceled)
		{
			QFile::remove(outPath);
			return false;
		}
		if(exportedFiles == 0)
		{
			QFile::remove(outPath);
			logGlobal->error("Save export failed: none of the save files could be read");
			EnhancedMessageBox::critical(view, view->tr("Save export failed"), view->tr("VCMI could not read any of the saved games."));
			return false;
		}

		progress.hide();
	}
	catch(const std::exception & e)
	{
		QFile::remove(outPath);
		logGlobal->error("Save export failed while creating archive %s. Reason: %s", outPath.toStdString(), e.what());
		EnhancedMessageBox::critical(view, view->tr("Error"), view->tr("Failed to create archive: %1").arg(QString::fromUtf8(e.what())));
		return false;
	}

	return true;
}

static QString chooseLogArchivePath(AboutProjectView * view)
{
#if defined(VCMI_MOBILE)
	QDir tempDir(QDir::tempPath());
	const QFileInfoList oldArchives = tempDir.entryInfoList(QStringList() << "vcmi-logs-*.zip", QDir::Files, QDir::Name);
	for(const QFileInfo & file : oldArchives)
		QFile::remove(file.absoluteFilePath());

	return tempDir.filePath(QString("vcmi-logs-%1.zip").arg(QString::number(QDateTime::currentMSecsSinceEpoch())));
#else
	const QString defaultName = QDir::home().filePath("vcmi-logs.zip");
	QString outPath = QFileDialog::getSaveFileName(view, view->tr("Save logs"), defaultName, view->tr("Zip archives (*.zip)"));
	if(outPath.isEmpty())
		return {};
	if(!outPath.endsWith(".zip", Qt::CaseInsensitive))
		outPath += ".zip";
	return outPath;
#endif
}

static QString buildDataDirListing(const QString & dataDirPath)
{
	QString listing;
	QDir dataDir(dataDirPath);
	QDirIterator it(dataDirPath, QDir::NoDotAndDotDot | QDir::AllEntries, QDirIterator::Subdirectories);
	QTextStream ts(&listing);
	while(it.hasNext())
	{
		const QString path = it.next();
		const QString rel = dataDir.relativeFilePath(path);
		const QFileInfo info(path);

		if(rel.startsWith(QLatin1String("Saves/")))
			continue;

		if(info.isDir())
			ts << QChar('D') << QLatin1Char(' ') << rel << '\n';
		else
			ts << QChar('F') << QLatin1Char(' ') << rel << QLatin1String(" (") << info.size() << QLatin1String(")") << '\n';
	}
	return listing;
}

static bool advanceProgress(QProgressDialog & progress, int & value)
{
	++value;
	progress.setValue(value);
	qApp->processEvents();
	return !progress.wasCanceled();
}

#if defined(VCMI_MOBILE)
constexpr int shareArchiveAction = 2;
// QDialogButtonBox places ResetRole before its spacer on all supported platform layouts.
constexpr auto leftAlignedButtonRole = QDialogButtonBox::ResetRole;

static void saveLogArchiveToDestination(AboutProjectView * view, const QString & sourcePath, const QString & targetPath)
{
	if(targetPath.isEmpty())
		return;

	if(Helper::performNativeCopy(sourcePath, targetPath))
	{
		const QString message = view->tr(
			"<p>The log archive was saved successfully.</p>"
			"<p><b>Location</b><br><code>%1</code></p>"
			"<p>You can attach this archive when reporting a problem to the VCMI developers.</p>"
		).arg(Helper::getRealPath(targetPath).toHtmlEscaped());
		EnhancedMessageBox::acknowledge(view, view->tr("Logs saved"), message);
	}
	else
	{
		logGlobal->error("Log export failed: could not copy archive from %s to %s", sourcePath.toStdString(), targetPath.toStdString());
		EnhancedMessageBox::critical(view, view->tr("Log export failed"), view->tr("VCMI could not save the log archive to the selected destination."));
	}
}

static int chooseMobileLogArchiveAction(AboutProjectView * view)
{
	const QString message = view->tr(
		"<p>Export VCMI logs, settings and diagnostic information that can help identify problems.</p>"
		"<p><b>Share</b> opens the system sharing menu. <b>Save</b> stores the archive as <code>vcmi-logs.zip</code> in a folder you select.</p>"
		"<p><br>What would you like to do?</p>"
	);
	return EnhancedMessageBox::question(view, view->tr("Export logs"),
		message, QDialogButtonBox::NoButton, QDialogButtonBox::NoButton,
		{{QDialogButtonBox::Cancel, view->tr("Cancel"), leftAlignedButtonRole},
		 {shareArchiveAction, view->tr("Share"), QDialogButtonBox::AcceptRole},
		 {QDialogButtonBox::Save, view->tr("Save"), QDialogButtonBox::AcceptRole}});
}

static void handleMobileLogArchiveDestination(AboutProjectView * view, const QString & outPath, int action)
{
	if(action == shareArchiveAction)
	{
		Helper::sendFileToApp(outPath);
		return;
	}

	if(action != QDialogButtonBox::Save)
		return;

	if(Helper::canUseFolderPicker())
	{
		Helper::nativeFolderPicker(view, [view, outPath](QString picked)
		{
			if(picked.isEmpty())
				return;

			const QString destination = Helper::createFile(picked, QStringLiteral("vcmi-logs.zip"), QStringLiteral("application/zip"));
			if(destination.isEmpty())
			{
				logGlobal->error("Log export failed: could not create the destination file");
				EnhancedMessageBox::critical(view, view->tr("Log export failed"), view->tr("VCMI could not create the log archive in the selected folder."));
				return;
			}
			saveLogArchiveToDestination(view, outPath, destination);
		});
		return;
	}

	logGlobal->warn("Log export: folder picker unavailable, using manual file selection fallback");
	EnhancedMessageBox::acknowledge(view, view->tr("Select destination file"), view->tr("Please select destination file and save the archive as vcmi-logs.zip."));
	const QString defaultName = QDir::home().filePath("vcmi-logs.zip");
	QString pickedPath = QFileDialog::getSaveFileName(view, view->tr("Select destination file"), defaultName, view->tr("Zip archives (*.zip);;All files (*.*)"));
	if(pickedPath.isEmpty())
		return;
	if(!pickedPath.endsWith(".zip", Qt::CaseInsensitive))
		pickedPath += ".zip";
	saveLogArchiveToDestination(view, outPath, pickedPath);
}

static void saveGameArchiveToDestination(AboutProjectView * view, const QString & sourcePath, const QString & targetPath)
{
	if(targetPath.isEmpty())
		return;

	if(Helper::performNativeCopy(sourcePath, targetPath))
	{
		const QString message = view->tr(
			"<p>The saved games archive was saved successfully.</p>"
			"<p><b>Location</b><br><code>%1</code></p>"
			"<p>You can use this archive to transfer your saved games to another VCMI installation.</p>"
		).arg(Helper::getRealPath(targetPath).toHtmlEscaped());
		EnhancedMessageBox::acknowledge(view, view->tr("Saved games exported"), message);
	}
	else
	{
		logGlobal->error("Save export failed: could not copy archive from %s to %s", sourcePath.toStdString(), targetPath.toStdString());
		EnhancedMessageBox::critical(view, view->tr("Save export failed"), view->tr("VCMI could not save the saved games archive to the selected destination."));
	}
}

static int chooseMobileSaveGameArchiveAction(AboutProjectView * view)
{
	const QString message = view->tr(
		"<p>Export all saved games from this VCMI installation.</p>"
		"<p><b>Share</b> opens the system sharing menu. <b>Save</b> stores the archive as <code>vcmi-saves.zip</code> in a folder you select.</p>"
		"<p><br>What would you like to do?</p>"
	);
	return EnhancedMessageBox::question(view, view->tr("Export saved games"),
		message, QDialogButtonBox::NoButton, QDialogButtonBox::NoButton,
		{{QDialogButtonBox::Cancel, view->tr("Cancel"), leftAlignedButtonRole},
		 {shareArchiveAction, view->tr("Share"), QDialogButtonBox::AcceptRole},
		 {QDialogButtonBox::Save, view->tr("Save"), QDialogButtonBox::AcceptRole}});
}

static void handleMobileSaveGameArchiveDestination(AboutProjectView * view, const QString & outPath, int action)
{
	if(action == shareArchiveAction)
	{
		Helper::sendFileToApp(outPath);
		return;
	}

	if(action != QDialogButtonBox::Save)
		return;

	if(Helper::canUseFolderPicker())
	{
		Helper::nativeFolderPicker(view, [view, outPath](QString picked)
		{
			if(picked.isEmpty())
				return;

			const QString destination = Helper::createFile(picked, QStringLiteral("vcmi-saves.zip"), QStringLiteral("application/zip"));
			if(destination.isEmpty())
			{
				logGlobal->error("Save export failed: could not create the destination file");
				EnhancedMessageBox::critical(view, view->tr("Save export failed"), view->tr("VCMI could not create the saved games archive in the selected folder."));
				return;
			}
			saveGameArchiveToDestination(view, outPath, destination);
		});
		return;
	}

	logGlobal->warn("Save export: folder picker unavailable, using manual file selection fallback");
	EnhancedMessageBox::acknowledge(view, view->tr("Select destination file"), view->tr("Please select a destination and save the archive as vcmi-saves.zip."));
	const QString defaultName = QDir::home().filePath("vcmi-saves.zip");
	QString pickedPath = QFileDialog::getSaveFileName(view, view->tr("Select destination file"), defaultName, view->tr("Zip archives (*.zip);;All files (*.*)"));
	if(pickedPath.isEmpty())
		return;
	if(!pickedPath.endsWith(".zip", Qt::CaseInsensitive))
		pickedPath += ".zip";
	saveGameArchiveToDestination(view, outPath, pickedPath);
}
#endif

void AboutProjectView::on_pushButtonExportSaves_clicked()
{
#if defined(VCMI_MOBILE)
	const int action = chooseMobileSaveGameArchiveAction(this);
	if(action != shareArchiveAction && action != QDialogButtonBox::Save)
		return;

	const QString cacheDir = pathToQString(VCMIDirs::get().userCachePath());
	const QString cacheArchivePath = QDir(cacheDir).filePath(QStringLiteral("vcmi-saves-export.zip"));
	QFile::remove(cacheArchivePath);
	if(exportSavesToLocalArchive(this, cacheArchivePath))
		handleMobileSaveGameArchiveDestination(this, cacheArchivePath, action);
#else
	auto ensureZipSuffix = [](QString path)
	{
		if(path.endsWith(".zip", Qt::CaseInsensitive))
			return path;
		return path + ".zip";
	};

	const QString defaultName = QDir::home().filePath("vcmi-saves.zip");
	QString outPath = QFileDialog::getSaveFileName(this, tr("Export saves"), defaultName, tr("Zip archives (*.zip)"));
	if(outPath.isEmpty())
		return;

	outPath = ensureZipSuffix(outPath);
	if(exportSavesToLocalArchive(this, outPath))
		EnhancedMessageBox::acknowledge(this, tr("Success"), tr("Saves exported to %1").arg(Helper::getRealPath(outPath)));
#endif
}

void AboutProjectView::on_pushButtonExportLogs_clicked()
{
#if defined(VCMI_MOBILE)
	const int action = chooseMobileLogArchiveAction(this);
	if(action != shareArchiveAction && action != QDialogButtonBox::Save)
		return;
#endif

	QDir tempDir(ui->lineEditTempDir->text());
	const QString outPath = chooseLogArchivePath(this);
	if(outPath.isEmpty())
		return;

	QFileInfoList files = tempDir.entryInfoList({ "*.txt" }, QDir::Files, QDir::Name);
	files.append(QDir(ui->lineEditConfigDir->text()).entryInfoList({ "*.json", "*.ini" }, QDir::Files, QDir::Name));
	const QString listing = buildDataDirListing(ui->lineEditUserDataDir->text());

	const int progressMaximum = files.size() + 3;
	QProgressDialog progress(tr("Exporting logs..."), tr("Cancel"), 0, progressMaximum, this);
	setupExportProgressDialog(progress, tr("Log export"), tr("Exporting logs..."), progressMaximum);

	int progressValue = 0;
	bool canceled = false;
	try
	{
		// create zip and add .txt files
		std::shared_ptr<CIOApi> api = std::make_shared<CDefaultIOApi>();
		boost::filesystem::path archivePath = qstringToPath(outPath);
		{
			CZipSaver saver(api, archivePath);

			for(const QFileInfo & file : files)
			{
				// Skip persistent storage to avoid logging private data (e.g. lobby login tokens)
				if(file.fileName().compare(QStringLiteral("persistentStorage.json"), Qt::CaseInsensitive) != 0)
				{
					QFile f(file.absoluteFilePath());
					if(f.open(QIODevice::ReadOnly))
					{
						QByteArray data = f.readAll();
						QByteArray fileNameUtf8 = file.fileName().toUtf8();
						auto stream = saver.addFile(std::string(fileNameUtf8.constData(), fileNameUtf8.size()));
						stream->write(reinterpret_cast<const ui8 *>(data.constData()), data.size());
					}
				}

				if(!advanceProgress(progress, progressValue))
				{
					canceled = true;
					break;
				}
			}

			if(!canceled)
			{
				// try to include the last save reported in settings.json
				addLastSaveToArchiveIfAvailable(saver);
				canceled = !advanceProgress(progress, progressValue);
			}

			if(!canceled)
			{
				// add generated listing as game-directory-structure.txt
				if(!listing.isEmpty())
				{
					QByteArray data = listing.toUtf8();
					auto stream = saver.addFile(std::string("data-directory-structure.txt"));
					stream->write(reinterpret_cast<const ui8 *>(data.constData()), data.size());
				}
				canceled = !advanceProgress(progress, progressValue);
			}

			if(!canceled)
			{
				// add device information as device-info.txt
				const QString deviceInfo = DeviceInfo::generateReport();
				if(!deviceInfo.isEmpty())
				{
					QByteArray dataDev = deviceInfo.toUtf8();
					auto streamDev = saver.addFile(std::string("device-info.txt"));
					streamDev->write(reinterpret_cast<const ui8 *>(dataDev.constData()), dataDev.size());
				}
				canceled = !advanceProgress(progress, progressValue);
			}
		}

		if(canceled)
		{
			QFile::remove(outPath);
			return;
		}

		progress.hide();
	}
	catch(const std::exception & e)
	{
		QFile::remove(outPath);
		logGlobal->error("Log export failed while creating archive %s. Reason: %s", outPath.toStdString(), e.what());
		EnhancedMessageBox::critical(this, tr("Error"), tr("Failed to create archive: %1").arg(QString::fromUtf8(e.what())));
		return;
	}

	// On mobile platforms, let user choose between share and saving to selected destination.
#if defined(VCMI_MOBILE)
	handleMobileLogArchiveDestination(this, outPath, action);
#else
	// desktop: notify user and do not auto-send
	const QString message = tr(
		"<p>The log archive was saved successfully.</p>"
		"<p><b>Location</b><br><code>%1</code></p>"
		"<p>You can attach this archive when reporting a problem to the VCMI developers.</p>"
	).arg(Helper::getRealPath(outPath).toHtmlEscaped());
	EnhancedMessageBox::acknowledge(this, tr("Logs saved"), message);
#endif
}
