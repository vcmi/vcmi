/*
 * EntryPoint.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

// EntryPoint.cpp : Defines the entry point for the console application.

#include "StdInc.h"
#include "../Global.h"
#include <vstd/DateUtils.h>

#include "../client/ClientCommandManager.h"
#include "../client/CMT.h"
#include "../client/ClientLibraries.h"
#include "../client/CPlayerInterface.h"
#include "../client/CServerHandler.h"
#include "../client/GameEngine.h"
#include "../client/GameInstance.h"
#include "../client/gui/WindowHandler.h"
#include "../client/mainmenu/CMainMenu.h"
#include "render/Graphics.h"
#include "../client/windows/CMessage.h"

#include "../lib/AsyncRunner.h"
#include "../lib/CConsoleHandler.h"
#include "../lib/CConfigHandler.h"
#include "../lib/CThreadHelper.h"
#include "../lib/ExceptionsCommon.h"
#include "../lib/filesystem/Filesystem.h"
#include "../lib/logging/CBasicLogConfigurator.h"
#include "../lib/texts/TextOperations.h"
#include "../lib/modding/CModHandler.h"
#include "../lib/modding/ModManager.h"
#include "../lib/texts/CGeneralTextHandler.h"
#include "../lib/GameLibrary.h"
#include "../lib/ScopeGuard.h"
#include "../lib/VCMIDirs.h"

#include <boost/program_options.hpp>
#include <vstd/StringUtils.h>

#ifdef VCMI_WINDOWS
#include <windows.h>
#include <shellapi.h>
#endif

#ifdef VCMI_SDL3
// SDL_main.h is header-only in SDL3 and emits the platform entry point here.
// When VCMI supplies its own wmain() below, SDL must not generate one.
#if defined(VCMI_WINDOWS) && !defined(__GNUC__) && defined(VCMI_WITH_DEBUG_CONSOLE)
#define SDL_MAIN_HANDLED
#endif
// iOS enters through client_main() in ios/main.m instead, so only the declaration of
// SDL_main() is wanted here - the generated entry point would collide with it
#ifdef VCMI_IOS
#define SDL_MAIN_NOIMPL
#endif
#include <SDL3/SDL_main.h>
#include <SDL3/SDL.h>
#else
#include <SDL_main.h>
#include <SDL.h>
#endif

#ifdef VCMI_ANDROID
#include "../lib/CAndroidVMHelper.h"
#ifdef VCMI_SDL3
#include <SDL3/SDL_system.h>
#else
#include <SDL_system.h>
#endif
#endif

// SDL3 requires the main macro to redirect main to SDL_main.
#if defined(__MINGW32__) && !defined(VCMI_SDL3)
#undef main
#endif

namespace po = boost::program_options;
namespace po_style = boost::program_options::command_line_style;

static std::optional<std::string> criticalInitializationError;

static void init(GameLibrary & library)
{
	try
	{
		CStopWatch tmh;
		library.initializeLibrary();
		logGlobal->info("Initializing VCMI_Lib: %d ms", tmh.getDiff());
	}
	catch (const DataLoadingException & e)
	{
		criticalInitializationError = e.what();
		return;
	}

	// Debug code to load all maps on start
	//ClientCommandManager commandController;
	//commandController.processCommand("translate maps", false);
}

#ifdef VCMI_WINDOWS
/// Arguments after program name, in UTF-8. Narrow argv uses ANSI codepage, which can not hold every map name
static std::vector<std::string> getCommandLineArguments()
{
	int count = 0;
	LPWSTR * arguments = CommandLineToArgvW(GetCommandLineW(), &count);
	std::vector<std::string> result;
	for(int i = 1; i < count; ++i)
		result.push_back(TextOperations::filesystemPathToUtf8(arguments[i]));
	LocalFree(arguments);
	return result;
}
#endif

static void prog_version()
{
	printf("%s\n", GameConstants::VCMI_VERSION);
	std::cout << VCMIDirs::get().genHelpString();
}

static void prog_help(const po::options_description &opts)
{
	auto time = std::time(nullptr);
	std::tm tm = vstd::safeLocalTime(time);
	printf("%s - A Heroes of Might and Magic 3 clone\n", GameConstants::VCMI_PROJECT_NAME_VERSIONED);
	printf("Copyright (C) 2007-%d VCMI dev team - see AUTHORS file\n", tm.tm_year + 1900);
	printf("This is free software; see the source for copying conditions. There is NO\n");
	printf("warranty; not even for MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.\n");
	printf("\n");
	std::cout << opts;
}

#if defined(VCMI_WINDOWS) && !defined(__GNUC__) && defined(VCMI_WITH_DEBUG_CONSOLE)
int wmain(int argc, wchar_t* argv[])
#elif defined(VCMI_MOBILE)
int SDL_main(int argc, char *argv[])
#else
int main(int argc, char * argv[])
#endif
{
#ifdef SDL_MAIN_HANDLED
	// entry point is provided by VCMI, so SDL has to be told that it already ran
	SDL_SetMainReady();
#endif

#ifdef VCMI_ANDROID
#ifdef VCMI_SDL3
	CAndroidVMHelper::initClassloader(SDL_GetAndroidJNIEnv());
#else
	CAndroidVMHelper::initClassloader(SDL_AndroidGetJNIEnv());
#endif
	// boost will crash without this
	setenv("LANG", "C", 1);
#endif

#if !defined(VCMI_MOBILE)
	// Correct working dir executable folder (not bundle folder) so we can use executable relative paths
	boost::filesystem::current_path(boost::filesystem::system_complete(argv[0]).parent_path());
#endif
	std::cout << "Starting... " << std::endl;
	po::options_description opts("Allowed options");
	po::variables_map vm;

	opts.add_options()
		("help,h", "display help and exit")
		("version,v", "display version information and exit")
		("testmap", po::value<std::string>(), "")
		("testsave", po::value<std::string>(), "")
		("resume", po::value<std::string>(), "load given saved game, skipping main menu and lobby")
		("logLocation", po::value<std::string>(), "new location for log files")
		("spectate,s", "enable spectator interface for AI-only games, implies --onlyAI")
		("spectate-ignore-hero", "wont follow heroes on adventure map")
		("spectate-hero-speed", po::value<int>(), "hero movement speed on adventure map")
		("spectate-battle-speed", po::value<int>(), "battle animation speed for spectator")
		("spectate-skip-battle", "skip battles in spectator view")
		("spectate-skip-battle-result", "skip battle result window")
		("onlyAI", "allow one to run without human player, all players will be default AI")
		("headless", "runs without GUI, implies --onlyAI")
		("ai", po::value<std::vector<std::string>>(), "AI to be used for the player, can be specified several times for the consecutive players")
		("oneGoodAI", "puts one default AI and the rest will be EmptyAI")
		("autoSkip", "automatically skip turns in GUI")
		("disable-video", "disable video player")
		("nointro,i", "skips intro movies")
		("donotstartserver,d","do not attempt to start server and just connect to it instead server")
		("serverport", po::value<si64>(), "override port specified in config file")
		("savefrequency", po::value<si64>(), "limit auto save creation to each N days");

	if(argc > 1)
	{
		try
		{
#ifdef VCMI_WINDOWS
			po::store(po::command_line_parser(getCommandLineArguments()).options(opts).style(po_style::unix_style|po_style::case_insensitive).run(), vm);
#else
			po::store(po::parse_command_line(argc, argv, opts, po_style::unix_style|po_style::case_insensitive), vm);
#endif
		}
		catch(boost::program_options::error &e)
		{
			std::cerr << "Failure during parsing command-line options:\n" << e.what() << std::endl;
		}
	}

	po::notify(vm);
	if(vm.count("help"))
	{
		prog_help(opts);
#ifdef VCMI_IOS
		exit(0);
#else
		return 0;
#endif
	}
	if(vm.count("version"))
	{
		prog_version();
#ifdef VCMI_IOS
		exit(0);
#else
		return 0;
#endif
	}

	// Init old logging system and new (temporary) logging system
	CStopWatch total;
	CStopWatch pomtime;
	std::cout.flags(std::ios::unitbuf);

	setThreadNameLoggingOnly("MainGUI");
	boost::filesystem::path logPath = VCMIDirs::get().userLogsPath() / "VCMI_Client_log.txt";
	if(vm.count("logLocation"))
		logPath = TextOperations::Utf8TofilesystemPath(vm["logLocation"].as<std::string>()) / "VCMI_Client_log.txt";

#ifndef VCMI_IOS

	auto callbackFunction = [](std::string buffer, bool calledFromIngameConsole)
	{
		ClientCommandManager commandController;
		commandController.processCommand(buffer, calledFromIngameConsole);
	};

	CConsoleHandler console(callbackFunction);
	console.start();

	CBasicLogConfigurator logConfigurator(logPath, &console);
#else
	CBasicLogConfigurator logConfigurator(logPath, nullptr);
#endif

	logConfigurator.configureDefault();
	logGlobal->info("Starting client of '%s'", GameConstants::VCMI_PROJECT_NAME_VERSIONED);
	logGlobal->info("Creating console and configuring logger: %d ms", pomtime.getDiff());
	logGlobal->info("The log file will be saved to %s", TextOperations::filesystemPathToUtf8(logPath));
#ifdef VCMI_SDL3
	logGlobal->info("Media backend: SDL3");
#else
	logGlobal->warn("Media backend: SDL2 - deprecated, slower and does not support all features");
#endif

	// Init filesystem and settings
	auto library = std::make_unique<GameLibrary>();
	std::unique_ptr<ModManager> mods;
	try
	{
		initializeBaseFilesystem(false);
		mods = std::make_unique<ModManager>();
		library->initializeFilesystem(mods->createSnapshot());
	}
	catch (const DataLoadingException & e)
	{
		handleFatalError(e.what(), true);
	}

	Settings session = settings.write["session"];
	auto setSettingBool = [&](const std::string & key, const std::string & arg) {
		Settings s = settings.write(vstd::split(key, "/"));
		if(vm.count(arg))
			s->Bool() = true;
		else if(s->isNull())
			s->Bool() = false;
	};
	auto setSettingInteger = [&](const std::string & key, const std::string & arg, si64 defaultValue) {
		Settings s = settings.write(vstd::split(key, "/"));
		if(vm.count(arg))
			s->Integer() = vm[arg].as<si64>();
		else if(s->isNull())
			s->Integer() = defaultValue;
	};

	setSettingBool("session/onlyai", "onlyAI");
	setSettingBool("session/disableVideo", "disable-video");
	if(vm.count("headless"))
	{
		session["headless"].Bool() = true;
		session["onlyai"].Bool() = true;
	}
	else if(vm.count("spectate"))
	{
		session["spectate"].Bool() = true;
		session["onlyai"].Bool() = true; // spectator interface can not coexist with interface of a local human player
		session["spectate-ignore-hero"].Bool() = vm.count("spectate-ignore-hero");
		session["spectate-skip-battle"].Bool() = vm.count("spectate-skip-battle");
		session["spectate-skip-battle-result"].Bool() = vm.count("spectate-skip-battle-result");
		if(vm.count("spectate-hero-speed"))
			session["spectate-hero-speed"].Integer() = vm["spectate-hero-speed"].as<int>();
		if(vm.count("spectate-battle-speed"))
			session["spectate-battle-speed"].Float() = vm["spectate-battle-speed"].as<int>();
	}
	// Server settings
	setSettingBool("session/donotstartserver", "donotstartserver");

	// Init special testing settings
	setSettingInteger("session/serverport", "serverport", 0);
	setSettingInteger("general/saveFrequency", "savefrequency", 1);

	// Initialize logging based on settings
	logConfigurator.configure();
	logGlobal->debug("settings = %s", settings.toJsonNode().toString());

	try
	{
		// Some basic data validation to produce better error messages in cases of incorrect install
		auto testFile = [&library](const std::string & filename, const std::string & message)
		{
			if (!library->modh->getRootFilesystem().existsResource(ResourcePath(filename)))
				handleFatalError(message, false);
		};

		testFile("DATA/HELP.TXT", "VCMI requires Heroes III: Shadow of Death or Heroes III: Complete data files to run!");
		testFile("MODS/VCMI/MOD.JSON", "VCMI installation is corrupted!\nBuilt-in mod was not found!");
		testFile("DATA/NOTOSERIF-MEDIUM.TTF", "VCMI installation is corrupted!\nBuilt-in font was not found!\nManually deleting '" + TextOperations::filesystemPathToUtf8(VCMIDirs::get().userDataPath()) + "/Mods/VCMI' directory (if it exists)\nor clearing app data and reimporting Heroes III files may fix this problem.");
		testFile("DATA/PLAYERS.PAL", "Heroes III data files (Data/H3Bitmap.lod) are incomplete or corruped!\n Please reinstall them.");
		testFile("SPRITES/DEFAULT.DEF", "Heroes III data files (Data/H3Sprite.lod) are incomplete or corruped!\n Please reinstall them.");

		if(!settings["session"]["headless"].Bool())
		{
			if(library->getGameDataMode() == GameLibrary::GameDataMode::ROE)
				handleFatalError("Heroes III: Restoration of Erathia (including HD Edition) data files are not supported!", false);

			ENGINE = std::make_unique<GameEngine>();
		}

		GAME = std::make_unique<GameInstance>(std::move(mods));

		if (ENGINE)
			ENGINE->setEngineUser(GAME.get());

		// GAME already runs network thread - failed initialization must stop it too, not leave it to static destruction
		const auto & cleanupEngine = [&logConfigurator]()
		{
			if(settings["session"]["headless"].Bool() && GAME->server().client)
				GAME->server().endGameplay();

			if(ENGINE)
			{
				//aquire interfaceMutex to prevent undefined behavior on vstd::makeUnlockGuard(ENGINE->interfaceMutex)
				std::scoped_lock interfaceLock(ENGINE->interfaceMutex);
				GAME->server().endNetwork();
			}
			else
			{
				GAME->server().endNetwork();
			}

			if(!settings["session"]["headless"].Bool())
			{
				if(GAME->server().client)
					GAME->server().endGameplay();

				if (ENGINE)
					ENGINE->windows().clear();
			}

			GAME.reset();

			if(!settings["session"]["headless"].Bool())
			{
				CMessage::dispose();
				delete graphics;
				graphics = nullptr;
			}

			if(ENGINE)
			{
				// must be executed before reset - since unique_ptr resets pointer to null before calling destructor
				ENGINE->async().wait();

				ENGINE.reset();
			}

			setGameLibrary(nullptr);
			logConfigurator.deconfigure();

			std::cout << "Ending...\n";
		};

		auto onExit = vstd::makeScopeGuard(cleanupEngine);
	
#ifndef VCMI_NO_THREADED_LOAD
		//we can properly play intro only in the main thread, so we have to move loading to the separate thread
		std::thread loading([&library]()
		{
			setThreadName("initialize");
			init(*library);
		});
#else
		init(*library);
#endif

#ifndef VCMI_NO_THREADED_LOAD
	#ifdef VCMI_ANDROID // android loads the data quite slowly so we display native progressbar to prevent having only black screen for few seconds
		{
			CAndroidVMHelper vmHelper;
			vmHelper.callStaticVoidMethod(CAndroidVMHelper::NATIVE_METHODS_DEFAULT_CLASS, "showProgress");
	#endif // ANDROID
			loading.join();
	#ifdef VCMI_ANDROID
			vmHelper.callStaticVoidMethod(CAndroidVMHelper::NATIVE_METHODS_DEFAULT_CLASS, "hideProgress");
		}
	#endif // ANDROID
#endif // THREADED

		if (criticalInitializationError.has_value())
		{
			handleFatalError(criticalInitializationError.value(), false);
		}

		GAME->libraries().mods().setValidatedChecksums(library->modh->getValidatedChecksums());
		setGameLibrary(std::move(library));

		GAME->createLibraryClientState();

		logGlobal->info("Initialization of VCMI (together): %d ms", total.getDiff());

		session["autoSkip"].Bool()  = vm.count("autoSkip");
		session["oneGoodAI"].Bool() = vm.count("oneGoodAI");
		session["aiSolo"].Bool() = false;
	
		if(vm.count("testmap"))
		{
			session["testmap"].String() = vm["testmap"].as<std::string>();
			session["onlyai"].Bool() = true;
			GAME->server().startWithoutLobby(session["testmap"].String(), false);
		}
		else if(vm.count("testsave"))
		{
			session["testsave"].String() = vm["testsave"].as<std::string>();
			session["onlyai"].Bool() = true;
			GAME->server().startWithoutLobby(session["testsave"].String(), true);
		}
		else if(vm.count("resume"))
		{
			GAME->server().startWithoutLobby(vm["resume"].as<std::string>(), true);
		}
		else if (!settings["session"]["headless"].Bool())
		{
			GAME->mainmenu()->makeActiveInterface();

			bool playIntroVideo = !vm.count("battle") && !vm.count("nointro") && settings["video"]["showIntro"].Bool();
			if(playIntroVideo)
				GAME->mainmenu()->playIntroVideos();
			else
				GAME->mainmenu()->playMusic();
		}
	
#ifndef VCMI_UNIX
		// on Linux, name of main thread is also name of our process. Which we don't want to change
		setThreadName("MainGUI");
#endif

		const auto & runMainLoop = []()
		{
			try
			{
				if (ENGINE)
				{
					GAME->checkForModLoadingFailure();
					ENGINE->mainLoop();
				}
				else
				{
					GAME->server().waitForNetworkThread();
				}
			}
			catch (const GameShutdownException & )
			{
				// no-op - just break out of main loop
				logGlobal->info("Main loop termination requested");
			}
		};

		runMainLoop();
	}
	catch (const GameShutdownException &)
	{
		logGlobal->info("Shutdown requested during initialization");
	}
	return 0;
}

/// Notify user about encountered fatal error and terminate the game
/// TODO: decide on better location for this method
void handleFatalError(const std::string & message, bool terminate)
{
	logGlobal->error("FATAL ERROR ENCOUNTERED, VCMI WILL NOW TERMINATE");
	logGlobal->error("Reason: %s", message);

	std::string messageToShow = "Fatal error! " + message;

	SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Fatal error!", messageToShow.c_str(), nullptr);

	if (terminate)
		throw std::runtime_error(message);
	else
		throw GameShutdownException();
}
