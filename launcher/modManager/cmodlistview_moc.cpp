/*
 * cmodlistview_moc.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "../EnhancedMessageBox.h"
#include "cmodlistview_moc.h"
#include "ui_cmodlistview_moc.h"
#include "imageviewer_moc.h"
#include "../mainwindow_moc.h"

#include <QDir>
#include <QFileInfo>
#ifdef VCMI_ANDROID
#include <QGuiApplication>
#include <QInputMethod>
#endif
#include <QJsonArray>
#include <QCryptographicHash>
#include <QRegularExpression>
#include <QSaveFile>

#include "modstatemodel.h"
#include "modstateitemmodel_moc.h"
#include "modstatecontroller.h"
#include "cdownloadmanager_moc.h"
#include "chroniclesextractor.h"
#include "../settingsView/csettingsview_moc.h"
#include "../../vcmiqt/launcherdirs.h"
#include "../../vcmiqt/jsonutils.h"
#include "../helper.h"

#include "../../lib/CConfigHandler.h"
#include "../../lib/ScopeGuard.h"
#include "../../lib/VCMIDirs.h"
#include "../../lib/filesystem/Filesystem.h"
#include "../../lib/filesystem/CZipLoader.h"
#include "../../lib/json/JsonUtils.h"
#include "../../lib/modding/CModVersion.h"
#include "../../lib/modding/ModDescription.h"
#include "../../lib/texts/Languages.h"

#include "../../vcmiqt/launcherdirs.h"

#include <future>

void CModListView::setupModModel()
{
	static const QString repositoryCachePath = CLauncherDirs::downloadsPath() + "/repositoryCache.json";
	const auto &cachedRepositoryData = JsonUtils::jsonFromFile(repositoryCachePath);

	modStateModel = std::make_shared<ModStateModel>();
	if (!cachedRepositoryData.isNull())
		modStateModel->setRepositoryData(cachedRepositoryData);

	modModel = new ModStateItemModel(modStateModel, this);
	manager = std::make_unique<ModStateController>(modStateModel);

	connect(manager.get(), &ModStateController::modInstallationStarted, this,
		[this](const QString & mod, int current, int total)
	{
		const QString name = modStateModel->isModExists(mod) ? modStateModel->getMod(mod).getName() : mod;
		if(total > 1)
			ui->progressBar->setFormat(tr("Installing mods %1 (%2/%3)... %p%").arg(name).arg(current).arg(total));
		else
			ui->progressBar->setFormat(tr("Installing mod %1").arg(name));
		ui->progressBar->setRange(0, 0);
		qApp->processEvents();
	});

	connect(manager.get(), SIGNAL(extractionProgress(qint64,qint64)),
		this, SLOT(extractionProgress(qint64,qint64)));

	connect(manager.get(), SIGNAL(contentExtractionProgress(QString,qint64,qint64)),
		this, SLOT(contentExtractionProgress(QString,qint64,qint64)));
}

void CModListView::changeEvent(QEvent *event)
{
	if(event->type() == QEvent::LanguageChange)
	{
		ui->retranslateUi(this);
		modModel->reloadViewModel();
	}
	QWidget::changeEvent(event);
}

void CModListView::setupFilterModel()
{
	filterModel = new CModFilterModel(modModel, this);

	filterModel->setFilterKeyColumn(-1); // filter across all columns
	filterModel->setSortCaseSensitivity(Qt::CaseInsensitive); // to make it more user-friendly
	filterModel->setDynamicSortFilter(true);
}

void CModListView::setupModsView()
{
	ui->allModsView->setModel(filterModel);
	// input data is not sorted - sort it before display
	ui->allModsView->sortByColumn(ModFields::STARS, Qt::AscendingOrder);

	ui->allModsView->header()->setSectionResizeMode(ModFields::STATUS_ENABLED, QHeaderView::Fixed);
	ui->allModsView->header()->setSectionResizeMode(ModFields::STATUS_UPDATE, QHeaderView::Fixed);
	ui->allModsView->header()->setSectionResizeMode(ModFields::STARS, QHeaderView::Fixed);

	QSettings s = CLauncherDirs::getSettings(Ui::appName);
	auto state = s.value("AllModsView/State").toByteArray();
	if(!state.isNull()) //read last saved settings
	{
		ui->allModsView->header()->restoreState(state);
	}
	else //default //TODO: default high-DPI scaling
	{
		ui->allModsView->setColumnWidth(ModFields::NAME, 220);
		ui->allModsView->setColumnWidth(ModFields::TYPE, 75);
	}

	ui->allModsView->resizeColumnToContents(ModFields::STATUS_ENABLED);
	ui->allModsView->resizeColumnToContents(ModFields::STATUS_UPDATE);
	ui->allModsView->resizeColumnToContents(ModFields::STARS);

	ui->allModsView->setUniformRowHeights(true);

	ui->allModsView->setContextMenuPolicy(Qt::CustomContextMenu);

	connect(ui->allModsView, SIGNAL(customContextMenuRequested(const QPoint &)),
		this, SLOT(onCustomContextMenu(const QPoint &)));

	connect(ui->allModsView->selectionModel(), SIGNAL(currentRowChanged(const QModelIndex&,const QModelIndex&)),
		this, SLOT(modSelected(const QModelIndex&,const QModelIndex&)));

	connect(filterModel, SIGNAL(modelReset()),
		this, SLOT(modelReset()));

	connect(modModel, SIGNAL(dataChanged(QModelIndex,QModelIndex)),
		this, SLOT(dataChanged(QModelIndex,QModelIndex)));
}

CModListView::CModListView(QWidget * parent)
	: QWidget(parent)
	, ui(new Ui::CModListView)
{
	ui->setupUi(this);

#ifdef VCMI_ANDROID
	connect(ui->lineEdit, &QLineEdit::returnPressed, this, [this]
	{
		// Some Android input methods keep the keyboard open after Done while the editor retains focus.
		ui->lineEdit->clearFocus();
		QGuiApplication::inputMethod()->hide();
	});
#endif

#ifdef VCMI_IOS
	// Prevent opening the software keyboard until the filter is tapped.
	ui->lineEdit->setFocusPolicy(Qt::ClickFocus);
#endif

	ui->uninstallButton->setIcon(QIcon{":/icons/mod-delete.png"});
	ui->enableButton->setIcon(QIcon{":/icons/mod-enabled.png"});
	ui->disableButton->setIcon(QIcon{":/icons/mod-disabled.png"});
	ui->updateButton->setIcon(QIcon{":/icons/dialog-warning.png"});
	ui->installButton->setIcon(QIcon{":/icons/mod-download.png"});

	ui->splitter->setStyleSheet("QSplitter::handle {background: palette('window');}");

	disableModInfo();
	setupModModel();
	setupFilterModel();
	setupModsView();

	ui->progressWidget->setVisible(false);
	dlManager = nullptr;

	modModel->reloadViewModel();
	if(settings["launcher"]["autoCheckRepositories"].Bool())
		loadRepositories();

#ifdef VCMI_MOBILE
	for(auto * scrollWidget : {
		(QAbstractItemView*)ui->allModsView,
		(QAbstractItemView*)ui->screenshotsList})
	{
		Helper::enableScrollBySwiping(scrollWidget);

		scrollWidget->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
		scrollWidget->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	}
#endif
}

bool CModListView::isDemoDataPresent()
{
	// Use CResourceHandler so LOD archives are also checked (same as firstlaunch_moc.cpp and EntryPoint.cpp)
	bool hasFullData = CResourceHandler::get()->existsResource(ResourcePath("DATA/TENTCOLR.TXT"));
	if (hasFullData)
		return false;

	return CResourceHandler::get()->existsResource(ResourcePath("MAPS/H3DEMO.H3M"));
}

bool CModListView::isMergedDemoDataPresent()
{
	const QDir userRoot(pathToQString(VCMIDirs::get().userDataPath()));
	const QDir mapsDir(userRoot.filePath(QStringLiteral("Maps")));
	const QDir dataDir(userRoot.filePath(QStringLiteral("Data")));

	const bool hasDemoMap = std::ranges::any_of(mapsDir.entryList(QDir::Files | QDir::Readable), [](const QString & name)
		{
			return name.compare(QStringLiteral("h3demo.h3m"), Qt::CaseInsensitive) == 0;
		});

	if(!hasDemoMap)
		return false;

	for(const QString & name : dataDir.entryList(QDir::Files | QDir::Readable))
	{
		if(name.compare(QStringLiteral("H3ab_spr.lod"), Qt::CaseInsensitive) != 0)
			continue;

		const auto fileSize = QFileInfo(dataDir.filePath(name)).size();
		// The merged Windows/macOS demo uses a much smaller sprite archive than
		// the retail game. The map check above keeps unrelated partial installs out.
		const bool mergedDemoDetected = fileSize < 8'000'000;
		if(mergedDemoDetected)
		{
			logGlobal->trace("H3ab_spr.lod size: %lld", static_cast<long long>(fileSize));
			logGlobal->info("Merged Heroes III demo detected");
		}
		return mergedDemoDetected;
	}

	return false;
}

bool CModListView::isAnyDemoDataPresent()
{
	return isDemoDataPresent() || isMergedDemoDataPresent();
}

void CModListView::showEvent(QShowEvent * event)
{
	QWidget::showEvent(event);
	filterModel->reloadFilter();
}

void CModListView::reload(const QString & modToSelect, const QStringList & newMods)
{
	modStateModel->reloadLocalState(newMods);
	modModel->reloadViewModel();

	filterModel->reloadFilter();

	if (!modToSelect.isEmpty())
	{
		QModelIndexList matches = modModel->match(modModel->index(0, 0, QModelIndex()), ModRoles::ModNameRole, modToSelect, 1, Qt::MatchExactly | Qt::MatchRecursive);

		if (!matches.isEmpty())
			ui->allModsView->setCurrentIndex(filterModel->mapFromSource(matches.first()));
	}
}

void CModListView::loadRepositories()
{
	accumulatedRepositoryData.clear();

	QStringList repositories;

	if (settings["launcher"]["defaultRepositoryEnabled"].Bool())
		repositories.push_back(QString::fromStdString(settings["launcher"]["defaultRepositoryURL"].String()));

	if (settings["launcher"]["extraRepositoryEnabled"].Bool())
		repositories.push_back(QString::fromStdString(settings["launcher"]["extraRepositoryURL"].String()));

	for(const auto & entry : repositories)
	{
		if (entry.isEmpty())
			continue;

		// URL must be encoded to something else to get rid of symbols illegal in file names
		auto hashed = QCryptographicHash::hash(entry.toUtf8(), QCryptographicHash::Md5);
		auto hashedStr = QString::fromUtf8(hashed.toHex());

		downloadFile(hashedStr + ".json", entry, tr("mods repository index"));
	}
}

CModListView::~CModListView()
{
	QSettings s = CLauncherDirs::getSettings(Ui::appName);
	s.setValue("AllModsView/State", ui->allModsView->header()->saveState());

	delete ui;
}

static QString replaceIfNotEmpty(QVariant value, QString pattern)
{
	if(value.canConvert<QString>())
	{
		if (value.toString().isEmpty())
			return "";
		else
			return pattern.arg(value.toString());
	}

	if(value.canConvert<QStringList>())
	{
		if (value.toStringList().isEmpty())
			return "";
		else
			return pattern.arg(value.toStringList().join(", "));
	}

	// all valid types of data should have been filtered by code above
	assert(!value.isValid());

	return "";
}

static QString replaceIfNotEmpty(QStringList value, QString pattern)
{
	if(!value.empty())
		return pattern.arg(value.join(", "));
	return "";
}

QString CModListView::genChangelogText(const ModState & mod)
{
	QString headerTemplate = "### %1:";
	QString entryBegin = "\n\n";
	QString entryEnd = "\n";
	QString entryLine = "- %1\n";

	QString result;

	QMap<QString, QStringList> changelog = mod.getChangelog();
	QList<QString> versions = changelog.keys();

	std::sort(versions.begin(), versions.end(), [](QString lesser, QString greater)
	{
		return CModVersion::fromString(lesser.toStdString()) < CModVersion::fromString(greater.toStdString());
	});
	std::reverse(versions.begin(), versions.end());

	for(const auto & version : versions)
	{
		result += headerTemplate.arg(version);
		result += entryBegin;
		for(const auto & line : changelog.value(version))
			result += entryLine.arg(line);
		result += entryEnd;
	}
	return result;
}

QStringList CModListView::getModNames(QString queryingModID, QStringList input)
{
	QStringList result;

	auto queryingMod = modStateModel->getMod(queryingModID);

	for(const auto & modID : input)
	{
		if (modStateModel->isModExists(modID) && modStateModel->getMod(modID).isHidden())
			continue;

		QString parentModID = modStateModel->getTopParent(modID);
		QString displayName;

		if (modStateModel->isSubmod(modID) && queryingMod.getParentID() != parentModID )
		{
			// show in form "parent mod (submod)"

			QString parentDisplayName = parentModID;
			QString submodDisplayName = modID;

			if (modStateModel->isModExists(parentModID))
				parentDisplayName = modStateModel->getMod(parentModID).getName();

			if (modStateModel->isModExists(modID))
				submodDisplayName = modStateModel->getMod(modID).getName();

			displayName = QString("%1 (%2)").arg(submodDisplayName, parentDisplayName);
		}
		else
		{
			// show simply as mod name
			displayName = modID;
			if (modStateModel->isModExists(modID))
				displayName = modStateModel->getMod(modID).getName();
		}
		result += displayName;
	}
	return result;
}

QString CModListView::genModInfoText(const ModState & mod)
{
	QString modNameTemplate = "# %1\n\n";
	QString lineTemplate = "**%1**: %2\n\n";
	QString urlTemplate =  "**%1**: [%3](%2)\n\n";
	QString textTemplate = "**%1**: \n\n%2\n\n";
	QString listTemplate = "**%1**: %2\n\n";
	QString noteTemplate = "**%1**\n\n";

	QString result;

	QTextDocument description;
	description.setMarkdown(mod.getDescription());
	QString cleanDescription = description.toMarkdown();
	if (cleanDescription.isEmpty())
		cleanDescription = description.toPlainText();

	result += replaceIfNotEmpty(mod.getName(), modNameTemplate);
	result += cleanDescription;
	result += "\n\n"; // to get some empty space

	if (mod.isUpdateAvailable())
	{
		result += replaceIfNotEmpty(mod.getInstalledVersion(), lineTemplate.arg(tr("Installed version")));
		result += replaceIfNotEmpty(mod.getRepositoryVersion(), lineTemplate.arg(tr("Latest version")));
	}
	else
	{
		if (mod.isInstalled())
			result += replaceIfNotEmpty(mod.getInstalledVersion(), lineTemplate.arg(tr("Installed version")));
		else
			result += replaceIfNotEmpty(mod.getRepositoryVersion(), lineTemplate.arg(tr("Latest version")));
	}

	result += replaceIfNotEmpty(mod.getUpdateDate(), lineTemplate.arg(tr("Last updated")));

	if (mod.isInstalled())
		result += replaceIfNotEmpty(modStateModel->getInstalledModSizeFormatted(mod.getID()), lineTemplate.arg(tr("Installed size")));

	if((!mod.isInstalled() || mod.isUpdateAvailable()) && !mod.getDownloadSizeFormatted().isEmpty())
		result += replaceIfNotEmpty(mod.getDownloadSizeFormatted(), lineTemplate.arg(tr("Download size")));

	result += replaceIfNotEmpty(mod.getAuthors(), lineTemplate.arg(tr("Authors")));

	if(!mod.getLicenseName().isEmpty())
		result += urlTemplate.arg(tr("License"), mod.getLicenseUrl(), mod.getLicenseName());

	if(!mod.getContact().isEmpty())
		result += lineTemplate.arg(tr("Contact"), mod.getContact());

	QString repoUrl = getRepoUrl(mod);
	if(!repoUrl.isEmpty())
		result += urlTemplate.arg(tr("GitHub repository"), repoUrl, repoUrl);

	if(mod.getGithubStars() != -1)
		result += replaceIfNotEmpty(mod.getGithubStars(), lineTemplate.arg(tr("GitHub stars")));

	//compatibility info
	if(!mod.isCompatible())
	{
		auto [minStr, maxStr] = mod.getCompatibleVersionRange();

		result += lineTemplate.arg(tr("Compatibility"), tr("Not compatible with this VCMI version"));
		if(minStr == maxStr)
			result += lineTemplate.arg(tr("Required VCMI version"), minStr);
		else if(maxStr.isEmpty())
			result += lineTemplate.arg(tr("Required VCMI version"), tr("%1 or newer").arg(minStr));
		else if(minStr.isEmpty())
			result += lineTemplate.arg(tr("Supported VCMI versions"), tr("up to %1").arg(maxStr));
		else
			result += lineTemplate.arg(tr("Supported VCMI versions"), tr("%1 - %2").arg(minStr, maxStr));
	}

	QString preferredLanguage = QString::fromStdString(Languages::getPreferredLanguage());

	if(!mod.isTranslation() && mod.getBaseLanguage() != preferredLanguage && mod.hasTranslation(preferredLanguage))
	{
		QString languageName = QString::fromStdString(Languages::getLanguageOptions(preferredLanguage.toStdString()).nameNative);
		int progress = mod.getTranslationProgress(preferredLanguage);
		QString status;

		if(progress == 100)
			status = tr("%1, complete").arg(languageName);
		else if(progress > 0)
			status = tr("%1, %2% translated").arg(languageName, QString::number(progress));
		else
			status = tr("%1, available").arg(languageName);

		result += lineTemplate.arg(tr("Translation"), status);
	}

	QStringList conflicts = mod.getConflicts();
	for (const auto & otherMod : modStateModel->getAllMods())
	{
		QStringList otherConflicts = modStateModel->getMod(otherMod).getConflicts();

		if (otherConflicts.contains(mod.getID()) && !conflicts.contains(otherMod))
			conflicts.push_back(otherMod);
	}

	result += replaceIfNotEmpty(getModNames(mod.getID(), mod.getDependencies()), lineTemplate.arg(tr("Required mods")));
	result += replaceIfNotEmpty(getModNames(mod.getID(), conflicts), lineTemplate.arg(tr("Conflicting mods")));

	QString translationMismatch = tr("This translation cannot be enabled because it is for a different language than the one selected in settings.");
	QString notInstalledDeps = tr("This mod cannot be enabled because these required mods are missing");
	QString unavailableDeps = tr("This mod cannot be installed because these required mods are missing");
	QString thisIsSubmod = tr("This is a submod. It cannot be installed or uninstalled separately from its parent mod.");

	QString notes;

	QStringList notInstalledDependencies = this->getModsToInstall(mod.getID());
	QStringList unavailableDependencies = this->findUnavailableMods(notInstalledDependencies);

	if (mod.isInstalled())
		notes += replaceIfNotEmpty(getModNames(mod.getID(), notInstalledDependencies), listTemplate.arg(notInstalledDeps));
	else
		notes += replaceIfNotEmpty(getModNames(mod.getID(), unavailableDependencies), listTemplate.arg(unavailableDeps));

	if(mod.isSubmod())
		notes += noteTemplate.arg(thisIsSubmod);

	if(mod.isValidationFailed())
		notes += noteTemplate.arg(tr("This mod failed automatic validation and may not work correctly."));

	if (mod.isTranslation() && Languages::getPreferredLanguage() != mod.getBaseLanguage().toStdString())
		notes += noteTemplate.arg(translationMismatch);

	if(notes.size())
		result += textTemplate.arg(tr("Notes"), notes);

	return result;
}

QString CModListView::getRepoUrl(const ModState & mod)
{
	QUrl url(mod.getDownloadUrl());
	QStringList path = url.path().split('/', Qt::SkipEmptyParts);

	// expected format is https://github.com/<owner>/<repository>/...
	if(path.size() < 2)
		return {};

	return QString("%1://%2/%3/%4").arg(url.scheme(), url.host(), path[0], path[1]);
}

void CModListView::disableModInfo()
{
	ui->disableButton->setVisible(false);
	ui->enableButton->setVisible(false);
	ui->installButton->setVisible(false);
	ui->uninstallButton->setVisible(false);
	ui->updateButton->setVisible(false);
}

auto CModListView::buttonEnabledState(QString modName, ModState & mod)
{
	struct result {
		bool disableVisible;
		bool enableVisible;
		bool installVisible;
		bool uninstallVisible;
		bool updateVisible;
		bool directoryVisible;
		bool repositoryVisible;
		bool disableEnabled;
		bool enableEnabled;
		bool installEnabled;
		bool uninstallEnabled;
		bool updateEnabled;
		bool directoryEnabled;
		bool repositoryEnabled;
	} res;

	QStringList notInstalledDependencies = getModsToInstall(modName);
	QStringList unavailableDependencies = findUnavailableMods(notInstalledDependencies);
	bool translationMismatch = mod.isTranslation() && Languages::getPreferredLanguage() != mod.getBaseLanguage().toStdString();
	bool modIsBeingDownloaded = enqueuedModDownloads.contains(mod.getID());

	res.disableVisible = modStateModel->isModInstalled(mod.getID()) && modStateModel->isModEnabled(mod.getID());
	res.enableVisible = modStateModel->isModInstalled(mod.getID()) && !modStateModel->isModEnabled(mod.getID());
	res.installVisible = mod.isAvailable() && !mod.isSubmod();
	res.uninstallVisible = mod.isInstalled() && !mod.isSubmod();
	res.updateVisible = mod.isUpdateAvailable();
#ifndef VCMI_MOBILE
	res.directoryVisible = mod.isInstalled();
#else
	res.directoryVisible = false;
#endif
	res.repositoryVisible = !getRepoUrl(mod).isEmpty();

	// Block buttons if action is not allowed at this time
	res.disableEnabled = true;
	res.enableEnabled = notInstalledDependencies.empty() && !translationMismatch;
	res.installEnabled = unavailableDependencies.empty() && !modIsBeingDownloaded;
	res.uninstallEnabled = manager->isModManageable(mod.getID());
	res.updateEnabled = unavailableDependencies.empty() && !modIsBeingDownloaded && manager->isModManageable(mod.getID());
	res.directoryEnabled = true;
	res.repositoryEnabled = true;

	return res;
}

void CModListView::onCustomContextMenu(const QPoint &point)
{
	QModelIndex index = ui->allModsView->indexAt(point);
	if(!index.isValid())
		return;

	const auto modName = index.data(ModRoles::ModNameRole).toString();
	auto mod = modStateModel->getMod(modName);

	auto contextMenu = new QMenu(tr("Context menu"), this);
	QList<QAction*> actions;

	auto addContextEntry = [this, &contextMenu, &actions, mod](bool visible, bool enabled, QIcon icon, QString name, std::function<void(ModState)> function){
		if(!visible)
			return;

		actions.append(new QAction(name, this));
		connect(actions.back(), &QAction::triggered, this, [mod, function](){ function(mod); });
		contextMenu->addAction(actions.back());
		actions.back()->setEnabled(enabled);
		actions.back()->setIcon(icon);
	};

	auto state = buttonEnabledState(modName, mod);

	addContextEntry(
		state.disableVisible, state.disableEnabled, QIcon{":/icons/mod-disabled.png"},
		tr("Disable"),
		[this](ModState mod){ disableModByName(mod.getID()); }
	);
	addContextEntry(
		state.enableVisible, state.enableEnabled, QIcon{":/icons/mod-enabled.png"},
		tr("Enable"),
		[this](ModState mod){ enableModByName(mod.getID());
	});
	addContextEntry(
		state.installVisible, state.installEnabled, QIcon{":/icons/mod-download.png"},
		tr("Install"),
		[this](ModState mod){ doInstallMod(mod.getID()); }
	);
	addContextEntry(
		state.uninstallVisible, state.uninstallEnabled, QIcon{":/icons/mod-delete.png"},
		tr("Uninstall"),
		[this](ModState mod){ doUninstallMod(mod.getID()); }
	);
	addContextEntry(
		state.updateVisible, state.updateEnabled, QIcon{":/icons/dialog-warning.png"},
		tr("Update"),
		[this](ModState mod){ doUpdateMod(mod.getID()); }
	);
	addContextEntry(
		state.directoryVisible, state.directoryEnabled, QIcon{":/icons/navigation-mods.png"},
		tr("Open directory"),
		[this](ModState mod){ openModDirectory(mod.getID()); }
	);
	addContextEntry(
		state.repositoryVisible, state.repositoryEnabled, QIcon{":/icons/dialog-help.png"},
		tr("Open repository"),
		[this](ModState mod){
			QString repoUrl = getRepoUrl(mod);
			QDesktopServices::openUrl(repoUrl);
		}
	);

	contextMenu->exec(ui->allModsView->viewport()->mapToGlobal(point));
}

void CModListView::dataChanged(const QModelIndex & topleft, const QModelIndex & bottomRight)
{
	selectMod(ui->allModsView->currentIndex());
}

static void scrollTextBrowserToTop(QTextBrowser* browser)
{
	QTimer::singleShot(0, browser, [browser]()
	{
		browser->moveCursor(QTextCursor::Start);
		browser->verticalScrollBar()->setValue(0);
	});
}

void CModListView::selectMod(const QModelIndex & index)
{
	ui->tabWidget->setCurrentIndex(0);

	if(!index.isValid())
	{
		disableModInfo();
	}
	else
	{
		const auto modName = index.data(ModRoles::ModNameRole).toString();
		auto mod = modStateModel->getMod(modName);

		ui->tabWidget->setTabEnabled(1, !mod.getChangelog().isEmpty());
		ui->tabWidget->setTabEnabled(2, !mod.getScreenshots().isEmpty());

		ui->modInfoBrowser->document()->setMarkdown(genModInfoText(mod), QTextDocument::MarkdownFeature::MarkdownNoHTML);
		ui->changelogBrowser->document()->setMarkdown(genChangelogText(mod), QTextDocument::MarkdownFeature::MarkdownNoHTML);

		Helper::enableScrollBySwiping(ui->modInfoBrowser);
		Helper::enableScrollBySwiping(ui->changelogBrowser);

		scrollTextBrowserToTop(ui->modInfoBrowser);
		scrollTextBrowserToTop(ui->changelogBrowser);

		auto state = buttonEnabledState(modName, mod);

		ui->disableButton->setVisible(state.disableVisible);
		ui->enableButton->setVisible(state.enableVisible);
		ui->installButton->setVisible(state.installVisible);
		ui->uninstallButton->setVisible(state.uninstallVisible);
		ui->updateButton->setVisible(state.updateVisible);

		// Block buttons if action is not allowed at this time
		ui->disableButton->setEnabled(state.disableEnabled);
		ui->enableButton->setEnabled(state.enableEnabled);
		ui->installButton->setEnabled(state.installEnabled);
		ui->uninstallButton->setEnabled(state.uninstallEnabled);
		ui->updateButton->setEnabled(state.updateEnabled);

		loadScreenshots();
	}
}

void CModListView::modSelected(const QModelIndex & current, const QModelIndex &)
{
	selectMod(current);
}

void CModListView::on_allModsView_activated(const QModelIndex & index)
{
	selectMod(index);
	loadScreenshots();
}

void CModListView::on_lineEdit_textChanged(const QString & arg1)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
	auto baseStr = QRegularExpression::wildcardToRegularExpression(arg1, QRegularExpression::UnanchoredWildcardConversion);
#else
	auto baseStr = QRegularExpression::wildcardToRegularExpression(arg1);
	//Hack due to lack QRegularExpression::UnanchoredWildcardConversion in Qt5
	baseStr.chop(3);
	baseStr.remove(0,5);
#endif
	QRegularExpression regExp{baseStr, QRegularExpression::CaseInsensitiveOption};
	filterModel->setFilterRegularExpression(regExp);
}

void CModListView::on_comboBox_currentIndexChanged(int index)
{
	auto enumIndex = static_cast<ModFilterMask>(index);
	filterModel->setTypeFilter(enumIndex);
}

QStringList CModListView::findUnavailableMods(QStringList candidates)
{
	QStringList invalidMods;

	for(QString modName : candidates)
	{
		if(!modStateModel->isModExists(modName))
			invalidMods.push_back(modName);
	}
	return invalidMods;
}

void CModListView::on_enableButton_clicked()
{
	QString modName = ui->allModsView->currentIndex().data(ModRoles::ModNameRole).toString();
	enableModByName(modName);
	checkManagerErrors();
}

void CModListView::enableModByName(QString modName)
{
	manager->enableMods({modName});
	modModel->modChanged(modName);
}

void CModListView::on_disableButton_clicked()
{
	QString modName = ui->allModsView->currentIndex().data(ModRoles::ModNameRole).toString();
	disableModByName(modName);
	checkManagerErrors();
}

void CModListView::disableModByName(QString modName)
{
	manager->disableMod(modName);
	modModel->modChanged(modName);
}

QStringList CModListView::getModsToInstall(QString mod)
{
	QStringList result;
	QStringList candidates;
	QStringList processed;

	candidates.push_back(mod);
	while (!candidates.empty())
	{
		QString potentialToInstall = candidates.back();
		candidates.pop_back();
		processed.push_back(potentialToInstall);

		if (modStateModel->isSubmod(potentialToInstall))
		{
			QString topParent = modStateModel->getTopParent(potentialToInstall);
			if (modStateModel->isModInstalled(topParent))
			{
				if (modStateModel->isModUpdateAvailable(topParent))
					potentialToInstall = modStateModel->getTopParent(potentialToInstall);
				// else - potentially broken mod that depends on non-existing submod
			}
			else
				potentialToInstall = modStateModel->getTopParent(potentialToInstall);
		}

		if (!modStateModel->isModInstalled(potentialToInstall))
			result.push_back(potentialToInstall);

		if (modStateModel->isModExists(potentialToInstall))
		{
			QStringList dependencies = modStateModel->getMod(potentialToInstall).getDependencies();
			for (const auto & dependency : dependencies)
			{
				if (!processed.contains(dependency) && !candidates.contains(dependency))
					candidates.push_back(dependency);
			}
		}
	}
	result.removeDuplicates();
	return result;
}

void CModListView::on_updateButton_clicked()
{
	QModelIndex selectedMod = ui->allModsView->currentIndex();
	if (!selectedMod.isValid())
	{
		logGlobal->error("Update failed! Invalid index selected but update button is not locked!");
		return;
	}

	QString modName = selectedMod.data(ModRoles::ModNameRole).toString();
	if (modName.isEmpty())
	{
		logGlobal->error("Update failed! Model index is valid but mod name is empty!");
		return;
	}

	doUpdateMod(modName);

	ui->updateButton->setEnabled(false);
}

void CModListView::doUpdateMod(const QString & modName)
{
	auto targetMod = modStateModel->getMod(modName);

	if(targetMod.isUpdateAvailable())
		downloadMod(targetMod);

	for(const auto & name : getModsToInstall(modName))
	{
		auto mod = modStateModel->getMod(name);
		// update required mod, install missing (can be new dependency)
		if((mod.isUpdateAvailable() && manager->isModManageable(name)) || !mod.isInstalled())
			downloadMod(mod);
	}
}

void CModListView::openModDirectory(const QString & modName)
{
	QString tmp = modName;
	tmp.replace(".", "/Mods/");

	ResourcePath resID(std::string("Mods/") + tmp.toStdString(), EResType::DIRECTORY);
	// Get location of the mod, in case-insensitive way
	QString modDir = pathToQString(*CResourceHandler::get()->getResourceName(resID));

	Helper::revealDirectoryInFileBrowser(modDir);
}

void CModListView::on_uninstallButton_clicked()
{
	QString modName = ui->allModsView->currentIndex().data(ModRoles::ModNameRole).toString();

	doUninstallMod(modName);

	checkManagerErrors();
}

void CModListView::on_installButton_clicked()
{
	QString modName = ui->allModsView->currentIndex().data(ModRoles::ModNameRole).toString();

	doInstallMod(modName);

	ui->installButton->setEnabled(false);
}

void CModListView::downloadMod(const ModState & mod)
{
	if (enqueuedModDownloads.contains(mod.getID()))
		return;

	enqueuedModDownloads.push_back(mod.getID());
	downloadFile(mod.getID() + ".zip", mod.getDownloadUrl(), mod.getName(), mod.getDownloadSizeBytes());
}

void CModListView::downloadFile(QString file, QUrl url, QString description, qint64 sizeBytes)
{
	if(!dlManager)
	{
		dlManager = new CDownloadManager();
		ui->progressWidget->setVisible(true);
		connect(dlManager, SIGNAL(downloadProgress(QString,qint64,qint64)),
			this, SLOT(downloadProgress(QString,qint64,qint64)));
		connect(dlManager, SIGNAL(downloadFileFinished(QString)),
			this, SLOT(onDownloadFileFinished(QString)));

		connect(dlManager, SIGNAL(finished(QStringList,QStringList,QStringList)),
			this, SLOT(downloadFinished(QStringList,QStringList,QStringList)));

		connect(modModel, &ModStateItemModel::dataChanged, filterModel, &QAbstractItemModel::dataChanged);
	}

	enqueuedDownloadDescriptions[file] = description;
	enqueuedDownloadFiles.push_back(file);
	if(activeDownloadFile.isEmpty())
		activeDownloadFile = file;

	Helper::keepScreenOn(true);
	dlManager->downloadFile(url, file, sizeBytes);
}

void CModListView::downloadProgress(QString currentFile, qint64 current, qint64 max)
{
	if(importOperation)
		return;

	Q_UNUSED(currentFile);

	const auto toMegabytes = [](qint64 bytes){ return QString::number(bytes / (1024.0 * 1024.0), 'f', 1); };

	// progress is summed over all downloads in the batch, which run concurrently
	const auto batchFiles = enqueuedDownloadDescriptions.keys();
	const bool batchHasOnlyMods = std::all_of(batchFiles.begin(), batchFiles.end(), [this](const QString & file)
	{
		return file.endsWith(".zip") && enqueuedModDownloads.contains(file.chopped(4));
	});

	QString progressBarFormat;
	if(batchHasOnlyMods && enqueuedModDownloads.size() > 1)
		progressBarFormat = tr("Downloading %n mods. %p% (%v MB out of %m MB) finished", "", static_cast<int>(enqueuedModDownloads.size()));
	else
		progressBarFormat = tr("Downloading %1. %p% (%v MB out of %m MB) finished").arg(enqueuedDownloadDescriptions.value(activeDownloadFile, activeDownloadFile));

	// text shows megabytes, but %v and %m of progress bar would show its range, which is in kilobytes
	progressBarFormat
		.replace("%v", toMegabytes(current))
		.replace("%m", toMegabytes(max));
	ui->progressBar->setFormat(progressBarFormat);

	// maximum of 0 switches progress bar to busy indicator that hides text
	ui->progressBar->setVisible(true);
	ui->progressBar->setMaximum(std::max<qint64>(1, max / 1024));
	ui->progressBar->setValue(current / 1024);
}

void CModListView::onDownloadFileFinished(QString fileName)
{
	enqueuedDownloadFiles.removeAll(fileName);

	if(activeDownloadFile == fileName)
		activeDownloadFile = enqueuedDownloadFiles.empty() ? QString() : enqueuedDownloadFiles.front();
}

void CModListView::extractionProgress(qint64 current, qint64 max)
{
	// display progress, in extracted files
	ui->progressBar->setVisible(true);
	ui->progressBar->setMaximum(max);
	ui->progressBar->setValue(current);
}

void CModListView::contentExtractionProgress(QString modName, qint64 current, qint64 max)
{
	const QString modDisplayName = modStateModel->isModExists(modName) ? modStateModel->getMod(modName).getName() : modName;

	ui->progressBar->setVisible(true);
	ui->progressBar->setFormat(tr("Extracting content.zip (%1/%2) for %3").arg(current).arg(max).arg(modDisplayName));
	ui->progressBar->setMaximum(max);
	ui->progressBar->setValue(current);
}

void CModListView::downloadFinished(QStringList savedFiles, QStringList failedFiles, QStringList errors)
{
	QString title = tr("Download failed");
	QString firstLine = tr("Unable to download all files.\n\nEncountered errors:\n\n");
	QString lastLine = tr("\n\nProcess successfully downloaded files?");
	bool doInstallFiles = false;

	// if all files were d/loaded there should be no errors. And on failure there must be an error
	assert(failedFiles.empty() == errors.empty());

	bool retryRepositories = false;
	QStringList modsToRetry;
	const bool firstLaunch = !settings["launcher"]["setupCompleted"].Bool();

	if(firstLaunch && !failedFiles.empty())
	{
		logGlobal->warn("Failed to update mod repositories during first launch: %s", errors.join("; ").toStdString());
		doInstallFiles = !savedFiles.empty();
	}
	else if(dlManager->hasCertificateErrors() && !settings["launcher"]["ignoreSslErrors"].Bool() && askToIgnoreSslErrors())
	{
		for(const auto & file : failedFiles)
		{
			const QString modName = QFileInfo(file).completeBaseName();
			if(file.endsWith(".zip", Qt::CaseInsensitive) && enqueuedModDownloads.contains(modName))
				modsToRetry.push_back(modName);
			else
				retryRepositories = true;
		}
		// repository refresh downloads all repository files again, so files that it would download must not be installed now
		doInstallFiles = !retryRepositories;
	}
	else if(savedFiles.empty())
	{
		// no successfully downloaded mods
		EnhancedMessageBox::warning(this, title, firstLine + errors.join("\n"), QDialogButtonBox::Ok, QDialogButtonBox::Ok);
	}
	else if(!failedFiles.empty())
	{
		// some mods were not downloaded
		const auto result = EnhancedMessageBox::warning(this, title, firstLine + errors.join("\n") + lastLine, QDialogButtonBox::Yes | QDialogButtonBox::No, QDialogButtonBox::No);

		if(result == QDialogButtonBox::Yes)
			doInstallFiles = true;
	}
	else
	{
		// everything OK
		doInstallFiles = true;
	}

	enqueuedModDownloads.clear();
	enqueuedDownloadFiles.clear();
	enqueuedDownloadDescriptions.clear();
	activeDownloadFile.clear();
	dlManager->deleteLater();
	dlManager = nullptr;

	ui->progressBar->setMaximum(0);
	ui->progressBar->setValue(0);

	if(doInstallFiles)
		installDownloadedFiles(savedFiles);

	Helper::keepScreenOn(dlManager != nullptr || importOperation != nullptr);
	hideProgressBar();

	if(retryRepositories)
		loadRepositories();

	for(const auto & modName : modsToRetry)
		if(modStateModel->isModExists(modName))
			downloadMod(modStateModel->getMod(modName));
}

static void cleanupDownloadedArchives(const QStringList & files)
{
	for(const auto & file : files)
	{
		if(file.endsWith(".zip", Qt::CaseInsensitive))
		{
			logGlobal->info("Erasing archive '%s'", file.toStdString());
			QFile::remove(file);
		}
	}
}

void CModListView::installDownloadedFiles(QStringList files)
{
	if(importOperation)
	{
		connect(importOperation, &QObject::destroyed, this, [this, files, canceled = pendingImportsCanceled]()
		{
			if(*canceled)
				cleanupDownloadedArchives(files);
			else
				installDownloadedFiles(files);
		}, Qt::QueuedConnection);
		return;
	}
	installFiles(files);
	cleanupDownloadedArchives(files);
}

bool CModListView::askToIgnoreSslErrors()
{
	const QString message = tr(
		"VCMI could not confirm that it is connected to the real download server.\n\n"
		"This usually happens on older systems, such as Windows 7, that are missing recent security updates.\n\n"
		"However, it may also mean that someone is tampering with your internet connection, for example on a public Wi‑Fi network. "
		"In that case, downloaded files could be replaced with harmful ones.\n\n"
		"Do you want to turn off this check and try again? You can turn it back on at any time in launcher settings, using the \"Ignore SSL errors\" option.");

	auto answer = EnhancedMessageBox::warning(this, tr("Unable to verify download server"), message, QDialogButtonBox::Yes | QDialogButtonBox::No, QDialogButtonBox::No);
	if(answer != QDialogButtonBox::Yes)
		return false;

	Settings node = settings.write["launcher"]["ignoreSslErrors"];
	node->Bool() = true;
	Helper::getMainWindow()->getSettingsView()->loadSettings();
	return true;
}

void CModListView::showExternalProgress(const QString & format, int current, int max)
{
	ui->progressWidget->setVisible(true);
	ui->progressBar->setFormat(format);
	ui->progressBar->setMaximum(max);
	ui->progressBar->setValue(current);
}

void CModListView::hideExternalProgress()
{
	if(dlManager == nullptr && !importOperation)
	{
		ui->progressWidget->setVisible(false);
		ui->progressBar->setMaximum(0);
		ui->progressBar->setValue(0);
	}
}

void CModListView::hideProgressBar()
{
	if(dlManager == nullptr && !importOperation) // it was not recreated meanwhile
	{
		ui->progressWidget->setVisible(false);
		ui->progressBar->setMaximum(0);
		ui->progressBar->setValue(0);
	}
}

bool CModListView::askOverwriteDialog(const QString & windowTitle, const QString & message, int conflictCount, bool & applyToAll, bool & overwriteAll)
{
	if(applyToAll)
		return overwriteAll;

	const auto buttons = QDialogButtonBox::Yes | QDialogButtonBox::No;
	if(conflictCount <= 1)
		return EnhancedMessageBox::question(this, windowTitle, message, buttons) == QDialogButtonBox::Yes;

	const auto choice = EnhancedMessageBox::question(this, windowTitle, message, buttons | QDialogButtonBox::YesToAll | QDialogButtonBox::NoToAll);
	if(choice == QDialogButtonBox::YesToAll || choice == QDialogButtonBox::NoToAll)
	{
		applyToAll = true;
		overwriteAll = choice == QDialogButtonBox::YesToAll;
	}
	return choice == QDialogButtonBox::Yes || choice == QDialogButtonBox::YesToAll;
}

namespace
{
enum class EZipType
{
	MODS,
	MAPS,
	SAVES,
	UNKNOWN
};

EZipType classifyZipArchive(const std::vector<std::string> & fileList, const QString & archiveId,
                            std::vector<ModStateController::ArchiveMod> & mods)
{
	mods = ModStateController::detectMods(fileList, archiveId);
	if(!mods.empty())
		return EZipType::MODS;

	bool hasMaps = false;
	bool hasSaves = false;

	for(const auto & file : fileList)
	{
		QString lower = QString::fromStdString(file).toLower();
		// Check for map files anywhere
		if(lower.endsWith(".h3m") || lower.endsWith(".h3c") || lower.endsWith(".vmap") || lower.endsWith(".vcmp"))
			hasMaps = true;

		// Check for save files
		if(lower.endsWith(".vsgm1"))
			hasSaves = true;
	}

	if(hasMaps)
		return EZipType::MAPS;
	if(hasSaves)
		return EZipType::SAVES;
	return EZipType::UNKNOWN;
}

QString existingConfigName(const QDir & directory, const QString & name)
{
	for(const auto & file : directory.entryList(QDir::Files))
		if(file.compare(name, Qt::CaseInsensitive) == 0)
			return file;
	return {};
}
}

struct CModListView::PreparedImport
{
	QString sourceName;
	QString sourcePath;
	std::unique_ptr<QTemporaryDir> staging;
	std::unique_ptr<ZipArchive> archive;
	std::vector<ModStateController::ArchiveMod> mods;
	EZipType type = EZipType::UNKNOWN;
	QMap<QString, QString> configFiles;
	QStringList errors;

	QString stagingPath()
	{
		if(!staging)
			staging = std::make_unique<QTemporaryDir>(CLauncherDirs::downloadsPath() + "/.vcmi-import-XXXXXX");
		if(!staging->isValid())
			throw std::runtime_error(staging->errorString().toStdString());
		return staging->path();
	}
};

CModListView::PreparedImport CModListView::prepareImport(const QString & file, const QString & realFilename,
                                                       bool manualImport)
{
	PreparedImport result;
	result.sourceName = QFileInfo(realFilename).fileName();
	result.sourcePath = file;
	if(realFilename.endsWith(".json", Qt::CaseInsensitive))
	{
		const QDir configDir(pathToQString(VCMIDirs::get().userConfigPath()));
		const auto name = existingConfigName(configDir, result.sourceName);
		if(!name.isEmpty())
		{
			const QString staged = result.stagingPath() + '/' + name;
			if(Helper::performNativeCopy(file, staged))
				result.configFiles.insert(name, staged);
			else
				result.errors.push_back(tr("Failed to prepare file for import: %1").arg(result.sourceName));
		}
		return result;
	}

	// Minizip needs a local path, but the original name determines the mod ID.
	QFile source(file);
	if(file.startsWith("content://", Qt::CaseInsensitive) || !source.open(QIODevice::ReadOnly))
	{
		result.sourcePath = result.stagingPath() + "/archive.zip";
		if(!Helper::performNativeCopy(file, result.sourcePath))
		{
			result.errors.push_back(tr("Failed to prepare file for import: %1").arg(result.sourceName));
			return result;
		}
	}
	source.close();

	const QString archiveId = ModStateController::modIdFromArchivePath(realFilename, manualImport);
	result.archive = std::make_unique<ZipArchive>(qstringToPath(result.sourcePath));
	const auto files = result.archive->listFiles();
	result.type = classifyZipArchive(files, archiveId, result.mods);
	const auto configs = ModStateController::detectConfigFiles(files, result.mods);
	for(const auto & entry : configs)
	{
		const QString name = QFileInfo(QString::fromStdString(entry)).fileName();
		const QStringList stagedNames = result.configFiles.keys();
		if(stagedNames.contains(name, Qt::CaseInsensitive))
		{
			logGlobal->warn("Skipping duplicate config file '%s' in '%s'", entry, file.toStdString());
			continue;
		}
		const QString directory = result.stagingPath() + "/config";
		if(!result.archive->extract(qstringToPath(directory), entry))
		{
			result.errors.push_back(tr("Failed to extract archive entry: %1").arg(name));
			continue;
		}
		QFile staged(directory + '/' + QString::fromStdString(entry));
		try
		{
			if(!staged.open(QIODevice::ReadOnly))
				throw std::runtime_error(staged.errorString().toStdString());
			const auto data = staged.readAll();
			if(staged.error() != QFile::NoError)
				throw std::runtime_error(staged.errorString().toStdString());
			JsonParsingSettings parserSettings;
			parserSettings.strict = true;
			if(!JsonNode(data.constData(), data.size(), parserSettings, entry).isStruct())
				throw std::runtime_error("Expected a JSON object");
			result.configFiles.insert(name, staged.fileName());
		}
		catch(const std::runtime_error & e)
		{
			logGlobal->warn("Invalid config file '%s' in '%s': %s", entry, file.toStdString(), e.what());
			result.errors.push_back(tr("Config file %1 is invalid and was skipped").arg(name));
		}
	}
	if(result.type == EZipType::UNKNOWN && configs.empty())
		result.errors.push_back(tr("Archive does not contain mods, maps or saves"));
	if(result.type != EZipType::MODS)
		result.archive.reset();
	return result;
}

bool CModListView::confirmConfigImport(std::vector<PreparedImport> & prepared, bool hasOtherData)
{
	const QDir configDir(pathToQString(VCMIDirs::get().userConfigPath()));
	QStringList existing = configDir.entryList(QDir::Files);
	for(auto & source : prepared)
	{
		QStringList conflicts;
		for(const auto & name : source.configFiles.keys())
		{
			if(existing.contains(name, Qt::CaseInsensitive))
				conflicts.push_back(name);
			else
				existing.push_back(name);
		}
		if(conflicts.isEmpty())
			continue;

		const auto question = tr("Do you want to replace the following config files?\n\n%1").arg(conflicts.join("\n"));
		QMessageBox confirmation(QMessageBox::Warning, tr("Replace config files?"),
			source.sourceName + "\n\n" + question, QMessageBox::NoButton, this);
		confirmation.setTextFormat(Qt::PlainText);
		auto * replaceButton = confirmation.addButton(tr("Replace config"), QMessageBox::ActionRole);
		QPushButton * skipButton = nullptr;
		if(hasOtherData)
			skipButton = confirmation.addButton(tr("Skip config"), QMessageBox::ActionRole);
		auto * cancelButton = confirmation.addButton(tr("Cancel import"), QMessageBox::ActionRole);
		confirmation.setDefaultButton(replaceButton);
		confirmation.setEscapeButton(cancelButton);
		confirmation.exec();
		const auto * answer = confirmation.clickedButton();
		if(!answer || answer == cancelButton)
			return false;
		if(answer == skipButton)
			for(const auto & name : conflicts)
				source.configFiles.remove(name);
	}
	return true;
}

void CModListView::applyConfigImport(const std::vector<PreparedImport> & prepared)
{
	const QDir configDir(pathToQString(VCMIDirs::get().userConfigPath()));
	QStringList errors;
	QStringList replaced;
	QStringList failed;
	for(const auto & source : prepared)
	{
		errors += source.errors;
		for(auto it = source.configFiles.cbegin(); it != source.configFiles.cend(); ++it)
		{
			const auto existing = existingConfigName(configDir, it.key());
			const QString name = existing.isEmpty() ? it.key() : existing;
			QFile file(it.value());
			QSaveFile destination(configDir.filePath(name));
			if(!QDir().mkpath(configDir.path()) || !file.open(QIODevice::ReadOnly)
				|| !destination.open(QIODevice::WriteOnly))
			{
				failed.push_back(name);
				continue;
			}
			const auto data = file.readAll();
			if(file.error() != QFile::NoError || destination.write(data) != data.size() || !destination.commit())
				failed.push_back(name);
			else
				replaced.push_back(name);
		}
	}
	if(!replaced.isEmpty())
		Helper::reLoadSettings();
	replaced.removeDuplicates();
	failed.removeDuplicates();
	if(!errors.isEmpty())
		EnhancedMessageBox::warning(this, tr("Import failed"), errors.join("\n"));
	if(!failed.isEmpty())
		EnhancedMessageBox::warning(this, tr("Import failed"),
			tr("Failed to replace config files:\n%1").arg(failed.join("\n")));
	else if(!replaced.isEmpty())
		EnhancedMessageBox::acknowledge(this, tr("Import complete"),
			tr("Replaced config files:\n%1").arg(replaced.join("\n")));
}

bool CModListView::isImportInProgress() const
{
	return !importOperation.isNull();
}

void CModListView::installFiles(QStringList files, bool manualImport)
{
	if(importOperation)
	{
		connect(importOperation, &QObject::destroyed, this,
			[this, files, manualImport, canceled = pendingImportsCanceled]()
		{
			if(!*canceled)
				installFiles(files, manualImport);
		}, Qt::QueuedConnection);
		return;
	}

	auto restoreImportUi = vstd::makeScopeGuard([this]()
	{
		pendingImportsCanceled.reset();
		ui->abortButton->setEnabled(true);
		Helper::keepScreenOn(dlManager != nullptr);
		hideProgressBar();
		emit importStateChanged();
	});
	pendingImportsCanceled = std::make_shared<bool>(false);
	auto operation = std::make_unique<QObject>();
	importOperation = operation.get();
	ui->abortButton->setEnabled(false);
	emit importStateChanged();
	bool hasArchives = false;
	bool hasConfigFiles = false;
	for(const auto & file : files)
	{
		const QString path = Helper::getRealPath(file);
		if(path.endsWith(".zip", Qt::CaseInsensitive))
		{
			hasArchives = true;
			break;
		}
		if(manualImport && path.endsWith(".json", Qt::CaseInsensitive))
			hasConfigFiles = true;
	}
	if(hasArchives || hasConfigFiles)
	{
		if(hasArchives)
			Helper::getMainWindow()->switchToModsTab();
		ui->progressWidget->setVisible(true);
		ui->progressBar->setFormat(hasArchives ? tr("Inspecting archive...")
			: tr("Preparing selected files for import..."));
		ui->progressBar->setRange(0, 0);
		Helper::keepScreenOn(true);
		qApp->processEvents();
	}

	std::vector<PreparedImport> prepared;
	QStringList maps;
	QStringList saves;
	QStringList images;
	QStringList exe;
	bool repositoryFilesEnqueued = false;

	for(QString filename : files)
	{
		QString realFilename = Helper::getRealPath(filename);
	
		if(realFilename.endsWith(".zip", Qt::CaseInsensitive)
			|| (manualImport && realFilename.endsWith(".json", Qt::CaseInsensitive)))
		{
			try
			{
				auto inspection = std::async(std::launch::async, [filename, realFilename, manualImport]()
				{
					return prepareImport(filename, realFilename, manualImport);
				});
				while(inspection.wait_for(std::chrono::milliseconds(10)) != std::future_status::ready)
					qApp->processEvents();
				prepared.push_back(inspection.get());
				const auto & source = prepared.back();
				if(source.type == EZipType::MAPS)
					maps.push_back(source.sourcePath);
				else if(source.type == EZipType::SAVES)
					saves.push_back(source.sourcePath);
			}
			catch(const std::runtime_error & e)
			{
				logGlobal->warn("Install file failed for %s. Reason: %s", filename.toStdString(), e.what());
				EnhancedMessageBox::warning(this, tr("Import failed"), tr("Failed to install file %1.\nReason: %2.\nPlease report this issue to developers").arg(Helper::getRealPath(filename), QString::fromStdString(e.what())));
			}
			continue;
		}
		else if(realFilename.endsWith(".h3m", Qt::CaseInsensitive) || realFilename.endsWith(".h3c", Qt::CaseInsensitive) || realFilename.endsWith(".vmap", Qt::CaseInsensitive) || realFilename.endsWith(".vcmp", Qt::CaseInsensitive))
			maps.push_back(filename);
		else if(realFilename.endsWith(".vsgm1", Qt::CaseInsensitive))
			saves.push_back(filename);
		if(realFilename.endsWith(".exe", Qt::CaseInsensitive))
			exe.push_back(filename);
		else if(realFilename.endsWith(".json", Qt::CaseInsensitive))
		{
			//download and merge additional files
			JsonNode repoData = JsonUtils::jsonFromFile(filename);
			if(repoData["name"].isNull())
			{
				// MODS COMPATIBILITY: in 1.6, repository list contains mod list directly, in 1.7 it is located in 'availableMods' node
				const auto & availableRepositoryMods = repoData["availableMods"].isNull() ? repoData : repoData["availableMods"];

				// This is main repository index. Download all referenced mods
				for(const auto & [modName, modJson] : availableRepositoryMods.Struct())
				{
					auto modNameLower = boost::algorithm::to_lower_copy(modName);

					// plain string is URL to mod.json, which is expected to provide all other fields
					JsonNode modEntry;
					if(modJson.isString())
						modEntry["mod"] = modJson;
					else
						modEntry = modJson;

					auto modJsonUrl = std::as_const(modEntry)["mod"];
					auto modDescriptionUrl = std::as_const(modEntry)["descriptionURL"];
					if(!modJsonUrl.isNull())
					{
						downloadFile(QString::fromStdString(modName + ".json"), QString::fromStdString(modJsonUrl.String()), tr("mods repository index"));
						repositoryFilesEnqueued = true;
					}
					if(!modDescriptionUrl.isNull())
					{
						downloadFile(QString::fromStdString(modName + ".md"), QString::fromStdString(modDescriptionUrl.String()), tr("mods repository index"));
						repositoryFilesEnqueued = true;
					}

					accumulatedRepositoryData[modNameLower] = modEntry;
				}
			}
			else
			{
				// This is json of a single mod. Extract name of mod and add it to repo
				auto modName = QFileInfo(realFilename).completeBaseName().toStdString();
				auto modNameLower = boost::algorithm::to_lower_copy(modName);
				JsonUtils::merge(accumulatedRepositoryData[modNameLower], repoData);
			}
		}
		else if(realFilename.endsWith(".png", Qt::CaseInsensitive))
			images.push_back(filename);
		else if(realFilename.endsWith(".md", Qt::CaseInsensitive))
		{
			// This is description of a single mod. Extract name of mod and add it to index
			auto modName = QFileInfo(realFilename).completeBaseName().toStdString();
			auto modNameLower = boost::algorithm::to_lower_copy(modName);
			QFile file(realFilename);
			if(file.open(QFile::ReadOnly))
			{
				const auto data = file.readAll();
				std::string modDescriptions(data.data(), data.size());
				ModDescription::mergeModDescriptions(accumulatedRepositoryData[modNameLower], modDescriptions);
			}
			else
				logGlobal->error("Failed to open file %s. Reason: %s", qUtf8Printable(filename), qUtf8Printable(file.errorString()));
		}

	}

	const bool hasOtherData = !maps.empty() || !saves.empty() || !exe.empty() || !images.empty()
		|| std::any_of(prepared.begin(), prepared.end(), [](const PreparedImport & source)
		{
			return !source.mods.empty();
		});
	if(!confirmConfigImport(prepared, hasOtherData))
	{
		*pendingImportsCanceled = true;
		return;
	}

	if (!accumulatedRepositoryData.isNull() && !repositoryFilesEnqueued)
	{
		logGlobal->info("Installing repository: started");
		manager->setRepositoryData(accumulatedRepositoryData);
		modModel->reloadViewModel();
		accumulatedRepositoryData.clear();

		static const QString repositoryCachePath = CLauncherDirs::downloadsPath() + "/repositoryCache.json";
		JsonUtils::jsonToFile(repositoryCachePath, modStateModel->getRepositoryData());
		logGlobal->info("Installing repository: ended");
	}

	QStringList installedMods;
	for(auto & source : prepared)
	{
		if(source.mods.empty())
			continue;
		if(!activatingPreset.isEmpty())
		{
			modStateModel->activatePreset(activatingPreset);
			activatingPreset.clear();
		}
		installedMods += manager->installMods(*source.archive, source.mods);
		source.archive.reset();
	}
	if(!installedMods.empty())
		finishModInstallation(installedMods);
	checkManagerErrors();

	if(!maps.empty())
	{
		logGlobal->info("Installing maps: started");
		installMaps(maps);
		logGlobal->info("Installing maps: ended");
	}

	if(!saves.empty())
	{
		logGlobal->info("Installing saves: started");
		installSaves(saves);
		logGlobal->info("Installing saves: ended");
	}

	if(!exe.empty())
	{
		logGlobal->info("Installing chronicles: started");
		ui->progressWidget->setVisible(true);
		ui->abortButton->setEnabled(false);

		std::atomic<float> progress = 0.0f;
		const auto installerCount = static_cast<int>(exe.size());

		Helper::keepScreenOn(true);

		auto futureExtract = std::async(std::launch::async, [exe, &progress]()
		{
			ChroniclesExtractor ce([&progress](float value) { progress.store(value, std::memory_order_relaxed); });
			return ce.installChronicles(exe);
		});

		while(futureExtract.wait_for(std::chrono::milliseconds(10)) != std::future_status::ready)
		{
			const float currentProgress = progress.load(std::memory_order_relaxed);
			const int currentInstaller = std::min(installerCount, static_cast<int>(currentProgress * installerCount) + 1);
			if(installerCount > 1)
				ui->progressBar->setFormat(tr("Installing Heroes Chronicles %1/%2 (%p%)").arg(currentInstaller).arg(installerCount));
			else
				ui->progressBar->setFormat(tr("Installing Heroes Chronicles (%p%)"));
			extractionProgress(static_cast<int>(currentProgress * 1000.f), 1000);
			qApp->processEvents();
		}
		const auto extractResult = futureExtract.get();

		Helper::keepScreenOn(false);
		hideProgressBar();
		ui->progressWidget->setVisible(false);
		//update
		reload("chronicles");
		if(modStateModel->isModExists("chronicles"))
			enableModByName("chronicles");
		logGlobal->info("Installing chronicles: ended");

		if(extractResult & ChroniclesExtractor::ChroniclesInstallResultMask::ExtractError)
			EnhancedMessageBox::critical(this, {}, tr("Extracting error!"));
		if(extractResult & ChroniclesExtractor::ChroniclesInstallResultMask::InvalidFile)
			EnhancedMessageBox::critical(this, tr("Invalid file selected"), tr("You have to select a Heroes Chronicles installer file!"));
	}

	if(!images.empty())
		loadScreenshots();

	// Reloading the mod list can write modSettings.json, so restore the backup last.
	applyConfigImport(prepared);
}

namespace
{
QString resolveSaveFileName(const QString & originalPath, const QString & realPath)
{
	QString fileName = QFileInfo(realPath).fileName();
	if(fileName.isEmpty())
		fileName = originalPath.startsWith("content://", Qt::CaseInsensitive) ? QUrl(originalPath).fileName(QUrl::FullyDecoded)	: QFileInfo(originalPath).fileName();
	return fileName;
}

bool isSameFile(const QString & first, const QString & second)
{
	const QString canonical = QFileInfo(first).canonicalFilePath();
	return !canonical.isEmpty() && canonical == QFileInfo(second).canonicalFilePath();
}

int countSaveConflicts(const QStringList & saves, const QString & saveDestDir)
{
	int conflictCount = 0;

	for(const auto & save : saves)
	{
		QString realSavePath = Helper::getRealPath(save);
		if(realSavePath.endsWith(".zip", Qt::CaseInsensitive))
		{
			ZipArchive archive(qstringToPath(realSavePath));
			auto fileList = archive.listFiles();

			for(const auto & file : fileList)
			{
				QString relativePath = QString::fromUtf8(file.data(), static_cast<int>(file.size()));
				if(!relativePath.endsWith(".vsgm1", Qt::CaseInsensitive))
					continue;

				if(QFile::exists(saveDestDir + relativePath))
					conflictCount++;
			}
			continue;
		}

		QString fileName = resolveSaveFileName(save, realSavePath);
		if(fileName.isEmpty())
			continue;
		if(QFile::exists(saveDestDir + fileName) && !isSameFile(realSavePath, saveDestDir + fileName))
			conflictCount++;
	}

	return conflictCount;
}

/// Moves a freshly imported file over the old save, so a failed import never costs the old one
bool replaceSave(const QString & importedPath, const QString & destinationPath)
{
	boost::system::error_code error;
	boost::filesystem::create_directories(qstringToPath(destinationPath).parent_path(), error);
	boost::filesystem::rename(qstringToPath(importedPath), qstringToPath(destinationPath), error);
	if(!error)
		return true;

	logGlobal->warn("Failed to move imported save to %s. Reason: %s", destinationPath.toStdString(), error.message());
	QFile::remove(importedPath);
	return false;
}

template<typename AskOverwriteFn>
bool shouldOverwriteSave(const AskOverwriteFn & askOverwrite, const QString & destinationPath, const QString & entryName)
{
	if(!QFile::exists(destinationPath))
		return true;

	return askOverwrite(entryName);
}

template<typename AskOverwriteFn>
void importSaveFromArchive(CModListView * view, ZipArchive & archive, const QString & realSavePath, const boost::filesystem::path & savesPath, const QString & saveDestDir, const AskOverwriteFn & askOverwrite, int & importedCount)
{
	const auto importPath = savesPath / ".import";
	boost::system::error_code error;
	boost::filesystem::remove_all(importPath, error); // left over from an interrupted import
	const auto fileList = archive.listFiles();
	for(const auto & file : fileList)
	{
		QString relativePath = QString::fromUtf8(file.data(), static_cast<int>(file.size()));
		if(!relativePath.endsWith(".vsgm1", Qt::CaseInsensitive))
			continue;

		const QString destinationPath = saveDestDir + relativePath;
		if(!shouldOverwriteSave(askOverwrite, destinationPath, relativePath))
			continue;

		if(archive.extract(importPath, file) && replaceSave(pathToQString(importPath / qstringToPath(relativePath)), destinationPath))
			importedCount++;
		else
		{
			logGlobal->warn("Failed to import save %s from archive %s", relativePath.toStdString(), realSavePath.toStdString());
			EnhancedMessageBox::warning(view, QObject::tr("Import failed"), QObject::tr("Failed to import save %1 from %2").arg(relativePath, realSavePath));
		}
	}
	boost::filesystem::remove_all(importPath, error);
}

template<typename AskOverwriteFn>
void importSingleSaveFile(CModListView * view, const QString & sourcePath, const QString & fileName, const QString & saveDestDir, const AskOverwriteFn & askOverwrite, int & importedCount)
{
	const QString destinationPath = saveDestDir + fileName;
	// e.g. a save picked straight from the Saves folder - copying it over itself would destroy it
	if(isSameFile(sourcePath, destinationPath))
	{
		importedCount++;
		return;
	}

	if(!shouldOverwriteSave(askOverwrite, destinationPath, fileName))
		return;

	const QString importedPath = destinationPath + ".import";
	QFile::remove(importedPath);
	if(Helper::performNativeCopy(sourcePath, importedPath) && replaceSave(importedPath, destinationPath))
	{
		importedCount++;
		return;
	}

	logGlobal->warn("Failed to import save file %s to %s", sourcePath.toStdString(), destinationPath.toStdString());
	EnhancedMessageBox::warning(view, QObject::tr("Import failed"), QObject::tr("Failed to import save file %1").arg(sourcePath));
}
}

void CModListView::installSaves(QStringList saves)
{
	const auto savesPath = VCMIDirs::get().userSavePath();
	boost::filesystem::create_directories(savesPath);

	QDir savesDir(pathToQString(savesPath));
	const auto saveDestDir = savesDir.absolutePath() + QChar{'/'};

	int importedCount = 0;
	int conflictCount = 0;
	try
	{
		conflictCount = countSaveConflicts(saves, saveDestDir);
	}
	catch(const std::runtime_error & e)
	{
		logGlobal->warn("Failed to inspect selected saves for conflicts. Reason: %s", e.what());
	}

	bool applyToAll = false;
	bool overwriteAll = false;
	const auto askOverwrite = [this, conflictCount, &applyToAll, &overwriteAll](const QString & entryName)
	{
		return askOverwriteDialog(
			tr("Save exists"),
			tr("Save '%1' already exists. Do you want to overwrite it?").arg(entryName),
			conflictCount,
			applyToAll,
			overwriteAll);
	};

	for(const auto & save : saves)
	{
		QString realSavePath = Helper::getRealPath(save);

		if(realSavePath.endsWith(".zip", Qt::CaseInsensitive))
		{
			try
			{
				ZipArchive archive(qstringToPath(realSavePath));
				importSaveFromArchive(this, archive, realSavePath, savesPath, saveDestDir, askOverwrite, importedCount);
			}
			catch(const std::runtime_error & e)
			{
				logGlobal->warn("Failed to import saves from %s. Reason: %s", realSavePath.toStdString(), e.what());
				EnhancedMessageBox::warning(this, tr("Import failed"), tr("Failed to import saves from %1.\nReason: %2").arg(realSavePath, QString::fromUtf8(e.what())));
			}
			continue;
		}

		QString fileName = resolveSaveFileName(save, realSavePath);
		if(fileName.isEmpty())
			continue;

		// on Android the real path is only a file name, the content address is needed to read the file
		importSingleSaveFile(this, save, fileName, saveDestDir, askOverwrite, importedCount);
	}

	if(importedCount > 0)
		EnhancedMessageBox::acknowledge(this, tr("Success"), tr("Imported %1 save files").arg(importedCount));
}

void CModListView::finishModInstallation(const QStringList & modNames)
{
	QStringList modsToEnable;

	// Updated mods are replaced on disk without changes to the preset, so they keep their state and state of their submods
	for(const auto & mod : modNames)
		if(!modStateModel->isModInstalled(mod))
			modsToEnable.push_back(mod);

	QStringList enabledRootModsBefore;
	for(const auto & mod : modStateModel->getAllMods())
		if(!modStateModel->isSubmod(mod) && modStateModel->isModEnabled(mod))
			enabledRootModsBefore.push_back(mod);

	try
	{
		reload(modNames.back(), modsToEnable);
	}
	catch(const std::runtime_error & e)
	{
		EnhancedMessageBox::warning(this, tr("Import failed"),
			tr("Failed to update mod list: %1").arg(QString::fromUtf8(e.what())));
		return;
	}

	// mods that were not activated on reload, e.g. due to dependencies that are installed but disabled
	vstd::erase_if(modsToEnable, [this](const QString & mod){ return !modStateModel->isModExists(mod) || modStateModel->isModEnabled(mod); });

	if(!modsToEnable.empty())
	{
		try
		{
			manager->enableMods(modsToEnable);
		}
		catch (const std::exception & e)
		{
			// Mods are installed but the dep tree can't be satisfied (a required
			// dependency wasn't included in the install set). Mod files stay on
			// disk and disabled; canEnableMod blocks further enable attempts.
			// Surface still-missing deps via getModsToInstall — works even if the
			// dep isn't in the repository cache (it just doesn't recurse further).
			QStringList lines;
			for(const auto & modID : modsToEnable)
			{
				QStringList missing;
				for(const auto & dep : getModsToInstall(modID))
					if(dep != modID)
						missing.push_back(dep);
				if(!missing.isEmpty())
					lines.push_back(tr("%1 requires: %2").arg(modID, missing.join(", ")));
			}
			QString details = lines.isEmpty() ? QString::fromUtf8(e.what()) : lines.join("\n");
			EnhancedMessageBox::warning(this, tr("Failed to enable mod"), tr("One or more installed mods could not be enabled:\n\n%1").arg(details));
		}
	}

	QStringList disabledRootMods;
	for(const auto & mod : enabledRootModsBefore)
	{
		if(!modStateModel->isModExists(mod))
			disabledRootMods.push_back(mod);
		else if(!modStateModel->isModEnabled(mod))
			disabledRootMods.push_back(modStateModel->getMod(mod).getName());
	}

	if(!disabledRootMods.isEmpty())
		EnhancedMessageBox::warning(this, tr("Mods disabled"), tr("Following mods were disabled due to changes in installed mods:\n\n%1").arg(disabledRootMods.join("\n")));
}

void CModListView::installMaps(QStringList maps)
{
	const auto destDir = CLauncherDirs::mapsPath() + QChar{'/'};
	int successCount = 0;
	QStringList failedMaps;

	// Pre-scan maps to count total conflicts (used for Yes to All/No to All)
	int conflictCount = 0;
	for (const QString& map : maps)
	{
		if (map.endsWith(".zip", Qt::CaseInsensitive))
		{
			ZipArchive archive(qstringToPath(map));
			for (const auto& file : archive.listFiles())
			{
				QString name = QString::fromStdString(file);
				if (name.endsWith(".h3m", Qt::CaseInsensitive) || name.endsWith(".h3c", Qt::CaseInsensitive) ||
					name.endsWith(".vmap", Qt::CaseInsensitive) || name.endsWith(".vcmp", Qt::CaseInsensitive))
				{
					if (QFile::exists(destDir + name))
						conflictCount++;
				}
			}
		}
		else
		{
		    QString srcPath = Helper::getRealPath(map);
		    QString fileName = QFileInfo(srcPath).fileName();
		    QString destFile = destDir + fileName;
			if (QFile::exists(destFile))
				conflictCount++;
		}
	}

	bool applyToAll = false;
	bool overwriteAll = false;

	// Process each map file and archive
	for (const QString& map : maps)
	{
		if (map.endsWith(".zip", Qt::CaseInsensitive))
		{
			// ZIP archive
			ZipArchive archive(qstringToPath(map));
			for (const auto& file : archive.listFiles())
			{
				QString name = QString::fromStdString(file);
				if (!(name.endsWith(".h3m", Qt::CaseInsensitive) || name.endsWith(".h3c", Qt::CaseInsensitive) ||
					name.endsWith(".vmap", Qt::CaseInsensitive) || name.endsWith(".vcmp", Qt::CaseInsensitive)))
					continue;

				QString destFile = destDir + name;
				logGlobal->info("Importing map '%s' from ZIP '%s'", name.toStdString(), map.toStdString());

				if (QFile::exists(destFile))
				{
					if (!askOverwriteDialog(tr("Map exists"), tr("Map '%1' already exists. Do you want to overwrite it?").arg(name), conflictCount, applyToAll, overwriteAll))
					{
						logGlobal->info("Skipped map '%s'", name.toStdString());
						continue;
					}
					QFile::remove(destFile);
				}

				if (archive.extract(qstringToPath(destDir), file))
					successCount++;
				else
				{
					logGlobal->warn("Failed to extract map '%s'", name.toStdString());
					failedMaps.push_back(name);
				}
			}
		}
		else
		{
			// Single map file
			QString srcPath = Helper::getRealPath(map);
			QString fileName = QFileInfo(srcPath).fileName();
			QString destFile = destDir + fileName;

			logGlobal->info("Importing map '%s'", srcPath.toStdString());

			if (QFile::exists(destFile))
			{
				if (!askOverwriteDialog(tr("Map exists"), tr("Map '%1' already exists. Do you want to overwrite it?").arg(fileName), conflictCount, applyToAll, overwriteAll))
				{
					logGlobal->info("Skipped map '%s'", fileName.toStdString());
					continue;
				}
				QFile::remove(destFile);
			}

			if (Helper::performNativeCopy(map, destFile))
				successCount++;
			else
			{
				logGlobal->warn("Failed to copy map '%s'", fileName.toStdString());
				failedMaps.push_back(fileName);
			}
		}
	}

	if (!failedMaps.isEmpty())
	{
		QString message;
		if(successCount > 0)
			message = tr("%n map(s) successfully imported.\n\n", "", successCount);
		message += tr("Failed to import the following maps:\n%1").arg(failedMaps.join("\n"));
		EnhancedMessageBox::warning(this, tr("Import completed with errors"), message);
	}
	else if(successCount > 0)
		EnhancedMessageBox::acknowledge(this, tr("Import complete"), tr("%n map(s) successfully imported.", "", successCount));
}

void CModListView::on_refreshButton_clicked()
{
	loadRepositories();
}

void CModListView::on_abortButton_clicked()
{
	if(importOperation)
		return;

	delete dlManager;
	dlManager = nullptr;
	enqueuedModDownloads.clear();
	enqueuedDownloadFiles.clear();
	enqueuedDownloadDescriptions.clear();
	activeDownloadFile.clear();
	Helper::keepScreenOn(false);
	hideProgressBar();
}

void CModListView::modelReset()
{
	ui->allModsView->setCurrentIndex(filterModel->rowCount() > 0 ? filterModel->index(0, 0) : QModelIndex());
}

void CModListView::checkManagerErrors()
{
	QString errors = manager->getErrors().join('\n');
	if(errors.size() != 0)
	{
		QString title = tr("Operation failed");
		QString description = tr("Encountered errors:\n") + errors;
		EnhancedMessageBox::warning(this, title, description, QDialogButtonBox::Ok, QDialogButtonBox::Ok);
	}
}

void CModListView::on_tabWidget_currentChanged(int index)
{
	loadScreenshots();
}

void CModListView::loadScreenshots()
{
	if(ui->tabWidget->currentIndex() != 2)
		return;

	assert(ui->allModsView->currentIndex().isValid());

	if (!ui->allModsView->currentIndex().isValid())
		return;

	ui->screenshotsList->clear();
	QString modName = ui->allModsView->currentIndex().data(ModRoles::ModNameRole).toString();
	assert(modStateModel->isModExists(modName)); //should be filtered out by check above
	const auto localScreenshotsPath = QString{QLatin1String{"%1/%2/screenshots"}}.arg(CLauncherDirs::modsPath(), modName);

	for(QString url : modStateModel->getMod(modName).getScreenshots())
	{
		// URL must be encoded to something else to get rid of symbols illegal in file names
		const auto hashed = QCryptographicHash::hash(url.toUtf8(), QCryptographicHash::Md5);
		const auto fileName = QString{QLatin1String{"%1.png"}}.arg(QLatin1String{hashed.toHex()});
		const auto originalFileName = QUrl{url}.fileName(QUrl::FullyDecoded);

		const QStringList fullPaths = {
			QString{QLatin1String{"%1/%2"}}.arg(localScreenshotsPath, originalFileName),
			QString{QLatin1String{"%1/%2"}}.arg(localScreenshotsPath, fileName),
			QString{QLatin1String{"%1/%2"}}.arg(CLauncherDirs::downloadsPath(), fileName)
		};

		QPixmap pixmap;
		QString loadedPath;
		for(const auto & fullPath : fullPaths)
		{
			pixmap.load(fullPath);
			if(!pixmap.isNull())
			{
				loadedPath = fullPath;
				break;
			}
		}
		if(pixmap.isNull())
		{
			// image file not exists or corrupted - try to redownload
			downloadFile(fileName, url, tr("screenshots"));
		}
		else
		{
			// managed to load cached image
			QIcon icon(pixmap);
			auto * item = new QListWidgetItem(icon, QString(tr("Screenshot %1")).arg(ui->screenshotsList->count() + 1));
			item->setData(Qt::UserRole, loadedPath);
			ui->screenshotsList->addItem(item);
		}
	}
}

void CModListView::on_screenshotsList_clicked(const QModelIndex & index)
{
	if(index.isValid())
	{
		QStringList imagePaths;
		for(int i = 0; i < ui->screenshotsList->count(); ++i)
		{
			auto * item = ui->screenshotsList->item(i);
			const auto path = item->data(Qt::UserRole).toString();
			if(!path.isEmpty())
				imagePaths.push_back(path);
		}

		if(!imagePaths.empty())
			ImageViewer::showImages(imagePaths, index.row(), this);
	}
}

void CModListView::doInstallMod(const QString & modName)
{
	for(const auto & name : getModsToInstall(modName))
	{
		auto mod = modStateModel->getMod(name);
		if(mod.isAvailable())
			downloadMod(mod);
		else if(!modStateModel->isModEnabled(name))
			enableModByName(name);
	}
}

void CModListView::doUninstallMod(const QString & modName, bool silent)
{
	if(!modStateModel->isModExists(modName) || !modStateModel->getMod(modName).isInstalled())
		return;

	if(!silent)
	{
		const auto result = EnhancedMessageBox::warning(this, tr("Uninstall mod"), tr("Are you sure you want to uninstall %1?").arg(modStateModel->getMod(modName).getName()), QDialogButtonBox::Yes | QDialogButtonBox::No, QDialogButtonBox::No);
		if(result != QDialogButtonBox::Yes)
			return;
	}

	if(modStateModel->isModEnabled(modName))
		manager->disableMod(modName);
	manager->uninstallMod(modName);
	reload(modName);
}

bool CModListView::isModAvailable(const QString & modName)
{
	return modStateModel->isModExists(modName) && !modStateModel->isModInstalled(modName);
}

bool CModListView::isModEnabled(const QString & modName)
{
	return modStateModel->isModEnabled(modName);
}

bool CModListView::isModInstalled(const QString & modName)
{
	if(!modStateModel->isModExists(modName))
		return false;
	auto mod = modStateModel->getMod(modName);
	return mod.isInstalled();
}

QStringList CModListView::getInstalledChronicles()
{
	QStringList result;

	for(const auto & modName : modStateModel->getAllMods())
	{
		auto mod = modStateModel->getMod(modName);
		if (!mod.isInstalled())
			continue;

		if (mod.getTopParentID() != "chronicles")
			continue;

		result += modName;
	}

	return result;
}

bool CModListView::isInstalledHd()
{
	for(const auto & modName : modStateModel->getAllMods())
	{
		auto mod = modStateModel->getMod(modName);
		if (!mod.isInstalled())
			continue;

		if (mod.getID() == "hd-edition")
			return true;
	}

	return false;
}

QStringList CModListView::getUpdateableMods()
{
	QStringList result;

	for(const auto & modName : modStateModel->getAllMods())
	{
		auto mod = modStateModel->getMod(modName);
		if (!mod.isUpdateAvailable() || !manager->isModManageable(modName))
			continue;

		QStringList notInstalledDependencies = getModsToInstall(mod.getID());
		QStringList unavailableDependencies = findUnavailableMods(notInstalledDependencies);

		if (unavailableDependencies.empty())
			result.push_back(modName);
	}

	return result;
}

QString CModListView::getTranslationModName(const QString & language)
{
	for(const auto & modName : modStateModel->getAllMods())
	{
		auto mod = modStateModel->getMod(modName);

		if (!mod.isTranslation())
			continue;

		if (mod.getBaseLanguage() != language)
			continue;

		return modName;
	}

	return QString();
}

void CModListView::on_allModsView_doubleClicked(const QModelIndex &index)
{
	if(!index.isValid())
		return;

	auto modName = index.data(ModRoles::ModNameRole).toString();
	auto mod = modStateModel->getMod(modName);

	QStringList notInstalledDependencies = this->getModsToInstall(mod.getID());
	QStringList unavailableDependencies = this->findUnavailableMods(notInstalledDependencies);

	if(unavailableDependencies.empty() && mod.isAvailable() && !mod.isSubmod())
	{
		on_installButton_clicked();
		return;
	}

	if(unavailableDependencies.empty() && mod.isUpdateAvailable() && manager->isModManageable(modName) && index.column() == ModFields::STATUS_UPDATE)
	{
		on_updateButton_clicked();
		return;
	}

	if(index.column() == ModFields::NAME)
	{
		if(ui->allModsView->isExpanded(index))
			ui->allModsView->collapse(index);
		else
			ui->allModsView->expand(index);

		return;
	}

	if(notInstalledDependencies.empty() && !modStateModel->isModEnabled(modName))
	{
		on_enableButton_clicked();
		return;
	}

	if(modStateModel->isModEnabled(modName))
	{
		on_disableButton_clicked();
		return;
	}
}

void CModListView::createNewPreset(const QString & presetName)
{
	modStateModel->createNewPreset(presetName);
}

void CModListView::deletePreset(const QString & presetName)
{
	modStateModel->deletePreset(presetName);
}

void CModListView::activatePreset(const QString & presetName)
{
	modStateModel->activatePreset(presetName);
	modModel->reloadViewModel();
}

void CModListView::renamePreset(const QString & oldPresetName, const QString & newPresetName)
{
	modStateModel->renamePreset(oldPresetName, newPresetName);
}

QStringList CModListView::getAllPresets() const
{
	return modStateModel->getAllPresets();
}

QString CModListView::getActivePreset() const
{
	return modStateModel->getActivePreset();
}

JsonNode CModListView::exportCurrentPreset() const
{
	return modStateModel->exportCurrentPreset();
}

void CModListView::importPreset(const JsonNode & data)
{
	const auto & [presetName, modList] = modStateModel->importPreset(data);

	if (modList.empty())
	{
		modStateModel->activatePreset(presetName);
		modStateModel->reloadLocalState({});
	}
	else
	{
		activatingPreset = presetName;
		for (const auto & modID : modList)
		{
			if (modStateModel->isModExists(modID))
				doInstallMod(modID);
		}
	}
}
