/*
 * csettingsview_moc.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "csettingsview_moc.h"
#include "ui_csettingsview_moc.h"

#include "mainwindow_moc.h"
#include "configeditordialog_moc.h"

#include "../modManager/cmodlistview_moc.h"
#include "../EnhancedMessageBox.h"
#include "../updates/UpdateChecker.h"
#include "../helper.h"
#include "../scrollindicatorcontroller.h"
#include "../../vcmiqt/jsonutils.h"
#include "../languages.h"

#include <QDesktopServices>
#include <QFileInfo>
#include <QFontMetrics>
#ifdef VCMI_MOBILE
#include <QGestureEvent>
#endif
#include <QGuiApplication>
#include <QHash>
#include <QLabel>
#include <QMouseEvent>
#include <QProxyStyle>
#include <QResizeEvent>
#include <QShowEvent>
#include <QTextDocument>

#include "../../lib/CConfigHandler.h"

#if !defined(VCMI_MOBILE) || defined(VCMI_SDL3)
#ifdef VCMI_SDL3
#include <SDL3/SDL.h>
#else
#include <SDL2/SDL.h>
#endif
#endif

static QString resolutionToString(const QSize & resolution)
{
	return QString{"%1x%2"}.arg(resolution.width()).arg(resolution.height());
}

static void enableMod(const QString & name)
{
	auto * mainWindow = Helper::getMainWindow();

	assert(mainWindow);
	if (!mainWindow)
		return;

	auto * view = mainWindow->getModView();

	if (view->isModEnabled(name))
		return;

	if (view->isModAvailable(name))
	{
		mainWindow->switchToModsTab();
		view->doInstallMod(name);
	}
	else
	{
		view->enableModByName(name);
	}
}

static constexpr std::array cursorTypesList =
{
	"hardware",
	"software"
};

static constexpr std::array upscalingFilterTypes =
{
	"auto",
	"none",
	"xbrz2",
	"xbrz2rcas",
	"xbrz3",
	"xbrz3rcas",
	"xbrz4",
	"xbrz4rcas"
};

static constexpr std::array downscalingFilterTypes =
{
	"nearest",
	"linear",
	"best"
};

void CSettingsView::setDisplayList()
{
	// Rebuilding the list must not be interpreted as a user-selected display change.
	QSignalBlocker guard(ui->comboBoxDisplayIndex);
	QStringList list;

	for(const auto screen : QGuiApplication::screens())
		list << QString{"%1 - %2"}.arg(screen->name(), resolutionToString(screen->size()));

	ui->comboBoxDisplayIndex->clear();
	ui->comboBoxDisplayIndex->addItems(list);
	ui->labelDisplayIndex->setVisible(list.count() > 1);
	ui->comboBoxDisplayIndex->setVisible(list.count() > 1);

	if(list.isEmpty())
		return;

	int displayIndex = settings["video"]["displayIndex"].Integer();
	if(displayIndex < 0 || displayIndex >= list.count())
	{
		displayIndex = 0;
		Settings node = settings.write["video"]["displayIndex"];
		node->Integer() = displayIndex;
	}

	ui->comboBoxDisplayIndex->setCurrentIndex(displayIndex);
	fillValidResolutionsForScreen(displayIndex);
	fillValidScalingRange();
}

void CSettingsView::setCheckbuttonState(QToolButton * button, bool checked)
{
	button->setChecked(checked);
	updateCheckbuttonText(button);
}

void CSettingsView::updateCheckbuttonText(QToolButton * button)
{
	if (button->isChecked())
		button->setText(tr("On"));
	else
		button->setText(tr("Off"));
}

void CSettingsView::fillValidCombatAILibraries(QComboBox * comboBox, QString activeAI)
{
	comboBox->blockSignals(true);
	comboBox->clear();

#ifdef ENABLE_STUPID_AI
	comboBox->addItem(tr("StupidAI (deprecated)"), "StupidAI");
#endif

#ifdef ENABLE_BATTLE_AI
	comboBox->addItem(tr("BattleAI (default, recommended)"), "BattleAI");
#endif

#ifdef ENABLE_MMAI
	comboBox->addItem(tr("MMAI"), "MMAI");
#endif

	fillValidAnyAILibraries(comboBox, activeAI);
	comboBox->blockSignals(false);
}

void CSettingsView::fillValidAdventureAILibraries(QComboBox * comboBox, QString activeAI)
{
	comboBox->blockSignals(true);
	comboBox->clear();

#ifdef ENABLE_NULLKILLER2_AI
	comboBox->addItem(tr("Nullkiller2 (default, recommended)"), "Nullkiller2");
#endif

	fillValidAnyAILibraries(comboBox, activeAI);
	comboBox->blockSignals(false);
}

void CSettingsView::fillValidAnyAILibraries(QComboBox * comboBox, QString activeAI)
{
	if (comboBox->count() == 0)
		comboBox->addItem(tr("EmptyAI - no valid AI libraries found!"), "EmptyAI");

	int indexToSelect = comboBox->findData(activeAI);

	if (indexToSelect == -1)
		comboBox->setCurrentIndex(0);
	else
		comboBox->setCurrentIndex(indexToSelect);
}

void CSettingsView::fillValidAILibraries()
{
	const auto & aiSettings = settings["ai"];

	fillValidAdventureAILibraries(ui->comboBoxAlliedPlayerAI,QString::fromStdString(aiSettings["adventureAlliedAI"].String()));
	fillValidAdventureAILibraries(ui->comboBoxEnemyPlayerAI, QString::fromStdString(aiSettings["adventureEnemyAI"].String()));
	fillValidCombatAILibraries(ui->comboBoxEnemyAI, QString::fromStdString(aiSettings["combatEnemyAI"].String()));
	fillValidCombatAILibraries(ui->comboBoxFriendlyAI, QString::fromStdString(aiSettings["combatAlliedAI"].String()));
	fillValidCombatAILibraries(ui->comboBoxNeutralAI, QString::fromStdString(aiSettings["combatNeutralAI"].String()));
}

static void loadSliderValue(QSlider * slider, int value)
{
	const QSignalBlocker blocker(slider);
	slider->setValue(value);
}

#ifdef VCMI_MOBILE
/// Makes a touch on the slider track behave like the native slider of the platform
class MobileSliderStyle final : public QProxyStyle
{
public:
	int styleHint(StyleHint hint, const QStyleOption * option, const QWidget * widget, QStyleHintReturn * returnData) const override
	{
#ifdef VCMI_ANDROID
		// Android sliders jump to the touched position; QScroller holds the press back until it is clear the touch is not a swipe
		if(hint == SH_Slider_AbsoluteSetButtons)
			return Qt::LeftButton;
#else
		// iOS sliders move only by dragging their thumb, touching the track does nothing
		if(hint == SH_Slider_AbsoluteSetButtons || hint == SH_Slider_PageSetButtons)
			return Qt::NoButton;
#endif
		return QProxyStyle::styleHint(hint, option, widget, returnData);
	}
};
#endif

void CSettingsView::loadSettings()
{
	ui->groupBoxUpdates->setVisible(UpdateChecker::isEnabled());

#ifdef VCMI_MOBILE
	ui->labelCursorType->setText(tr("Show cursor"));
	ui->comboBoxDisplayMode->hide();
	ui->labelDisplayMode->hide();

	if(!persistentStorage["gui"]["tutorialCompleted0"].Bool() && !persistentStorage["gui"]["tutorialCompleted1"].Bool())
	{
		ui->labelResetTutorialTouchscreen->hide();
		ui->pushButtonResetTutorialTouchscreen->hide();		
	}
#else
	ui->widgetReservedAreaLabel->hide();
	ui->sliderReservedArea->hide();
	ui->labelRelativeCursorMode->hide();
	ui->buttonRelativeCursorMode->hide();
	ui->sliderRelativeCursorSpeed->hide();
	ui->widgetRelativeCursorSpeedLabel->hide();
	ui->buttonHapticFeedback->hide();
	ui->labelHapticFeedback->hide();
	ui->labelResetTutorialTouchscreen->hide();
	ui->pushButtonResetTutorialTouchscreen->hide();
	EDisplayMode displayMode = getDisplayMode();
	int displayModeIndex = 0;
	if(displayMode == EDisplayMode::FULLSCREEN)
		displayModeIndex = 1;
	else if(displayMode == EDisplayMode::FULLSCREEN_EXCLUSIVE)
		displayModeIndex = 2;
	ui->comboBoxDisplayMode->setCurrentIndex(displayModeIndex);
#endif
#ifndef VCMI_ANDROID
	ui->buttonHandleBackRightMouseButton->hide();
	ui->labelHandleBackRightMouseButton->hide();
#endif
	ui->groupBoxInputKeyboard->setVisible(Helper::hasPhysicalKeyboardSettings());
#ifndef VCMI_IOS
	ui->labelIgnoreMuteSwitch->hide();
	ui->buttonIgnoreMuteSwitch->hide();
#endif

#ifndef ENABLE_DISCORD
	ui->labelDiscordRichPresence->hide();
	ui->buttonEnableDiscordRichPresence->hide();
#endif

	fillValidScalingRange();
	fillValidAILibraries();

	ui->buttonScalingAuto->setChecked(settings["video"]["resolution"]["scaling"].Integer() == 0);
	if (settings["video"]["resolution"]["scaling"].Integer() == 0)
		ui->spinBoxInterfaceScaling->setValue(100);
	else
		ui->spinBoxInterfaceScaling->setValue(settings["video"]["resolution"]["scaling"].Float());

	ui->spinBoxFramerateLimit->setValue(settings["video"]["targetfps"].Float());
	ui->spinBoxFramerateLimit->setDisabled(settings["video"]["vsync"].Bool());
	loadSliderValue(ui->sliderReservedArea, std::round(settings["video"]["reservedWidth"].Float() * 100));

	ui->spinBoxNetworkPort->setValue(settings["server"]["localPort"].Integer());

	ui->lineEditRepositoryDefault->setText(QString::fromStdString(settings["launcher"]["defaultRepositoryURL"].String()));
	ui->lineEditRepositoryExtra->setText(QString::fromStdString(settings["launcher"]["extraRepositoryURL"].String()));
	ui->lineEditHttpProxy->setText(QString::fromStdString(settings["launcher"]["httpProxy"].String()));

	ui->lineEditRepositoryDefault->setEnabled(settings["launcher"]["defaultRepositoryEnabled"].Bool());
	ui->lineEditRepositoryExtra->setEnabled(settings["launcher"]["extraRepositoryEnabled"].Bool());

	ui->spinBoxAutoSaveLimit->setValue(settings["general"]["autosaveCountLimit"].Integer());

	Languages::fillLanguages(ui->comboBoxLanguage, false);
	fillValidRenderers();

	std::string upscalingFilter = settings["video"]["upscalingFilter"].String();
	int upscalingFilterIndex = vstd::find_pos(upscalingFilterTypes, upscalingFilter);
	ui->comboBoxUpscalingFilter->setCurrentIndex(upscalingFilterIndex);

	ui->spinBoxUpscalingFilterSharpness->setValue(settings["video"]["upscalingFilterSharpness"].Float());
	ui->spinBoxUpscalingFilterSharpness->setEnabled(upscalingFilter.find("rcas") != std::string::npos);

	std::string downscalingFilter = settings["video"]["downscalingFilter"].String();
	int downscalingFilterIndex = vstd::find_pos(downscalingFilterTypes, downscalingFilter);
	ui->comboBoxDownscalingFilter->setCurrentIndex(downscalingFilterIndex);

	loadSliderValue(ui->sliderMusicVolume, settings["general"]["music"].Integer());
	loadSliderValue(ui->sliderSoundVolume, settings["general"]["sound"].Integer());
	loadSliderValue(ui->sliderRelativeCursorSpeed, settings["general"]["relativePointerSpeedMultiplier"].Integer());
	loadSliderValue(ui->sliderLongTouchDuration, settings["general"]["longTouchTimeMilliseconds"].Integer());
	loadSliderValue(ui->slideToleranceDistanceMouse, settings["input"]["mouseToleranceDistance"].Integer());
	ui->buttonHandleBackRightMouseButton->setChecked(settings["input"]["handleBackRightMouseButton"].Bool());
	loadSliderValue(ui->sliderToleranceDistanceTouch, settings["input"]["touchToleranceDistance"].Integer());
	loadSliderValue(ui->sliderToleranceDistanceController, settings["input"]["shortcutToleranceDistance"].Integer());
	loadSliderValue(ui->sliderControllerSticksSensitivity, settings["input"]["controllerAxisSpeed"].Integer());
	loadSliderValue(ui->sliderControllerSticksAcceleration, qRound(settings["input"]["controllerAxisScale"].Float() * 100));
	ui->lineEditGameLobbyHost->setText(QString::fromStdString(settings["lobby"]["hostname"].String()));
	ui->spinBoxNetworkPortLobby->setValue(settings["lobby"]["port"].Integer());
	ui->buttonVSync->setChecked(settings["video"]["vsync"].Bool());

	if (settings["video"]["fontsType"].String() == "auto")
		ui->buttonFontAuto->setChecked(true);
	else if (settings["video"]["fontsType"].String() == "original")
		ui->buttonFontOriginal->setChecked(true);
	else
		ui->buttonFontScalable->setChecked(true);

	if (settings["mods"]["validation"].String() == "off")
		ui->buttonValidationOff->setChecked(true);
	else if (settings["mods"]["validation"].String() == "basic")
		ui->buttonValidationBasic->setChecked(true);
	else
		ui->buttonValidationFull->setChecked(true);

	loadToggleButtonSettings();
}

void CSettingsView::loadToggleButtonSettings()
{
	setCheckbuttonState(ui->buttonShowIntro, settings["video"]["showIntro"].Bool());
	setCheckbuttonState(ui->buttonAllowPortrait, settings["video"]["allowPortrait"].Bool());
	setCheckbuttonState(ui->buttonCheckRepositoriesOnStartup, settings["launcher"]["autoCheckRepositories"].Bool());
	setCheckbuttonState(ui->buttonUpdateOnStartup, settings["launcher"]["updateOnStartup"].Bool());
	setCheckbuttonState(ui->buttonFullModExtraction, settings["launcher"]["fullModExtraction"].Bool());

	setCheckbuttonState(ui->buttonRepositoryDefault, settings["launcher"]["defaultRepositoryEnabled"].Bool());
	setCheckbuttonState(ui->buttonRepositoryExtra, settings["launcher"]["extraRepositoryEnabled"].Bool());

	setCheckbuttonState(ui->buttonIgnoreSslErrors, settings["launcher"]["ignoreSslErrors"].Bool());
	const bool autosaveEnabled = settings["general"]["saveFrequency"].Integer() > 0;
	setCheckbuttonState(ui->buttonAutoSave, autosaveEnabled);
	ui->spinBoxAutoSaveLimit->setEnabled(autosaveEnabled);

	setCheckbuttonState(ui->buttonRelativeCursorMode, settings["general"]["userRelativePointer"].Bool());
	setCheckbuttonState(ui->buttonHapticFeedback, settings["general"]["hapticFeedback"].Bool());

	setCheckbuttonState(ui->buttonHandleBackRightMouseButton, settings["input"]["handleBackRightMouseButton"].Bool());

	setCheckbuttonState(ui->buttonIgnoreMuteSwitch, settings["general"]["ignoreMuteSwitch"].Bool());

	setCheckbuttonState(ui->buttonEnableDiscordRichPresence, settings["general"]["enableDiscordRichPresence"].Bool());

	setCheckbuttonState(ui->buttonSaveBeforeVisit, settings["general"]["saveBeforeVisit"].Bool());

	std::string cursorType = settings["video"]["cursor"].String();
	int cursorTypeIndex = vstd::find_pos(cursorTypesList, cursorType);
	setCheckbuttonState(ui->buttonCursorType, cursorTypeIndex);
	ui->sliderScalingCursor->setDisabled(cursorType == "software"); // Not supported
	ui->labelScalingCursor->setDisabled(cursorType == "software"); // Not supported

	const int fontScalingPercentage = qRound(settings["video"]["fontScalingFactor"].Float() * 100);
	loadSliderValue(ui->sliderScalingFont, fontScalingPercentage / 5);

	const int cursorScalingPercentage = qRound(settings["video"]["cursorScalingFactor"].Float() * 100);
	loadSliderValue(ui->sliderScalingCursor, cursorScalingPercentage / 5);

	updateSliderLabels();
}

void CSettingsView::fillValidResolutions()
{
	fillValidResolutionsForScreen(std::max(0, ui->comboBoxDisplayIndex->currentIndex()));
}

QSize CSettingsView::getPreferredRenderingResolution()
{
#ifndef VCMI_MOBILE
	EDisplayMode displayMode = getDisplayMode();

	if (displayMode != EDisplayMode::FULLSCREEN)
	{
		int resX = settings["video"]["resolution"]["width"].Integer();
		int resY = settings["video"]["resolution"]["height"].Integer();
		return QSize(resX, resY);
	}
#endif

	const auto screens = QGuiApplication::screens();
	int displayIndex = settings["video"]["displayIndex"].Integer();

	if(displayIndex >= 0 && displayIndex < screens.size())
		return screens[displayIndex]->geometry().size() * screens[displayIndex]->devicePixelRatio();

	return QApplication::primaryScreen()->geometry().size() * QApplication::primaryScreen()->devicePixelRatio();
}

void CSettingsView::fillValidScalingRange()
{
	//FIXME: this code is copy of ScreenHandler::getSupportedScalingRange

	// H3 resolution, any resolution smaller than that is not correctly supported
	static const QSize minResolution = {800, 600};
	// arbitrary limit on *downscaling*. Allow some downscaling, if requested by user. Should be generally limited to 100+ for all but few devices
	static const double minimalScaling = 50;

	QSize renderResolution = getPreferredRenderingResolution();
	double maximalScalingWidth = 100.0 * renderResolution.width() / minResolution.width();
	double maximalScalingHeight = 100.0 * renderResolution.height() / minResolution.height();
	double maximalScaling = std::min(maximalScalingWidth, maximalScalingHeight);

	ui->spinBoxInterfaceScaling->setRange(minimalScaling, maximalScaling);
}

#if !defined(VCMI_MOBILE) || defined(VCMI_SDL3)

static QStringList getAvailableRenderingDrivers()
{
	// SDL3 lists the compiled-in render drivers without an initialized video subsystem,
	// which matters on mobile where the launcher shares its process with the client
#ifndef VCMI_SDL3
	SDL_InitSubSystem(SDL_INIT_VIDEO);
#endif
	QStringList result;

	int driversCount = SDL_GetNumRenderDrivers();

	for(int it = 0; it < driversCount; it++)
	{
#ifdef VCMI_SDL3
		const char * driver = SDL_GetRenderDriver(it);

		// "vulkan" is not stable enough to use, and "gpu" holds on to every rendering operation
		// queued into a render target until a present, which the map cache fills thousands of
		// at a time - https://github.com/libsdl-org/SDL/issues/15799
		const bool usable = driver != nullptr
			&& QLatin1String(driver) != QLatin1String("vulkan")
			&& QLatin1String(driver) != QLatin1String("gpu");

		if (usable)
			result += QString::fromLatin1(driver);
#else
		SDL_RendererInfo info;
		if (SDL_GetRenderDriverInfo(it, &info) == 0)
			result += QString::fromLatin1(info.name);
#endif
	}

#ifndef VCMI_SDL3
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
#endif
	return result;
}

void CSettingsView::fillValidRenderers()
{
	QSignalBlocker guard(ui->comboBoxRendererType); // avoid saving wrong renderer after adding first item from the list

	ui->comboBoxRendererType->clear();

	auto driversList = getAvailableRenderingDrivers();
	ui->comboBoxRendererType->addItem(tr("Automatic"), QString());
	for(const auto & driver : driversList)
		ui->comboBoxRendererType->addItem(driver, driver);

	std::string rendererName = settings["video"]["driver"].String();

	int index = ui->comboBoxRendererType->findData(QString::fromStdString(rendererName));
	ui->comboBoxRendererType->setCurrentIndex(index);
}
#else
void CSettingsView::fillValidRenderers()
{
	// SDL2 renderer selection is untested on mobile platforms
	ui->comboBoxRendererType->hide();
	ui->labelRendererType->hide();
}
#endif

#ifndef VCMI_MOBILE

static QVector<QSize> findAvailableResolutions(int displayIndex)
{
	// Ugly workaround since we don't actually need SDL in Launcher
	// However Qt at the moment provides no way to query list of available resolutions
	QVector<QSize> result;
	SDL_InitSubSystem(SDL_INIT_VIDEO);

#ifdef VCMI_SDL3
	// SDL3 identifies displays by opaque ID's while our settings store a plain index
	int displaysCount = 0;
	SDL_DisplayID * displays = SDL_GetDisplays(&displaysCount);
	SDL_DisplayID displayID = (displays && displayIndex >= 0 && displayIndex < displaysCount) ? displays[displayIndex] : SDL_GetPrimaryDisplay();
	SDL_free(displays);

	int modesCount = 0;
	SDL_DisplayMode ** modes = SDL_GetFullscreenDisplayModes(displayID, &modesCount);

	for (int i = 0; modes && i < modesCount; ++i)
		result.push_back(QSize(modes[i]->w, modes[i]->h));

	SDL_free(modes);
#else
	int modesCount = SDL_GetNumDisplayModes(displayIndex);

	for (int i = 0; i < modesCount; ++i)
	{
		SDL_DisplayMode mode;
		if (SDL_GetDisplayMode(displayIndex, i, &mode) != 0)
			continue;

		QSize resolution(mode.w, mode.h);

		result.push_back(resolution);
	}
#endif

	std::ranges::sort(result, [](const auto & left, const auto & right)
	{
		return left.height() * left.width() < right.height() * right.width();
	});

	result.erase(std::ranges::unique(result).end(), result.end());

	SDL_QuitSubSystem(SDL_INIT_VIDEO);

	return result;
}

void CSettingsView::fillValidResolutionsForScreen(int screenIndex)
{
	QSignalBlocker guard(ui->comboBoxResolution); // avoid saving wrong resolution after adding first item from the list

	ui->comboBoxResolution->clear();

	EDisplayMode displayMode = getDisplayMode();

	int resX = settings["video"]["resolution"]["width"].Integer();
	int resY = settings["video"]["resolution"]["height"].Integer();
	QSize currentRes(resX, resY);

	if (displayMode != EDisplayMode::FULLSCREEN)
	{
		QVector<QSize> resolutions = findAvailableResolutions(screenIndex);

		// Windowed mode allows custom resolutions, but only while they still fit on
		// the selected display. This prevents stale 4K TV resolutions from keeping
		// oversized scaling ranges after switching to a smaller monitor.
		const auto screens = QGuiApplication::screens();
		QSize desktopResolution;
		if(screenIndex >= 0 && screenIndex < screens.size())
			desktopResolution = screens[screenIndex]->availableGeometry().size() * screens[screenIndex]->devicePixelRatio();

		bool currentWindowedResolutionFits = displayMode == EDisplayMode::WINDOWED && desktopResolution.isValid() && currentRes.width() <= desktopResolution.width() && currentRes.height() <= desktopResolution.height();

		if(currentWindowedResolutionFits && !resolutions.contains(currentRes))
			resolutions.append(currentRes);

		for(const auto & entry : resolutions)
			ui->comboBoxResolution->addItem(resolutionToString(entry));
	}
	else
	{
		ui->comboBoxResolution->addItem(resolutionToString(getPreferredRenderingResolution()));
	}
	ui->comboBoxResolution->setEnabled(ui->comboBoxResolution->count() > 1);

	int resIndex = ui->comboBoxResolution->findText(resolutionToString({resX, resY}));
	ui->comboBoxResolution->setCurrentIndex(resIndex);

	// if selected resolution no longer exists, force update value to the largest (last) resolution
	if(resIndex == -1 && ui->comboBoxResolution->count() > 0)
	{
		ui->comboBoxResolution->setCurrentIndex(ui->comboBoxResolution->count() - 1);

		// Fullscreen uses desktop resolution only for display purposes.
		// Persist fallback resolution only for modes where this setting is selectable.
		if(displayMode != EDisplayMode::FULLSCREEN)
		{
			QStringList selectedResolution = ui->comboBoxResolution->currentText().split("x");

			Settings node = settings.write["video"]["resolution"];
			node["width"].Integer() = selectedResolution[0].toInt();
			node["height"].Integer() = selectedResolution[1].toInt();
		}
	}
}
#else
void CSettingsView::fillValidResolutionsForScreen(int screenIndex)
{
	// resolutions are not selectable on mobile platforms
	ui->comboBoxResolution->hide();
	ui->labelResolution->hide();
}
#endif

CSettingsView::CSettingsView(QWidget * parent)
	: QWidget(parent)
	, ui(new Ui::CSettingsView)
{
	ui->setupUi(this);

	setupComboBoxes();
	setupSliders();
	loadSettings();
	setupCategoryNavigation();
	setupLabelToolTipPopups();
}

CSettingsView::~CSettingsView()
{
	delete ui;
}

void CSettingsView::setupComboBoxes()
{
	for(auto * comboBox : findChildren<QComboBox *>())
	{
		comboBox->setMaxVisibleItems(8);
		comboBox->setFocusPolicy(Qt::StrongFocus);
		comboBox->installEventFilter(this);
		comboBox->view()->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
		Helper::enableScrollBySwiping(comboBox->view()->viewport());
	}
}

void CSettingsView::setupSliders()
{
#ifdef VCMI_MOBILE
	auto * sliderStyle = new MobileSliderStyle;
	sliderStyle->setParent(this);
	for(auto * slider : findChildren<QSlider *>())
	{
		slider->setMinimumHeight(36);
		slider->setStyle(sliderStyle);
	}
#endif
}

void CSettingsView::updateSliderLabels()
{
	ui->labelReservedAreaValue->setText(tr("%1%").arg(ui->sliderReservedArea->value()));
	ui->labelMusicVolumeValue->setText(tr("%1%").arg(ui->sliderMusicVolume->value()));
	ui->labelSoundVolumeValue->setText(tr("%1%").arg(ui->sliderSoundVolume->value()));
	ui->labelToleranceDistanceMouseValue->setText(tr("%1 px").arg(ui->slideToleranceDistanceMouse->value()));
	ui->labelRelativeCursorSpeedValue->setText(tr("%1%").arg(ui->sliderRelativeCursorSpeed->value()));
	ui->labelLongTouchDurationValue->setText(tr("%1 ms").arg(ui->sliderLongTouchDuration->value()));
	ui->labelToleranceDistanceTouchValue->setText(tr("%1 px").arg(ui->sliderToleranceDistanceTouch->value()));
	ui->labelControllerSticksSensitivityValue->setText(QString::number(ui->sliderControllerSticksSensitivity->value()));
	ui->labelControllerSticksAccelerationValue->setText(tr("%1x").arg(ui->sliderControllerSticksAcceleration->value() / 100.0, 0, 'f', 2));
	ui->labelToleranceDistanceControllerValue->setText(tr("%1 px").arg(ui->sliderToleranceDistanceController->value()));
	ui->labelScalingFontValue->setText(tr("%1%").arg(qRound(settings["video"]["fontScalingFactor"].Float() * 100)));
	ui->labelScalingCursorValue->setText(tr("%1%").arg(qRound(settings["video"]["cursorScalingFactor"].Float() * 100)));
}

void CSettingsView::setupLabelToolTipPopups()
{
	helpLabelTitles.clear();
	helpLabelPreviews.clear();
	helpLabelOwners.clear();
	helpSubtitleLabels =
	{
		{ui->labelReservedArea, ui->labelReservedAreaDescription},
		{ui->labelMusicVolume, ui->labelMusicVolumeDescription},
		{ui->labelSoundVolume, ui->labelSoundVolumeDescription},
		{ui->labelToleranceDistanceMouse, ui->labelToleranceDistanceMouseDescription},
		{ui->labelRelativeCursorSpeed, ui->labelRelativeCursorSpeedDescription},
		{ui->labelLongTouchDuration, ui->labelLongTouchDurationDescription},
		{ui->labelToleranceDistanceTouch, ui->labelToleranceDistanceTouchDescription},
		{ui->labelControllerSticksSensitivity, ui->labelControllerSticksSensitivityDescription},
		{ui->labelControllerSticksAcceleration, ui->labelControllerSticksAccelerationDescription},
		{ui->labelToleranceDistanceController, ui->labelToleranceDistanceControllerDescription},
		{ui->labelScalingFont, ui->labelScalingFontDescription},
		{ui->labelScalingCursor, ui->labelScalingCursorDescription}
	};

	const QHash<QLabel *, QList<QWidget *>> toolTipSources =
	{
		{ui->labelFramerateLimit, {ui->buttonVSync, ui->spinBoxFramerateLimit}},
		{ui->labelUpscalingFilter, {ui->comboBoxUpscalingFilter, ui->spinBoxUpscalingFilterSharpness}},
		{ui->labelInterfaceScaling, {ui->buttonScalingAuto, ui->spinBoxInterfaceScaling}},
		{ui->labelFonts, {ui->buttonFontAuto, ui->buttonFontScalable, ui->buttonFontOriginal}},
		{ui->labelRepositoryDefault, {ui->buttonRepositoryDefault, ui->lineEditRepositoryDefault}},
		{ui->labelRepositoryExtra, {ui->buttonRepositoryExtra, ui->lineEditRepositoryExtra}},
		{ui->labelModsValidation, {ui->buttonValidationOff, ui->buttonValidationBasic, ui->buttonValidationFull}}
	};

	for(auto * label : findChildren<QLabel *>())
	{
		QList<QWidget *> sources = toolTipSources.value(label);
		if(sources.isEmpty() && label->buddy())
			sources.push_back(label->buddy());

		QStringList toolTips;
		for(auto * source : sources)
		{
			if(!source->toolTip().isEmpty() && !toolTips.contains(source->toolTip()))
				toolTips.push_back(source->toolTip());
		}
		if(toolTips.isEmpty())
			continue;

		const QString helpText = toolTips.join(QStringLiteral("\n\n"));
		QTextDocument previewDocument;
		if(Qt::mightBeRichText(helpText))
			previewDocument.setHtml(helpText);
		else
			previewDocument.setPlainText(helpText);
		helpLabelTitles[label] = label->text();
		helpLabelPreviews[label] = previewDocument.toPlainText().simplified();
		helpLabelOwners[label] = label;
		label->setToolTip(helpText);
#ifdef VCMI_MOBILE
		label->grabGesture(Qt::TapAndHoldGesture);
#endif
		label->installEventFilter(this);
		if(auto * subtitle = helpSubtitleLabels.value(label, nullptr))
		{
			helpLabelTitles[subtitle] = helpLabelTitles.value(label);
			helpLabelPreviews[subtitle] = helpLabelPreviews.value(label);
			helpLabelOwners[subtitle] = label;
			subtitle->setToolTip(helpText);
#ifdef VCMI_MOBILE
			subtitle->grabGesture(Qt::TapAndHoldGesture);
#endif
			subtitle->installEventFilter(this);
		}
		updateHelpLabelPreview(label);
	}
}

void CSettingsView::updateSettingsColumnWidths()
{
	static constexpr int minimumLabelColumnWidth = 240;
	static constexpr int maximumControlAreaWidth = 360;
	const QList<QList<QGridLayout *>> layoutsByPage =
	{
		{ui->gridLayoutgroupBoxLanguage, ui->gridLayoutgroupBoxStartup, ui->gridLayoutgroupBoxSavedGames},
		{ui->gridLayoutScreen, ui->gridLayoutgroupBoxRendering, ui->gridLayoutgroupBoxInterface},
		{ui->gridLayoutgroupBoxSound},
		{
			ui->gridLayoutInputMouse,
			ui->gridLayoutInputTouchscreen,
			ui->gridLayoutInputKeyboard,
			ui->gridLayoutInputController
		},
		{ui->gridLayoutgroupBoxAdventureMapAI, ui->gridLayoutgroupBoxBattleAI},
		{
			ui->gridLayoutgroupBoxConnection,
			ui->gridLayoutModRepositories,
			ui->gridLayoutUpdates
		},
		{
			ui->gridLayoutgroupBoxModHandling,
			ui->gridLayoutgroupBoxToolsAndIntegrations
		}
	};

	const int pageIndex = ui->settingsStackedWidget->currentIndex();
	if(pageIndex < 0 || pageIndex >= layoutsByPage.size())
		return;

	if(auto * pageLayout = ui->settingsStackedWidget->currentWidget()->layout())
		pageLayout->activate();

	const auto & layouts = layoutsByPage.at(pageIndex);
	int widestLayout = 0;

	for(auto * layout : layouts)
	{
		layout->activate();
		const QMargins margins = layout->contentsMargins();
		const int parentWidth = layout->parentWidget() ? layout->parentWidget()->contentsRect().width() : 0;
		widestLayout = qMax(widestLayout, parentWidth - margins.left() - margins.right());
	}

	if(widestLayout <= 0)
		return;

	const int labelColumnWidth = qMax(minimumLabelColumnWidth, widestLayout - maximumControlAreaWidth);
	for(auto * layout : layouts)
	{
		layout->setColumnMinimumWidth(0, labelColumnWidth);
		for(int itemIndex = 0; itemIndex < layout->count(); ++itemIndex)
		{
			int row = 0;
			int column = 0;
			int rowSpan = 0;
			int columnSpan = 0;
			layout->getItemPosition(itemIndex, &row, &column, &rowSpan, &columnSpan);
			if(column == 0 && columnSpan == 1 && layout->itemAt(itemIndex)->widget())
				layout->itemAt(itemIndex)->widget()->setFixedWidth(labelColumnWidth);
		}
	}
}

void CSettingsView::updateHelpLabelPreview(QLabel * label)
{
	label = helpLabelOwners.value(label, label);
	const QString title = helpLabelTitles.value(label);
	const QString preview = helpLabelPreviews.value(label);
	if(title.isEmpty() || preview.isEmpty())
		return;

	QFont previewFont = label->font();
	QString fontSize;
	if(previewFont.pointSizeF() > 0)
	{
		previewFont.setPointSizeF(qMax(1.0, previewFont.pointSizeF() * 0.85));
		fontSize = QStringLiteral("%1pt").arg(previewFont.pointSizeF());
	}
	else
	{
		previewFont.setPixelSize(qMax(1, qRound(previewFont.pixelSize() * 0.85)));
		fontSize = QStringLiteral("%1px").arg(previewFont.pixelSize());
	}

	auto * subtitle = helpSubtitleLabels.value(label, nullptr);
	const int availableWidth = qMax(0, subtitle ? subtitle->contentsRect().width() : label->contentsRect().width());
	const QString elidedPreview = QFontMetrics(previewFont).elidedText(preview, Qt::ElideRight, availableWidth);
	QColor subtitleColor = label->palette().color(QPalette::WindowText);
	subtitleColor.setAlphaF(0.72);
	const QString subtitleColorCss = QStringLiteral("rgba(%1,%2,%3,%4)").arg(subtitleColor.red()).arg(subtitleColor.green()).arg(subtitleColor.blue()).arg(subtitleColor.alphaF(), 0, 'f', 2);
	if(subtitle)
	{
		QPalette palette = subtitle->palette();
		palette.setColor(QPalette::WindowText, subtitleColor);
		subtitle->setPalette(palette);
		subtitle->setFont(previewFont);
		subtitle->setText(elidedPreview);
		return;
	}

	label->setText(QStringLiteral("%1<br><span style=\"font-size:%2; color:%3\">%4</span>").arg(title.toHtmlEscaped(), fontSize, subtitleColorCss, elidedPreview.toHtmlEscaped()));
	label->setTextFormat(Qt::RichText);
	label->setWordWrap(false);
	label->setMinimumHeight(QFontMetrics(label->font()).height() + QFontMetrics(previewFont).height());
}

void CSettingsView::showLabelHelp(QLabel * label)
{
	label = helpLabelOwners.value(label, label);
	EnhancedMessageBox::show(this, helpLabelTitles.value(label, label->text()), label->toolTip(), EnhancedMessageBox::IconType::Help);
}

bool CSettingsView::handleLabelHelpGesture(QLabel * label, QGestureEvent * event)
{
#ifdef VCMI_MOBILE
	auto * gesture = event->gesture(Qt::TapAndHoldGesture);
	if(gesture && gesture->state() == Qt::GestureFinished)
	{
		showLabelHelp(label);
		event->accept(gesture);
		return true;
	}
#else
	Q_UNUSED(label);
	Q_UNUSED(event);
#endif
	return false;
}

bool CSettingsView::handleLabelHelpClick(QLabel * label, const QMouseEvent * event)
{
	if(event->button() == Qt::LeftButton
#ifdef VCMI_MOBILE
		&& event->source() == Qt::MouseEventNotSynthesized
#endif
	)
	{
		showLabelHelp(label);
		return true;
	}
	return false;
}

bool CSettingsView::handleHelpLabelResize(QLabel * label, const QEvent * event)
{
	if(event->type() == QEvent::Resize)
		updateHelpLabelPreview(label);
	return false;
}

bool CSettingsView::eventFilter(QObject * watched, QEvent * event)
{
	auto * currentPage = ui->settingsStackedWidget->currentWidget();
	auto * currentScrollArea = currentPage ? currentPage->findChild<QScrollArea *>() : nullptr;
	if(currentScrollArea && watched == currentScrollArea->widget()
		&& (event->type() == QEvent::Show || event->type() == QEvent::Resize))
	{
		updateSettingsColumnWidths();
	}

	// Scrolling the page over a combo box must not change its value, and every language step may open a dialog
	if(auto * comboBox = qobject_cast<QComboBox *>(watched); comboBox && event->type() == QEvent::Wheel
		&& (!comboBox->hasFocus() || comboBox == ui->comboBoxLanguage))
	{
		event->ignore();
		return true;
	}

	if(auto * label = qobject_cast<QLabel *>(watched))
	{
		if(event->type() == QEvent::Gesture)
			if(auto * gestureEvent = dynamic_cast<QGestureEvent *>(event); gestureEvent && handleLabelHelpGesture(label, gestureEvent))
				return true;

		if(event->type() == QEvent::MouseButtonRelease)
			if(auto * mouseEvent = dynamic_cast<QMouseEvent *>(event); mouseEvent && handleLabelHelpClick(label, mouseEvent))
				return true;

		handleHelpLabelResize(label, event);
	}

	return QWidget::eventFilter(watched, event);
}

void CSettingsView::setupCategoryNavigation()
{
	Helper::enableScrollBySwiping(ui->scrollAreaSettingsCategories);
	Helper::fitNavigationButtons(ui->scrollAreaSettingsCategories);
	ScrollIndicatorController::install(ui->scrollAreaSettingsCategories);

	for(int index = 0; index < ui->settingsStackedWidget->count(); ++index)
	{
		auto * scrollArea = ui->settingsStackedWidget->widget(index)->findChild<QScrollArea *>();
		if(scrollArea)
		{
			Helper::enableScrollBySwiping(scrollArea);
			scrollArea->widget()->installEventFilter(this);
		}
	}

	connect(ui->buttonGroupSettingsCategories, QOverload<QAbstractButton *>::of(&QButtonGroup::buttonClicked), this, [this](QAbstractButton * button)
	{
		ui->settingsStackedWidget->setCurrentIndex(button->property("pageIndex").toInt());
	});
}

void CSettingsView::on_comboBoxResolution_currentTextChanged(const QString & arg1)
{
	QStringList list = arg1.split("x");

	Settings node = settings.write["video"]["resolution"];
	node["width"].Integer() = list[0].toInt();
	node["height"].Integer() = list[1].toInt();

	fillValidResolutions();
	fillValidScalingRange();
}

void CSettingsView::on_comboBoxDisplayMode_currentIndexChanged(int index)
{
	EDisplayMode displayMode = EDisplayMode::WINDOWED;
	if(index == 1)
		displayMode = EDisplayMode::FULLSCREEN;
	else if(index == 2)
		displayMode = EDisplayMode::FULLSCREEN_EXCLUSIVE;
	setDisplayMode(displayMode);

	fillValidResolutions();
	fillValidScalingRange();
}

void CSettingsView::on_buttonCheckRepositoriesOnStartup_toggled(bool value)
{
	Settings node = settings.write["launcher"]["autoCheckRepositories"];
	node->Bool() = value;
	updateCheckbuttonText(ui->buttonCheckRepositoriesOnStartup);
}

void CSettingsView::on_buttonUpdateOnStartup_toggled(bool value)
{
	Settings node = settings.write["launcher"]["updateOnStartup"];
	node->Bool() = value;
	updateCheckbuttonText(ui->buttonUpdateOnStartup);
}

void CSettingsView::on_buttonFullModExtraction_toggled(bool value)
{
	Settings node = settings.write["launcher"]["fullModExtraction"];
	node->Bool() = value;
	updateCheckbuttonText(ui->buttonFullModExtraction);
}

void CSettingsView::on_comboBoxDisplayIndex_currentIndexChanged(int index)
{
	Settings node = settings.write["video"];
	node["displayIndex"].Integer() = index;

	fillValidResolutionsForScreen(index);
	fillValidScalingRange();

	if(auto * mainWindow = Helper::getMainWindow())
		mainWindow->moveToScreen(index);
}

void CSettingsView::on_comboBoxFriendlyAI_currentIndexChanged(int index)
{
	QString aiName = ui->comboBoxFriendlyAI->itemData(index).toString();
	Settings node = settings.write["ai"]["combatAlliedAI"];
	node->String() = aiName.toUtf8().data();

	if (node->String() == "MMAI")
		enableMod("mmai");
}

void CSettingsView::on_comboBoxNeutralAI_currentIndexChanged(int index)
{
	QString aiName = ui->comboBoxNeutralAI->itemData(index).toString();
	Settings node = settings.write["ai"]["combatNeutralAI"];
	node->String() = aiName.toUtf8().data();

	if (node->String() == "MMAI")
		enableMod("mmai");
}

void CSettingsView::on_comboBoxEnemyAI_currentIndexChanged(int index)
{
	QString aiName = ui->comboBoxEnemyAI->itemData(index).toString();
	Settings node = settings.write["ai"]["combatEnemyAI"];
	node->String() = aiName.toUtf8().data();

	if (node->String() == "MMAI")
		enableMod("mmai");
}

void CSettingsView::on_comboBoxEnemyPlayerAI_currentIndexChanged(int index)
{
	QString aiName = ui->comboBoxEnemyPlayerAI->itemData(index).toString();
	Settings node = settings.write["ai"]["adventureEnemyAI"];
	node->String() = aiName.toUtf8().data();
}

void CSettingsView::on_comboBoxAlliedPlayerAI_currentIndexChanged(int index)
{
	QString aiName = ui->comboBoxAlliedPlayerAI->itemData(index).toString();
	Settings node = settings.write["ai"]["adventureAlliedAI"];
	node->String() = aiName.toUtf8().data();
}

void CSettingsView::on_spinBoxNetworkPort_valueChanged(int arg1)
{
	Settings node = settings.write["server"]["localPort"];
	node->Integer() = arg1;
}

void CSettingsView::on_buttonSaveBeforeVisit_toggled(bool value)
{
	Settings node = settings.write["general"]["saveBeforeVisit"];
	node->Bool() = value;
	updateCheckbuttonText(ui->buttonSaveBeforeVisit);
}

void CSettingsView::on_buttonShowIntro_toggled(bool value)
{
	Settings node = settings.write["video"]["showIntro"];
	node->Bool() = value;
	updateCheckbuttonText(ui->buttonShowIntro);
}

void CSettingsView::on_buttonAllowPortrait_toggled(bool value)
{
	Settings node = settings.write["video"]["allowPortrait"];
	node->Bool() = value;
	updateCheckbuttonText(ui->buttonAllowPortrait);
}

void CSettingsView::on_buttonAutoSave_toggled(bool value)
{
	Settings node = settings.write["general"]["saveFrequency"];
	node->Integer() = value ? 1 : 0;
	updateCheckbuttonText(ui->buttonAutoSave);
	ui->spinBoxAutoSaveLimit->setEnabled(value);
}

void CSettingsView::on_comboBoxLanguage_activated(int index)
{
	QString selectedLanguage = ui->comboBoxLanguage->itemData(index).toString();
	QString currentLanguage = QString::fromStdString(settings["general"]["language"].String());

	if(selectedLanguage.isEmpty() || selectedLanguage == currentLanguage)
		return;

	auto * mainWindow = Helper::getMainWindow();
	assert(mainWindow);

	QString dataLanguage = Languages::getHeroesDataLanguage();
	auto * modView = mainWindow->getModView();
	QString translationMod = modView->getTranslationModName(selectedLanguage);
	QString languageName = ui->comboBoxLanguage->itemText(index);
	bool translationRequired = selectedLanguage != dataLanguage;
	bool installTranslation = false;

	if(translationMod.isEmpty())
	{
		if(translationRequired)
			EnhancedMessageBox::showModal(this, tr("Translation unavailable"), tr(
				"<p>A game translation for <b>%1</b> is not available.</p>"
				"<p>The launcher language will be changed, but the game may remain untranslated or only partially translated.</p>"
			).arg(languageName.toHtmlEscaped()), EnhancedMessageBox::IconType::Warning);
	}
	else if(!modView->isModEnabled(translationMod))
	{
		if(modView->isModAvailable(translationMod))
		{
			QString prompt;
			if(translationRequired)
				prompt = tr(
					"<p>A translation mod is available for <b>%1</b>.</p>"
					"<p><b>Installing it is recommended</b> to translate the game as completely as possible.</p>"
					"<p>You can continue without it, but the game may remain untranslated or only partially translated.</p>"
					"<p><br>Download and install it now?</p>"
				).arg(languageName.toHtmlEscaped());
			else
				prompt = tr(
					"<p>An optional translation package is available for <b>%1</b>.</p>"
					"<p>It includes text corrections, expanded translations and other language improvements not present in the original game data.</p>"
					"<p>You can continue without it.</p>"
					"<p><br>Download and install it now?</p>"
				).arg(languageName.toHtmlEscaped());

			auto answer = EnhancedMessageBox::showModal(this, tr("Install translation"), prompt, EnhancedMessageBox::IconType::Help, QDialogButtonBox::Yes | QDialogButtonBox::No, QDialogButtonBox::Yes);

			if(answer == QDialogButtonBox::Yes)
				installTranslation = true;
			else
				translationMod.clear();
		}
		else if(!modView->isModInstalled(translationMod))
		{
			if(translationRequired)
				EnhancedMessageBox::showModal(this, tr("Translation unavailable"), tr(
					"<p>The translation mod for <b>%1</b> is not available.</p>"
					"<p>The launcher language will be changed, but the game may remain untranslated or only partially translated.</p>"
				).arg(languageName.toHtmlEscaped()), EnhancedMessageBox::IconType::Warning);
			translationMod.clear();
		}
	}

	Settings preferredLanguage = settings.write["general"]["language"];
	preferredLanguage->String() = selectedLanguage.toStdString();

	// A broken translation mod must not prevent changing the launcher language
	if(!installTranslation && !translationMod.isEmpty())
	{
		try
		{
			modView->enableModByName(translationMod);
			modView->checkManagerErrors();
		}
		catch(const std::runtime_error & e)
		{
			logGlobal->warn("Could not activate translation mod '%s': %s", translationMod.toStdString(), e.what());
			EnhancedMessageBox::showModal(this, tr("Translation not activated"), tr("The translation mod could not be activated:\n\n%1").arg(QString::fromUtf8(e.what())), EnhancedMessageBox::IconType::Warning);
		}
	}

	if(installTranslation)
	{
		mainWindow->switchToModsTab();
		modView->doInstallMod(translationMod);
	}

	mainWindow->updateTranslation();
}

void CSettingsView::changeEvent(QEvent *event)
{
	if(event->type() == QEvent::LanguageChange)
	{
		ui->retranslateUi(this);
		Helper::fitNavigationButtons(ui->scrollAreaSettingsCategories);
#ifdef VCMI_MOBILE
		ui->labelCursorType->setText(tr("Show cursor"));
#endif
		setupLabelToolTipPopups();
		Languages::fillLanguages(ui->comboBoxLanguage, false);
		loadToggleButtonSettings();
		updateSliderLabels();
	}
	QWidget::changeEvent(event);
}

void CSettingsView::on_buttonCursorType_toggled(bool value)
{
	Settings node = settings.write["video"]["cursor"];
	node->String() = cursorTypesList[value ? 1 : 0];
	updateCheckbuttonText(ui->buttonCursorType);
	ui->sliderScalingCursor->setDisabled(value == 1); // Not supported
	ui->labelScalingCursor->setDisabled(value == 1); // Not supported
}

void CSettingsView::on_pushButtonResetTutorialTouchscreen_clicked()
{
	Settings node0 = persistentStorage.write["gui"]["tutorialCompleted0"];
	node0->Bool() = false;
	Settings node1 = persistentStorage.write["gui"]["tutorialCompleted1"];
	node1->Bool() = false;

	ui->labelResetTutorialTouchscreen->hide();
	ui->pushButtonResetTutorialTouchscreen->hide();
}

void CSettingsView::on_buttonPhysicalKeyboardSettings_clicked()
{
	Helper::openPhysicalKeyboardSettings();
}

void CSettingsView::on_buttonRepositoryDefault_toggled(bool value)
{
	Settings node = settings.write["launcher"]["defaultRepositoryEnabled"];
	node->Bool() = value;
	ui->lineEditRepositoryDefault->setEnabled(value);
	updateCheckbuttonText(ui->buttonRepositoryDefault);
}

void CSettingsView::on_buttonRepositoryExtra_toggled(bool value)
{
	Settings node = settings.write["launcher"]["extraRepositoryEnabled"];
	node->Bool() = value;
	ui->lineEditRepositoryExtra->setEnabled(value);
	updateCheckbuttonText(ui->buttonRepositoryExtra);
}

void CSettingsView::on_lineEditRepositoryExtra_textEdited(const QString &arg1)
{
	Settings node = settings.write["launcher"]["extraRepositoryURL"];
	node->String() = arg1.toStdString();
}

void CSettingsView::on_lineEditHttpProxy_textEdited(const QString &arg1)
{
	Settings node = settings.write["launcher"]["httpProxy"];
	node->String() = arg1.trimmed().toStdString();
}

void CSettingsView::on_buttonHttpProxyHelp_clicked()
{
	QDesktopServices::openUrl(QUrl("https://curl.se/libcurl/c/CURLOPT_PROXY.html"));
}

void CSettingsView::on_spinBoxInterfaceScaling_valueChanged(int arg1)
{
	Settings node = settings.write["video"]["resolution"]["scaling"];
	node->Float() = ui->buttonScalingAuto->isChecked() ? 0 : arg1;
}

void CSettingsView::on_refreshRepositoriesButton_clicked()
{
	auto * mainWindow = Helper::getMainWindow();

	assert(mainWindow);
	if (!mainWindow)
		return;

	mainWindow->getModView()->loadRepositories();
}

void CSettingsView::on_buttonConfigEditor_clicked()
{
	ConfigEditorDialog::showConfigEditorDialog();
}

void CSettingsView::on_spinBoxFramerateLimit_valueChanged(int arg1)
{
	Settings node = settings.write["video"]["targetfps"];
	node->Float() = arg1;
}

void CSettingsView::on_buttonVSync_toggled(bool value)
{
	Settings node = settings.write["video"]["vsync"];
	node->Bool() = value;
	ui->spinBoxFramerateLimit->setDisabled(settings["video"]["vsync"].Bool());
}

void CSettingsView::on_spinBoxAutoSaveLimit_valueChanged(int arg1)
{
	Settings node = settings.write["general"]["autosaveCountLimit"];
	node->Integer() = arg1;
}

void CSettingsView::on_sliderReservedArea_valueChanged(int arg1)
{
	Settings node = settings.write["video"]["reservedWidth"];
	node->Float() = float(arg1) / 100; // percentage -> ratio
	updateSliderLabels();
}

void CSettingsView::on_comboBoxRendererType_currentTextChanged(const QString &)
{
	Settings node = settings.write["video"]["driver"];
	node->String() = ui->comboBoxRendererType->currentData().toString().toStdString();
}

void CSettingsView::on_buttonIgnoreSslErrors_clicked(bool checked)
{
	Settings node = settings.write["launcher"]["ignoreSslErrors"];
	node->Bool() = checked;
	updateCheckbuttonText(ui->buttonIgnoreSslErrors);
}

void CSettingsView::on_comboBoxUpscalingFilter_currentIndexChanged(int index)
{
	Settings node = settings.write["video"]["upscalingFilter"];
	node->String() = upscalingFilterTypes[index];

	ui->spinBoxUpscalingFilterSharpness->setEnabled(std::string(upscalingFilterTypes[index]).find("rcas") != std::string::npos);
}

void CSettingsView::on_spinBoxUpscalingFilterSharpness_valueChanged(double value)
{
	Settings node = settings.write["video"]["upscalingFilterSharpness"];
	node->Float() = value;
}

void CSettingsView::on_comboBoxDownscalingFilter_currentIndexChanged(int index)
{
	Settings node = settings.write["video"]["downscalingFilter"];
	node->String() = downscalingFilterTypes[index];
}

void CSettingsView::on_sliderMusicVolume_valueChanged(int value)
{
	Settings node = settings.write["general"]["music"];
	node->Integer() = value;
	updateSliderLabels();
}

void CSettingsView::on_sliderSoundVolume_valueChanged(int value)
{
	Settings node = settings.write["general"]["sound"];
	node->Integer() = value;
	updateSliderLabels();
}

void CSettingsView::on_buttonRelativeCursorMode_toggled(bool value)
{
	Settings node = settings.write["general"]["userRelativePointer"];
	node->Bool() = value;
	updateCheckbuttonText(ui->buttonRelativeCursorMode);
}

void CSettingsView::on_sliderRelativeCursorSpeed_valueChanged(int value)
{
	Settings node = settings.write["general"]["relativePointerSpeedMultiplier"];
	node->Float() = value / 100.0;
	updateSliderLabels();
}

void CSettingsView::on_buttonHapticFeedback_toggled(bool value)
{
	Settings node = settings.write["general"]["hapticFeedback"];
	node->Bool() = value;
	updateCheckbuttonText(ui->buttonHapticFeedback);
}

void CSettingsView::on_sliderLongTouchDuration_valueChanged(int value)
{
	Settings node = settings.write["general"]["longTouchTimeMilliseconds"];
	node->Integer() = value;
	updateSliderLabels();
}

void CSettingsView::on_slideToleranceDistanceMouse_valueChanged(int value)
{
	Settings node = settings.write["input"]["mouseToleranceDistance"];
	node->Integer() = value;
	updateSliderLabels();
}

void CSettingsView::on_sliderToleranceDistanceTouch_valueChanged(int value)
{
	Settings node = settings.write["input"]["touchToleranceDistance"];
	node->Integer() = value;
	updateSliderLabels();
}

void CSettingsView::on_sliderToleranceDistanceController_valueChanged(int value)
{
	Settings node = settings.write["input"]["shortcutToleranceDistance"];
	node->Integer() = value;
	updateSliderLabels();
}

void CSettingsView::on_lineEditGameLobbyHost_textChanged(const QString & arg1)
{
	Settings node = settings.write["lobby"]["hostname"];
	node->String() = arg1.toStdString();
}

void CSettingsView::on_spinBoxNetworkPortLobby_valueChanged(int arg1)
{
	Settings node = settings.write["lobby"]["port"];
	node->Integer() = arg1;
}

void CSettingsView::on_sliderControllerSticksAcceleration_valueChanged(int value)
{
	Settings node = settings.write["input"]["controllerAxisScale"];
	node->Float() = value / 100.0;
	updateSliderLabels();
}

void CSettingsView::on_sliderControllerSticksSensitivity_valueChanged(int value)
{
	Settings node = settings.write["input"]["controllerAxisSpeed"];
	node->Integer() = value;
	updateSliderLabels();
}

void CSettingsView::on_sliderScalingFont_valueChanged(int value)
{
	int actualValuePercentage = value * 5;
	Settings node = settings.write["video"]["fontScalingFactor"];
	node->Float() = actualValuePercentage / 100.0;
	updateSliderLabels();
}

void CSettingsView::on_buttonFontAuto_clicked(bool checked)
{
	Settings node = settings.write["video"]["fontsType"];
	node->String() = "auto";
}

void CSettingsView::on_buttonFontScalable_clicked(bool checked)
{
	Settings node = settings.write["video"]["fontsType"];
	node->String() = "scalable";
}

void CSettingsView::on_buttonFontOriginal_clicked(bool checked)
{
	Settings node = settings.write["video"]["fontsType"];
	node->String() = "original";
}

void CSettingsView::on_buttonValidationOff_clicked(bool checked)
{
	Settings node = settings.write["mods"]["validation"];
	node->String() = "off";
}

void CSettingsView::on_buttonValidationBasic_clicked(bool checked)
{
	Settings node = settings.write["mods"]["validation"];
	node->String() = "basic";
}

void CSettingsView::on_buttonValidationFull_clicked(bool checked)
{
	Settings node = settings.write["mods"]["validation"];
	node->String() = "full";
}

void CSettingsView::on_sliderScalingCursor_valueChanged(int value)
{
	int actualValuePercentage = value * 5;
	Settings node = settings.write["video"]["cursorScalingFactor"];
	node->Float() = actualValuePercentage / 100.0;
	updateSliderLabels();
}

void CSettingsView::on_buttonScalingAuto_toggled(bool checked)
{
	if (checked)
	{
		ui->spinBoxInterfaceScaling->setEnabled(false);
	}
	else
	{
		ui->spinBoxInterfaceScaling->setEnabled(true);
		ui->spinBoxInterfaceScaling->setValue(100);
	}
	
	Settings node = settings.write["video"]["resolution"]["scaling"];
	node->Integer() = checked ? 0 : 100;
}

void CSettingsView::on_buttonHandleBackRightMouseButton_toggled(bool checked)
{
	Settings node = settings.write["input"]["handleBackRightMouseButton"];
	node->Bool() = checked;
	updateCheckbuttonText(ui->buttonHandleBackRightMouseButton);
}

void CSettingsView::on_buttonIgnoreMuteSwitch_toggled(bool checked)
{
	Settings node = settings.write["general"]["ignoreMuteSwitch"];
	node->Bool() = checked;
	updateCheckbuttonText(ui->buttonIgnoreMuteSwitch);
}

void CSettingsView::on_buttonEnableDiscordRichPresence_toggled(bool checked)
{
	Settings node = settings.write["general"]["enableDiscordRichPresence"];
	node->Bool() = checked;
	updateCheckbuttonText(ui->buttonEnableDiscordRichPresence);
}
