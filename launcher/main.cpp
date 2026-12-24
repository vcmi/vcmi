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
# include <QAndroidJniEnvironment>
# include <QAndroidJniObject>
# include <QtAndroid>
# include "../lib/CAndroidVMHelper.h"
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
	{
		QAndroidJniEnvironment jniEnv;
		CAndroidVMHelper::initClassloader(static_cast<JNIEnv *>(jniEnv));
	}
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

	MainWindow mainWindow;
	mainWindow.show();

#ifdef VCMI_ANDROID
	// changing language causes window to increase size over the bounds, force it back to proper value
	// TODO: check in Qt 6 if the hack is still needed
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
	// file names can not contain new lines, so they separate the arguments
	auto jargs = QAndroidJniObject::fromString(args.join('\n'));
	QtAndroid::androidActivity().callMethod<void>("onLaunchGameBtnPressed", "(Ljava/lang/String;)V", jargs.object<jstring>());
#else
	startExecutable(pathToQString(VCMIDirs::get().clientPath()), args);
#endif
}

void startEditor(const QStringList & args, QWidget * parent)
{
#ifdef ENABLE_EDITOR
# ifdef VCMI_ANDROID
	QtAndroid::androidActivity().callMethod<void>("openMapEditor");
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
