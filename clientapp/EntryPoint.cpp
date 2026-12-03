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
#include "../client/CPlayerInterface.h"
#include "../client/CServerHandler.h"
#include "../client/GameEngine.h"
#include "../client/GameInstance.h"
#include "../client/gui/CursorHandler.h"
#include "../client/gui/WindowHandler.h"
#include "../client/mainmenu/CMainMenu.h"
#include "../lib/StartInfo.h"
#include "render/Graphics.h"
#include "render/IRenderHandler.h"
#include "../client/windows/CMessage.h"
#include "../client/windows/InfoWindows.h"

#include "../lib/AsyncRunner.h"
#include "../lib/CConsoleHandler.h"
#include "../lib/CConfigHandler.h"
#include "../lib/ai/AiCatalog.h"
#include "../lib/ai/AiConfig.h"
#include "../lib/CThreadHelper.h"
#include "../lib/ExceptionsCommon.h"
#include "../lib/filesystem/Filesystem.h"
#include "../lib/logging/CBasicLogConfigurator.h"
#include "../lib/texts/TextOperations.h"
#include "../lib/modding/CModHandler.h"
#include "../lib/modding/ModDescription.h"
#include "../lib/texts/CGeneralTextHandler.h"
#include "../lib/texts/MetaString.h"
#include "../lib/GameLibrary.h"
#include "../lib/ScopeGuard.h"
#include "../lib/StartInfo.h"
#include "../lib/VCMIDirs.h"
#include "../lib/modding/IdentifierResolver.h"
#include "../lib/modding/ModScope.h"
#include "../lib/serializer/JsonDeserializer.h"

#include <boost/program_options.hpp>
#include <vstd/StringUtils.h>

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

#if __MINGW32__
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

static void checkForModLoadingFailure()
{
	const auto & brokenMods = LIBRARY->modh->getModsWithFailedRequests();
	if (!brokenMods.empty())
	{
		MetaString messageText;
		messageText.appendTextID("vcmi.client.errors.modLoadingFailure");

		for (const auto & modID : brokenMods)
		{
			messageText.appendRawString(LIBRARY->modh->getModInfo(modID).getName());
			messageText.appendEOL();
		}
		CInfoWindow::showInfoDialog(messageText.toString(&GAME->translator()), {});
	}
}

static void prog_version()
{
	printf("%s\n", GameConstants::VCMI_VERSION);
	std::cout << VCMIDirs::get().genHelpString();
}

