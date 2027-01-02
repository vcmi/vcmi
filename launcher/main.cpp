/*
 * main.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "EnhancedMessageBox.h"
#include "main.h"
#include "mainwindow_moc.h"
#include "prepare.h"

#include "../lib/VCMIDirs.h"
#include "../vcmiqt/InputEventHelper.h"

#include <QApplication>
#include <QProxyStyle>

// Conan workaround https://github.com/conan-io/conan-center-index/issues/13332
#ifdef VCMI_IOS
# if __has_include("QIOSIntegrationPlugin.h")
#  include "QIOSIntegrationPlugin.h"
# endif
# ifdef ENABLE_EDITOR
#  include "../mapeditor/editorbridge.h"
# endif
int argcForClient;
char ** argvForClient;
#elif defined(VCMI_ANDROID)
# include "android/androidutils.h"
# ifdef ENABLE_EDITOR
#  include "../mapeditor/editorbridge.h"
# endif
#else
# include <QMessageBox>
# include <QProcess>
#endif // VCMI_IOS

// android must export main explicitly to make it visible in the shared library
#ifdef VCMI_ANDROID
# define MAIN_EXPORT ELF_VISIBILITY
#else
# define MAIN_EXPORT
#endif // VCMI_ANDROID

class LauncherStyle final : public QProxyStyle
{
public:
	LauncherStyle() : QProxyStyle("Fusion") {}

	using QProxyStyle::polish;

	void polish(QPalette & colors) override
	{
		QProxyStyle::polish(colors);
		const bool dark = colors.window().color().lightness() < colors.windowText().color().lightness();
		for(auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
		{
			colors.setColor(role, dark ? Qt::white : Qt::black);
			colors.setColor(QPalette::Disabled, role, dark ? 0xaaaaaa : 0x686868);
		}
		colors.setColor(QPalette::Window, dark ? 0x1e1e1e : 0xf3f3f3);
		colors.setColor(QPalette::Base, dark ? 0x2d2d2d : 0xffffff);
		colors.setColor(QPalette::Button, dark ? 0x3c3c3c : 0xfafafa);
		colors.setColor(QPalette::Mid, dark ? 0x505050 : 0xcccccc);
		colors.setColor(QPalette::Midlight, dark ? 0x565656 : 0xe5e5e5);
		colors.setColor(QPalette::Highlight, dark ? 0x4cc2ff : 0x0067c0);
		colors.setColor(QPalette::HighlightedText, dark ? Qt::black : Qt::white);
	}
};

int MAIN_EXPORT main(int argc, char * argv[])
{
	int result;
#ifdef VCMI_IOS
	{
#endif
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
	QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
	QApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
#endif
#ifdef VCMI_ANDROID
	// Initialize JNI classloader before QApplication - Qt's platform plugin
	// may trigger VCMIDirs::get() which needs CAndroidVMHelper
	android::initClassloader();
#endif
	QApplication app(argc, argv);
	installInputEventHelper(&app);

#if defined(Q_OS_MACOS) && QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
	// Qt 5 native macOS style fails to paint QProgressBar on macOS 26 (Tahoe).
	// Styling only progress bars makes Qt use its own painting, leaving the rest of the UI native.
	app.setStyleSheet(
		"QProgressBar { border: 1px solid palette(mid); border-radius: 4px; background-color: palette(base); text-align: center; color: palette(text); }"
		"QProgressBar::chunk { background-color: palette(highlight); border-radius: 3px; }");
#endif

	launcher::prepare();

#ifdef VCMI_ANDROID
	if (qgetenv("VCMI_LAUNCH_MAP_EDITOR") == "1")
	{
		openMapEditor();
		result = app.exec();
		// Qt event loop has ended but the Android Activity stays alive,
		// leaving a black screen. Terminate the editor process.
		exit(0);
		return result;
	}
#endif

	app.setStyle(new LauncherStyle);
	MainWindow mainWindow;
#ifdef VCMI_ANDROID
	// Qt 6 adds the display cutout to the window margins, which shifts the layout away from the camera
	mainWindow.setAttribute(Qt::WA_ContentsMarginsRespectsSafeArea, false);
#endif
	mainWindow.show();

#ifdef VCMI_ANDROID
	mainWindow.windowHandle()->setWindowState(Qt::WindowFullScreen);

	// force window back to proper size when it increases over the bounds
	// Qt 5: changing language
	// Qt 6: after passing the initial setup
	auto appWindow = app.focusWindow();
	auto resizeWindowToScreen = [appWindow]{
		appWindow->resize(appWindow->screen()->availableSize());
	};
	QObject::connect(appWindow, &QWindow::widthChanged, resizeWindowToScreen);
	QObject::connect(appWindow, &QWindow::heightChanged, resizeWindowToScreen);
#endif

	result = app.exec();
#ifdef VCMI_IOS
	}
	if (result == 0)
		launchGame(argcForClient, argvForClient);
#endif
	return result;
}

void startGame(const QStringList & args)
{
	logGlobal->warn("Starting game with the arguments: %s", args.join(" ").toStdString());

#ifdef VCMI_IOS
	static const char clientName[] = "vcmiclient";
	argcForClient = args.size() + 1; //first argument is omitted
	argvForClient = new char*[argcForClient];
	argvForClient[0] = new char[strlen(clientName)+1];
	strcpy(argvForClient[0], clientName);
	for(int i = 1; i < argcForClient; ++i)
	{
		std::string s = args.at(i - 1).toStdString();
		argvForClient[i] = new char[s.size() + 1];
		strcpy(argvForClient[i], s.c_str());
	}
	qApp->quit();
#elif defined(VCMI_ANDROID)
	QT_ACTIVITY.callMethod<void>("onLaunchGameBtnPressed");
#else
	startExecutable(pathToQString(VCMIDirs::get().clientPath()), args);
#endif
}

void startEditor(const QStringList & args, QWidget * parent)
{
#ifdef ENABLE_EDITOR
# ifdef VCMI_ANDROID
	QT_ACTIVITY.callMethod<void>("openMapEditor");
# elif defined(VCMI_IOS)
	openMapEditor(parent);
# else
	startExecutable(pathToQString(VCMIDirs::get().mapEditorPath()), args);
# endif
#endif
}

#ifndef VCMI_MOBILE
void startExecutable(QString name, const QStringList & args)
{
	QProcess process;
	auto showError = [&] {
		EnhancedMessageBox::critical(qApp->activeWindow(),
			QObject::tr("Error starting executable"),
			QObject::tr("Failed to start %1\nReason: %2").arg(name, process.errorString()));
	};

#if defined(VCMI_MAC) || defined(VCMI_WINDOWS)
	if(process.startDetached(name, args))
	{
		qApp->quit();
	}
	else
	{
		showError();
	}
#else // Linux
	// Start vcmiclient and vcmieditor with QProcess::start() instead of QProcess::startDetached()
	// since startDetached() results in a missing terminal prompt after quitting vcmiclient.
	// QProcess::start() causes the launcher window to freeze while the child process is running, so we hide it in
	// MainWindow::on_startGameButton_clicked() and MainWindow::on_startEditorButton_clicked()
	process.setProcessChannelMode(QProcess::ForwardedChannels);
	process.start(name, args);
	process.waitForFinished(-1);

	if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
		showError();
	}

	qApp->quit();
#endif
}
#endif