/// Sets an env var of this process (also seen by a server started from it)
static void setEnvVar(const char * name, const std::string & value)
{
#ifdef VCMI_WINDOWS
	_putenv_s(name, value.c_str());
#else
	setenv(name, value.c_str(), 1);
#endif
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
		("battle", po::value<std::string>(), "run one battle from a battle-only setup JSON file and exit when headless")
		("battle-seed", po::value<si64>(), "random seed for a --battle run (0 = random)")
		("logLocation", po::value<std::string>(), "new location for log files")
		("spectate,s", "enable spectator interface for AI-only games")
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

	po::options_description aiOpts("AI model opponents (flag > env var > env file > settings; see docs/ai/PLAN-ai-opponents.md)");
	aiOpts.add_options()
		("opponent", po::value<std::vector<std::string>>(), "who plays a computer player, <color>=<id>; repeatable. Ids: builtin:Nullkiller2, external:<port>, a model id from --ai-check, e.g. litellm:anthropic/claude-opus-5-5, or composite:<chat model id>+<decision model id> (the decision model fights the battles)")
		("max-days", po::value<si64>(), "end the game with no winner after this many days (VCMI_MAX_DAYS)")
		("results", po::value<std::string>(), "write the game results as JSON to this file when the game ends (VCMI_RESULTS_FILE)")
		("save-at-day", po::value<si64>(), "save the game when this day starts (VCMI_SAVE_AT_DAY), to Saves/ai-test or --save-name; load it with --testsave")
		("game-seed", po::value<si64>(), "random seed of a new game (VCMI_GAME_SEED), e.g. for the same start in evaluation batches; 0 = random")
		("save-name", po::value<std::string>(), "save name for --save-at-day, e.g. Saves/my-test (VCMI_SAVE_NAME)")
		("lobby-map", po::value<std::string>(), "open the new-game lobby with this map selected and the options tab shown, e.g. Maps/bench/l4p_seed2 (for checking the lobby)")
		("ai-check", "print the AI settings and where each comes from, check the router, list its models and exit")
		("ai-env-file", po::value<std::string>(), "env file with KEY=VALUE lines (env VCMI_AI_ENV_FILE; default ai.env in the user config folder)")
		("ai-router-url", po::value<std::string>(), "LiteLLM proxy base URL (VCMI_AI_ROUTER_URL)")
		("ai-router-key-env", po::value<std::string>(), "name of the env var holding the router key (preferred over --ai-router-key)")
		("ai-router-key", po::value<std::string>(), "router key; visible in process lists and shell history, prefer --ai-router-key-env")
		("anthropic-key-env", po::value<std::string>(), "name of the env var holding the Anthropic key (ANTHROPIC_API_KEY)")
		("openai-key-env", po::value<std::string>(), "name of the env var holding the OpenAI key (OPENAI_API_KEY)")
		("openrouter-key-env", po::value<std::string>(), "name of the env var holding the OpenRouter key (OPENROUTER_API_KEY)")
		("ai-battles", po::value<std::string>(), "who fights battles for model players: auto (BattleAI) or model (VCMI_AI_BATTLES)")
		("ai-dialogs", po::value<std::string>(), "model, or default for rule-based answers (VCMI_AI_DIALOGS)")
		("ai-max-cost-usd", po::value<std::string>(), "spend cap per game in USD, all model players together; default 20 (VCMI_AI_MAX_COST_USD)")
		("ai-max-turn-cost-usd", po::value<std::string>(), "optional spend cap per model turn in USD (VCMI_AI_MAX_TURN_COST_USD)")
		("ai-max-subscription-calls", po::value<std::string>(), "calls per game for players on a subscription CLI, all together; default 200, 0 = none (VCMI_AI_MAX_SUBSCRIPTION_CALLS)")
		("ai-call-timeout", po::value<std::string>(), "seconds per model call; default 60, 120 for Codex players (VCMI_AI_CALL_TIMEOUT_S)")
		("ai-turn-timeout", po::value<std::string>(), "seconds per model turn; default 300 (VCMI_AI_TURN_TIMEOUT_S)")
		("ai-reasoning-effort", po::value<std::string>(), "thinking effort for every model player: low, medium, high, xhigh or max; default low (VCMI_AI_REASONING_EFFORT)")
		("ai-credit-retry", po::value<std::string>(), "seconds between calls while a player waits for credits; default 900 (VCMI_AI_CREDIT_RETRY_S)")
		("ai-transcripts-dir", po::value<std::string>(), "where decision transcripts go (VCMI_AI_TRANSCRIPTS_DIR)");
	opts.add(aiOpts);

	if(argc > 1)
	{
		try
		{
			po::store(po::parse_command_line(argc, argv, opts, po_style::unix_style|po_style::case_insensitive), vm);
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
		logPath = vm["logLocation"].as<std::string>() + "/VCMI_Client_log.txt";
	AiRouter::AiConfig::setLogFolder(logPath.parent_path()); // model opponents' transcripts go next to the log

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
	try
	{
		initializeBaseFilesystem(false);
		library->initializeFilesystem();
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

	// AI model opponents: flag values, kept in memory only (keys must never reach settings.json or logs)
	{
		AiRouter::AiConfig::CommandLine aiCommandLine;
		for(const auto & definition : AiRouter::AiConfig::definitions())
		{
			if(!definition.flag.empty() && vm.count(definition.flag))
				aiCommandLine.values[definition.env] = vm[definition.flag].as<std::string>();
			if(!definition.keyEnvFlag.empty() && vm.count(definition.keyEnvFlag))
				aiCommandLine.keyEnvNames[definition.env] = vm[definition.keyEnvFlag].as<std::string>();
		}
		if(vm.count("ai-env-file"))
			aiCommandLine.values["VCMI_AI_ENV_FILE"] = vm["ai-env-file"].as<std::string>();
		if(vm.count("ai-router-key"))
			std::cerr << "Warning: --ai-router-key is visible to other users in process lists and stays in shell history; prefer --ai-router-key-env" << std::endl;
		AiRouter::AiConfig::setCommandLine(aiCommandLine);

		// --max-days and --results are read where the env vars are: the server (in this process or a child) and the client
		if(vm.count("max-days"))
			setEnvVar("VCMI_MAX_DAYS", std::to_string(vm["max-days"].as<si64>()));
		if(vm.count("results"))
			setEnvVar("VCMI_RESULTS_FILE", vm["results"].as<std::string>());
		if(vm.count("save-at-day"))
			setEnvVar("VCMI_SAVE_AT_DAY", std::to_string(vm["save-at-day"].as<si64>()));
		if(vm.count("save-name"))
			setEnvVar("VCMI_SAVE_NAME", vm["save-name"].as<std::string>());
		if(vm.count("game-seed"))
			setEnvVar("VCMI_GAME_SEED", std::to_string(vm["game-seed"].as<si64>()));
		if(vm.count("battle-seed"))
			setEnvVar("VCMI_GAME_SEED", std::to_string(vm["battle-seed"].as<si64>()));

		if(vm.count("opponent"))
		{
			Settings opponents = settings.write["session"]["opponents"];
			for(const auto & entry : vm["opponent"].as<std::vector<std::string>>())
			{
				auto equals = entry.find('=');
				std::string colorName = equals == std::string::npos ? "" : boost::algorithm::to_lower_copy(entry.substr(0, equals));
				std::string opponent = equals == std::string::npos ? "" : entry.substr(equals + 1);
				const bool validColor = PlayerColor::decode(colorName) >= 0 && PlayerColor::decode(colorName) < PlayerColor::PLAYER_LIMIT_I;
				const bool validId = AiRouter::OpponentId::parse(opponent).has_value();
				if(!validColor || !validId)
				{
					std::cerr << "Invalid --opponent '" << entry << "': expected <color>=<id>, e.g. blue=builtin:Nullkiller2, red=external:7777, tan=litellm:<model>" << std::endl;
					return 2;
				}
				opponents[colorName].String() = opponent;
			}
		}

		if(vm.count("ai-check"))
		{
			int exitCode = AiRouter::runAiCheck(std::cout);
#ifdef VCMI_IOS
			exit(exitCode);
#else
			return exitCode;
#endif
		}
	}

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

		GAME = std::make_unique<GameInstance>();

		if (ENGINE)
			ENGINE->setEngineUser(GAME.get());
	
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

		setGameLibrary(std::move(library));

		if (ENGINE)
		{
			pomtime.getDiff();
			ENGINE->initAudio();
			graphics = new Graphics(); // should be before curh
			ENGINE->renderHandler().onLibraryLoadingFinished(LIBRARY);

			CMessage::init();
			logGlobal->info("Message handler: %d ms", pomtime.getDiff());

			ENGINE->cursor().init();
			ENGINE->cursor().show();
		}

		logGlobal->info("Initialization of VCMI (together): %d ms", total.getDiff());

		session["autoSkip"].Bool()  = vm.count("autoSkip");
		session["oneGoodAI"].Bool() = vm.count("oneGoodAI");
		session["aiSolo"].Bool() = false;
	
		if(vm.count("battle"))
		{
			const std::string setupPath = vm["battle"].as<std::string>();
			std::ifstream in(setupPath);
			if(!in)
			{
				handleFatalError("Cannot open battle setup file: " + setupPath, false);
				return 1;
			}
			std::stringstream buffer;
			buffer << in.rdbuf();
			const std::string content = buffer.str();
			JsonNode node(content.data(), content.size(), setupPath);
			node.setModScope(ModScope::scopeGame());

			auto setup = std::make_shared<BattleOnlyModeStartInfo>();
			InstantIdentifierResolver resolver(*LIBRARY->identifiers());
			JsonDeserializer handler(nullptr, resolver, node);
			setup->serializeJson(handler);
			if(vm.count("battle-seed"))
				setup->battleSeed = vm["battle-seed"].as<si64>();
			// In headless/onlyai mode, ensure both sides are AI-controlled and honour --opponent overrides
			if(settings["session"]["headless"].Bool() || settings["session"]["onlyai"].Bool())
			{
				session["onlyai"].Bool() = true;
				const JsonNode & cliOpponents = settings["session"]["opponents"];
				for(int side = 0; side < 2; ++side)
				{
					const std::string colorName = PlayerColor(side).toString();
					if(cliOpponents.isStruct() && !cliOpponents[colorName].String().empty())
						setup->controller[side] = cliOpponents[colorName].String();
					else if(setup->controller[side].empty() || setup->controller[side] == "human")
						setup->controller[side] = "builtin:BattleAI";
				}
			}
			session["battle"].String() = setupPath;
			GAME->server().debugStartBattle(setup);
		}
		else if(vm.count("testmap"))
		{
			session["testmap"].String() = vm["testmap"].as<std::string>();
			session["onlyai"].Bool() = true;
			GAME->server().debugStartTest(session["testmap"].String(), false);
		}
		else if(vm.count("testsave"))
		{
			session["testsave"].String() = vm["testsave"].as<std::string>();
			session["onlyai"].Bool() = true;
			GAME->server().debugStartTest(session["testsave"].String(), true);
		}
		else if(vm.count("lobby-map") && !settings["session"]["headless"].Bool())
		{
			// For checking the lobby (e.g. the opponent pickers) without clicking through the menus
			session["lobbyMap"].String() = vm["lobby-map"].as<std::string>();
			GAME->mainmenu()->makeActiveInterface();
			CMainMenu::openLobby(ESelectionScreen::newGame, true, {}, ELoadMode::NONE, false);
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
					checkForModLoadingFailure();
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
