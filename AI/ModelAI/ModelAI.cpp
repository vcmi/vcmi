/*
 * ModelAI.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "ModelAI.h"

#include "BattleOptions.h"
#include "DecisionOptions.h"

#include "../AICore/GameReference.h"

#include "../../lib/CPlayerState.h"
#include "../../lib/StartInfo.h"
#include "../../lib/callback/CCallback.h"
#include "../../lib/filesystem/SavegamePath.h"
#include "../../lib/gameState/CGameState.h"
#include "../../lib/mapObjects/CGTownInstance.h"
#include "../../lib/mapping/CMapHeader.h"

#ifdef ENABLE_LIBCURL
#include "../../lib/ai/DecisionClients.h"
#include "../../lib/ai/LiteLlmClient.h"
#include "../../lib/network/HttpClient.h"
#endif

namespace
{
/// Rough tokens per character of a request, for cost estimates before a call
constexpr double TOKENS_PER_CHAR = 0.25;
/// Lines of last turn's events shown in a prompt
constexpr size_t MAX_EVENTS_IN_PROMPT = 25;
/// How long a provider's rate limit on an API key (HTTP 429) pauses model calls before they are tried again
constexpr auto RATE_LIMIT_PAUSE = std::chrono::minutes(1);


std::string tileText(const JsonNode & tile)
{
	const auto & v = tile.Vector();
	if(v.size() != 3)
		return "?";
	return std::to_string(v[0].Integer()) + "," + std::to_string(v[1].Integer()) + "," + std::to_string(v[2].Integer());
}

/// One line of plain text, at most maxChars; safe to put in the in-game chat (no commands, no codes)
std::string plainLine(const std::string & text, size_t maxChars)
{
	std::string result;
	for(char c : text)
	{
		const auto u = static_cast<unsigned char>(c);
		if(c == '\n' || c == '\r' || c == '\t')
			result += ' ';
		else if(u >= 32 && c != '{' && c != '}')
			result += c;
	}
	boost::algorithm::trim(result);
	if(result.size() > maxChars)
		result = result.substr(0, maxChars - 3) + "...";
	return result;
}

std::string fileSafe(const std::string & text)
{
	std::string result;
	for(char c : text)
		result += std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '.' ? c : '_';
	return result;
}

JsonNode toolCallsToJson(const std::vector<AiRouter::ToolCall> & toolCalls)
{
	JsonNode result;
	result.Vector();
	for(const auto & call : toolCalls)
	{
		JsonNode entry;
		entry["name"].String() = call.name;
		entry["arguments"] = call.arguments.isNull() ? JsonNode(call.rawArguments) : call.arguments;
		result.Vector().push_back(entry);
	}
	return result;
}

/// The monster, hero, town or guarded object standing on a tile, if it is not ours
const JsonNode * defenderAt(const JsonNode & state, const JsonNode & tile)
{
	const std::string me = state["player"].String();
	for(const auto & object : state["objects"].Vector())
		if(object["pos"] == tile && object["owner"].String() != me && object["strength"].Integer() > 0)
			return &object;
	return nullptr;
}

const JsonNode * heroIn(const JsonNode & state, int64_t heroID)
{
	for(const auto & hero : state["heroes"].Vector())
		if(hero["id"].Integer() == heroID)
			return &hero;
	return nullptr;
}
}

ModelAI::ModelAI(const std::string & opponentId)
	: opponentId(opponentId)
	, id(AiRouter::OpponentId::parse(opponentId))
#ifdef ENABLE_LIBCURL
	, cancellation(std::make_shared<HttpCancellation>())
#endif
{
	displayName = AiRouter::displayName(opponentId);
	if(id && id->isComposite())
	{
		// D6: the chat model plays the turns and dialogs, the decision model the battles
		auto parts = id->compositeParts();
		id = parts->first;
		battleId = parts->second;
	}
	else if(id && id->isModel() && id->kind() == AiRouter::ModelKind::DECISION)
		battleId = id;
}

ModelAI::~ModelAI()
{
	finish();
}

std::string ModelAI::aiName() const
{
	return "ModelAI";
}

std::string ModelAI::battlesMode() const
{
	if(battleId && id && id->kind() == AiRouter::ModelKind::CHAT)
		return "model"; // a composite: its decision model plays the battles
	if(id && id->isSubscription())
		return "auto"; // a CLI call takes seconds: far too slow for one call per unit turn
	if(cc && cc->getMapHeader() && cc->getMapHeader()->battleOnly)
		return "model"; // battle lab: every model opponent fights its own battle
	if(!config.battles().empty())
		return config.battles();
	return id && id->kind() == AiRouter::ModelKind::DECISION ? "model" : "auto";
}

bool ModelAI::controlsDialogs() const
{
	return true; // dwelling recruitment always, other dialogs per VCMI_AI_DIALOGS (answerQuestion)
}

bool ModelAI::controlsBattles() const
{
	return battlesMode() == "model";
}

void ModelAI::interrupt()
{
#ifdef ENABLE_LIBCURL
	cancellation->cancel(); // abort a call in flight when the game ends
#endif
}

bool ModelAI::chatReady() const
{
	std::lock_guard lock(statsMutex);
#ifdef ENABLE_LIBCURL
	return modelReady && clients.chat != nullptr;
#else
	return false;
#endif
}

bool ModelAI::stopped() const
{
	{
		std::lock_guard lock(memoryMutex);
		if(modelsStopped)
			return true;
	}
	return budget && !budget->stoppedReason().empty();
}

// ---------------------------------------------------------------------------
// Setup and memory

void ModelAI::onGameStart()
{
	config = AiRouter::AiConfig::load();
	for(const auto & warning : config.warnings())
		logAi->warn("ModelAI: %s", warning);

	std::vector<std::string> promptProblems;
	prompts = PromptLibrary::load(promptProblems);
	for(const auto & problem : promptProblems)
		logAi->error("ModelAI: %s", problem);

	{
		std::map<std::string, std::string> values = PromptLibrary::gameValues(describeGame(), playerID.toString());
		values["battle_mode"] = battlesMode() == "model" ? "you choose each unit's action in battle" : "VCMI's battle AI fights your battles";
		values["decisions_per_turn"] = std::to_string(static_cast<int64_t>(prompts.limit("decisionsPerTurn", 30)));
		values["menu_steps"] = prompts.limit("decisionTwoStep", 0) > 0
			? " When several kinds of action are possible, you pick in two steps: first the kind (one of your heroes, or a town's building, recruiting, hiring or garrison), then one action of that kind."
			: "";
		values["max_replies"] = std::to_string(static_cast<int64_t>(prompts.limit("maxRepliesPerDay", 8)));
		values["max_actions"] = std::to_string(static_cast<int64_t>(prompts.limit("maxPlanSteps", 30)));
		values["rules"] = PromptLibrary::render(prompts.prompt("rules"), values);
		values["battle_rules"] = prompts.prompt("battleRules");
		systemText = PromptLibrary::render(prompts.prompt("system"), values);
		decisionContextText = PromptLibrary::render(prompts.prompt("decisionContext"), values);
		decisionBattleContextText = PromptLibrary::render(prompts.prompt(prompts.prompt("decisionBattleContext").empty() ? "decisionContext" : "decisionBattleContext"), values);
	}

	const StartInfo * startInfo = cc->getStartInfo();
	budget = AiRouter::GameBudget::forGame(AiRouter::GameBudget::keyOf(startInfo), config.maxCostUsd(), config.maxSubscriptionCalls());
	loadMemory();

	const std::string player = playerID.toString();
	std::vector<std::string> secrets = {config.routerKey(), config.anthropicKey(), config.openAiKey(), config.openRouterKey()};
	const std::string file = "ai-transcript-" + player + "-" + fileSafe(displayName) + "-" + std::to_string(startInfo ? startInfo->startTime : 0) + ".jsonl";
	if(transcript.open(config.transcriptsFolder(), file, secrets))
	{
		JsonNode entry;
		entry["type"].String() = "start";
		entry["player"].String() = player;
		entry["opponent"].String() = opponentId;
		entry["template_version"].String() = prompts.version();
		entry["day"].Integer() = cc->getCalendar().getCurrentDay();
		entry["battles"].String() = battlesMode();
		entry["dialogs"].String() = config.dialogs();
		entry["budget_cap_usd"].Float() = budget->cap();
		entry["budget_spent_usd"].Float() = budget->spent();
		entry["notes"].String() = notes;
		transcript.write(entry);
	}
	else
		logAi->warn("ModelAI: cannot write the transcript to %s", (config.transcriptsFolder() / file).string());

	logAi->info("ModelAI: player %s is %s; budget $%.2f per game (spent so far $%.4f); battles %s, dialogs %s; prompts %s; transcript %s",
		player, opponentId, budget->cap(), budget->spent(), battlesMode(), config.dialogs(), prompts.version(), transcript.path().string());

	if(!id || !id->isModel())
	{
		setupError = "'" + opponentId + "' is not a model opponent id";
		logAi->error("ModelAI: %s; the scripted fallback plays", setupError);
		return;
	}
	if(id->kind() == AiRouter::ModelKind::CHAT && (prompts.prompt("system").empty() || prompts.prompt("turn").empty()))
	{
		setupError = "the chat prompts in config/ai are missing";
		logAi->error("ModelAI: %s; the scripted fallback plays", setupError);
		return;
	}

#ifdef ENABLE_LIBCURL
	http = std::make_unique<HttpClient>();
	if(!AiRouter::ModelClients::create(*id, config, *http, clients, setupError))
	{
		logAi->error("ModelAI: %s; the scripted fallback plays", setupError);
		return;
	}

	subscription = clients.subscription;
	if(subscription)
		logAi->info("ModelAI: player %s plans through the host's own %s CLI (%s); calls count against the game's call cap of %d",
			playerID.toString(), id->cli(), id->model, budget->callCapacity());
	std::vector<AiRouter::ModelInfo> models;
	if(clients.chat)
	{
		// Confirms the router or provider serves the model, and learns its prices for estimates
		std::string error;
		if(!clients.chat->listModelInfo(models, error, std::min(config.callTimeout(), std::chrono::milliseconds(20000))))
		{
			setupError = "router check failed: " + error;
			logAi->error("ModelAI: %s; the scripted fallback plays", setupError);
			return;
		}
	}
	if(!models.empty())
	{
		auto it = std::find_if(models.begin(), models.end(), [&](const AiRouter::ModelInfo & m){ return m.model == id->model; });
		if(it == models.end())
		{
			setupError = "the router does not list model '" + id->model + "'";
			logAi->error("ModelAI: %s; the scripted fallback plays", setupError);
			return;
		}
		if(!it->available)
			logAi->warn("ModelAI: model %s is marked unavailable (%s); trying anyway", id->model, it->unavailableReason);
		inputCostPerToken = it->inputCostPerToken;
		logAi->info("ModelAI: router lists %d models; %s has a %d-token context window", models.size(), id->model, it->contextWindow);
	}
	else if(id->router == "openai-decisions" || id->router == "litellm-decisions")
		inputCostPerToken = AiRouter::OpenAiDecisionsClient::DEFAULT_INPUT_COST_PER_TOKEN;

	if(battleId && clients.chat)
	{
		std::string battleError;
		if(AiRouter::ModelClients::create(*battleId, config, *http, battleClients, battleError))
			logAi->info("ModelAI: player %s plays battles with %s", playerID.toString(), battleId->toString());
		else
			logAi->warn("ModelAI: battle model %s unavailable (%s); VCMI's battle AI plays the battles", battleId->toString(), battleError);
	}

	std::lock_guard lock(statsMutex);
	modelReady = true;
#else
	setupError = "this build has no libcurl";
	logAi->error("ModelAI: %s; the scripted fallback plays", setupError);
#endif
}

void ModelAI::loadMemory()
{
	const PlayerState * state = cc->getPlayerState(playerID);
	if(!state || !state->playerLocalSettings)
		return;
	const JsonNode & saved = (*state->playerLocalSettings)["modelAI"];
	if(saved.isNull())
		return;
	std::lock_guard lock(memoryMutex);
	notes = saved["notes"].String();
	intent = saved["intent"].String();
	for(const auto & event : saved["last_turn"].Vector())
		lastTurnEvents.push_back(event.String());
	const double spent = saved["budget"]["spent_usd"].Float();
	budget->restore(spent, saved["budget"]["calls"].Integer(), saved["budget"]["subscription_calls"].Integer());
	logAi->info("ModelAI: player %s restored its notes (%d characters) and the game's spend so far ($%.4f) from the save",
		playerID.toString(), notes.size(), budget->spent());
}

void ModelAI::saveMemory()
{
	const PlayerState * state = cc->getPlayerState(playerID);
	JsonNode local = state && state->playerLocalSettings ? *state->playerLocalSettings : JsonNode();
	JsonNode memory;
	{
		std::lock_guard lock(memoryMutex);
		memory["opponent"].String() = opponentId;
		memory["template_version"].String() = prompts.version();
		memory["notes"].String() = notes;
		memory["intent"].String() = intent;
		memory["last_turn"].Vector();
		for(const auto & event : turnEvents)
			memory["last_turn"].Vector().emplace_back(event);
	}
	JsonNode spent = budget->toJson();
	memory["budget"]["spent_usd"] = spent["spent_usd"];
	memory["budget"]["calls"] = spent["calls"];
	if(!spent["subscription_calls"].isNull())
		memory["budget"]["subscription_calls"] = spent["subscription_calls"];
	local["modelAI"] = memory;
	cc->saveLocalState(local);
}

void ModelAI::addEvent(const std::string & text)
{
	std::lock_guard lock(memoryMutex);
	turnEvents.push_back(text);
}

void ModelAI::say(const std::string & text)
{
	if(!prompts.chatMessages() || status.gameEnded())
		return;
	const std::string line = "[" + plainLine(displayName, 40) + "] " + plainLine(text, static_cast<size_t>(prompts.limit("intentMaxChars", 240)) + 40);
	try
	{
		// Called with the game-state lock released (model calls); sending a request needs it
		std::shared_lock gsLock(CGameState::mutex);
		cc->sendMessage(line);
		logAi->info("ModelAI %s says: %s", playerID.toString(), line);
	}
	catch(const std::exception & e)
	{
		logAi->debug("ModelAI: chat message not sent: %s", e.what());
	}
}

void ModelAI::stopModels(const std::string & reason)
{
	{
		std::lock_guard lock(memoryMutex);
		if(modelsStopped)
			return;
		modelsStopped = true;
		stopReason = reason;
	}
	logAi->warn("ModelAI %s: %s; the scripted fallback plays for the rest of the game", playerID.toString(), reason);
	if(budget->stopModels(reason))
		say(reason + ". Model players play with the scripted fallback for the rest of the game.");
	JsonNode entry;
	entry["type"].String() = "models_stopped";
	entry["player"].String() = playerID.toString();
	entry["reason"].String() = reason;
	transcript.write(entry);
}

// ---------------------------------------------------------------------------
// Turns

void ModelAI::onTurnStarted()
{
	turn = TurnState();
	turn.started = std::chrono::steady_clock::now();
	waitedThisTurnMs = 0;
	const int64_t day = cc->getCalendar().getCurrentDay();
	{
		std::lock_guard lock(memoryMutex);
		// events since the last turn (including battles in the other players' turns)
		lastTurnEvents = turnEvents;
		turnEvents.clear();
	}
	std::lock_guard lock(statsMutex);
	turnSpentUsd = 0;
	++turns;
	if(firstDay == 0)
		firstDay = day;
	lastDay = day;
}

void ModelAI::onTurnEnding()
{
	saveMemory();
}

void ModelAI::onTurnFinished()
{
	JsonNode entry;
	entry["type"].String() = "turn";
	entry["player"].String() = playerID.toString();
	{
		std::lock_guard lock(statsMutex);
		entry["day"].Integer() = lastDay;
		entry["spent_usd"].Float() = turnSpentUsd;
	}
	{
		std::lock_guard lock(memoryMutex);
		entry["intent"].String() = intent;
		entry["notes"].String() = notes;
	}
	entry["steps"].Vector() = turn.log;
	entry["replans"].Integer() = turn.replans;
	if(turn.fallback)
		entry["fallback"].String() = turn.fallbackReason;
	entry["seconds"].Float() = std::chrono::duration<double>(std::chrono::steady_clock::now() - turn.started).count();
	if(waitedThisTurnMs > 0)
		entry["waited_for_credits_seconds"].Float() = static_cast<double>(waitedThisTurnMs) / 1000;
	transcript.write(entry);
}

JsonNode ModelAI::chooseAction(const JsonNode & state)
{
	if(id && id->kind() == AiRouter::ModelKind::DECISION)
		return chooseDecisionAction(state);
	return chooseChatAction(state);
}

JsonNode ModelAI::fallbackAction(const JsonNode & state, const std::string & reason)
{
	std::lock_guard lock(statsMutex);
	if(!turn.fallback)
	{
		turn.fallback = true;
		turn.fallbackReason = reason;
		++fallbackTurns;
		++fallbackReasons[reason];
	}
	++fallbackActions;
	return fallback.chooseAction(state);
}

std::string ModelAI::checkPendingResult(const JsonNode & state)
{
	if(!turn.pending)
		return {};
	const PlanStep step = *turn.pending;
	turn.pending.reset();

	const JsonNode & result = state["last_result"];
	JsonNode entry;
	entry["step"].String() = step.label;
	entry["action"] = step.action;
	entry["ok"].Bool() = result["ok"].Bool();
	for(const std::string key : {"error", "arrived", "hero_alive", "steps", "amount"})
		if(!result[key].isNull())
			entry[key] = result[key];
	turn.log.push_back(entry);

	if(!result["ok"].Bool())
	{
		{
			std::lock_guard lock(statsMutex);
			++failedModelActions;
		}
		turn.callResults[step.callId] = "failed: " + result["error"].String();
		const std::string what = step.label + " failed: " + result["error"].String();
		addEvent(what);
		return what;
	}
	std::string done = "done";
	if(!result["arrived"].isNull() && !result["arrived"].Bool())
		done += "; the hero stopped on the way (out of movement points) and is not there yet";
	if(!result["amount"].isNull())
		done += "; amount " + std::to_string(result["amount"].Integer());
	if(!result["hero_alive"].isNull() && !result["hero_alive"].Bool())
		done += "; the hero was lost";
	turn.callResults[step.callId] = done;
	addEvent(step.label + (result["arrived"].isNull() || result["arrived"].Bool() ? "" : " (still on the way)"));
	if(step.tool == "build")
		turn.builtTowns.insert(step.action["town"].Integer());

	if(step.tool == "move" && !result["hero_alive"].isNull() && !result["hero_alive"].Bool())
		return "the hero was lost during: " + step.label;
	{
		std::lock_guard lock(memoryMutex);
		if(lostBattles > turn.lostBattlesAtStep)
			return "a battle was lost during: " + step.label;
	}

	// An enemy hero close to our heroes that wasn't visible when the plan was made
	const std::string me = state["player"].String();
	for(const auto & object : state["objects"].Vector())
	{
		if(object["type"].String() != "hero" || object["owner"].String() == me || object["owner"].String() == "neutral")
			continue;
		const int64_t enemyID = object["id"].Integer();
		if(turn.enemyHeroesAtPlan.count(enemyID))
			continue;
		turn.enemyHeroesAtPlan.insert(enemyID);
		for(const auto & [heroID, reach] : object["reach"].Struct())
			if(reach["turns"].Integer() <= 1)
				return "an enemy hero (" + object["owner"].String() + ", strength " + std::to_string(object["strength"].Integer()) + ") appeared at " + tileText(object["pos"]);
	}
	return {};
}

JsonNode ModelAI::chooseChatAction(const JsonNode & state)
{
	if(stopped())
		return fallbackAction(state, "the game's AI budget is used up");
	if(!chatReady())
		return fallbackAction(state, setupError.empty() ? "the model is not ready" : "setup: " + setupError);
	if(turn.fallback)
		return fallbackAction(state, turn.fallbackReason);
	if(turnTimeUp())
	{
		{
			std::lock_guard lock(statsMutex);
			++skippedForTurnTime;
		}
		addEvent("ran out of time for this turn; the scripted fallback finished it");
		return fallbackAction(state, "turn time limit");
	}

	if(subscription && !introduced)
	{
		introduced = true;
		say("Plans its turns through the host's own " + std::string(id->cli() == "claude" ? "Claude Code" : "Codex") + " sign-in (model "
			+ id->model + ", the host's subscription). Battles: " + (battleId ? AiRouter::displayName(battleId->toString()) : std::string("VCMI's battle AI")) + ".");
	}
	if(rateLimited())
		return fallbackAction(state, "the provider reported a rate limit");

	const std::string interruption = checkPendingResult(state);
	if(!turn.planned)
	{
		// After three failed turns in a row (router down, model gone), try again only every fourth
		// turn, so a human doesn't wait through two timed-out calls every turn
		int64_t turnNumber = 0;
		{
			std::lock_guard lock(statsMutex);
			turnNumber = turns;
		}
		if(failedPlanStreak >= 3 && turnNumber % 4 != 0)
			return fallbackAction(state, "model calls paused after repeated failures");
		if(!startDay(state))
		{
			if(stopped())
				return fallbackAction(state, "the game's AI budget is used up");
			if(turn.refusedByTurnCap)
				return fallbackAction(state, "the turn's AI budget is used up");
			++failedPlanStreak;
			return fallbackAction(state, "the planning call failed");
		}
		failedPlanStreak = 0;
	}
	else if(!interruption.empty() && turn.replans < static_cast<int>(prompts.limit("maxRepliesPerDay", 8)) - 1)
	{
		continueDay(state, interruption); // if it fails, the rest of the old reply goes on
		if(stopped())
			return fallbackAction(state, "the game's AI budget is used up");
	}

	const auto maxSteps = static_cast<int>(prompts.limit("maxPlanSteps", 30));
	const double ratio = prompts.limit("battleRatioToEngage", 1.0);
	while(!turn.steps.empty())
	{
		PlanStep step = turn.steps.front();
		turn.steps.pop_front();
		if(step.tool == "end_turn" || turn.stepsTaken >= maxSteps)
		{
			turn.ended = true;
			turn.steps.clear();
			break;
		}

		// One building per town per day: a second one would only be refused
		if(step.tool == "build" && turn.builtTowns.count(step.action["town"].Integer()))
		{
			JsonNode entry;
			entry["step"].String() = step.label;
			entry["skipped"].String() = "the town already built today";
			turn.log.push_back(entry);
			turn.callResults[step.callId] = "not run: the town already built today (one building per day)";
			addEvent("skipped " + step.label + ": the town already built today (one building per day)");
			continue;
		}

		// The plan decides whether to fight: a move onto a stronger army needs accept_battle
		if(step.tool == "move" && !step.acceptBattle)
		{
			const JsonNode * defender = defenderAt(state, step.action["to"]);
			const JsonNode * hero = heroIn(state, step.action["hero"].Integer());
			if(defender && hero && static_cast<double>((*defender)["strength"].Integer()) > ratio * static_cast<double>((*hero)["strength"].Integer()))
			{
				{
					std::lock_guard lock(statsMutex);
					++skippedBattles;
				}
				const std::string what = "skipped " + step.label + ": defended by strength " + std::to_string((*defender)["strength"].Integer())
					+ " against the hero's " + std::to_string((*hero)["strength"].Integer()) + " (accept_battle not set)";
				addEvent(what);
				JsonNode entry;
				entry["step"].String() = step.label;
				entry["skipped"].String() = what;
				turn.log.push_back(entry);
				turn.callResults[step.callId] = "not run: defended by strength " + std::to_string((*defender)["strength"].Integer())
					+ " against the hero's " + std::to_string((*hero)["strength"].Integer()) + " and accept_battle was not set";
				continue;
			}
		}

		turn.pending = step;
		++turn.stepsTaken;
		{
			std::lock_guard lock(memoryMutex);
			turn.lostBattlesAtStep = lostBattles;
		}
		std::lock_guard lock(statsMutex);
		++modelActions;
		return step.action;
	}

	// The reply's calls all ran without end_turn: send their results and ask for more. Replies that only
	// looked things up are bounded by the day's lookups instead of its replies
	if(!turn.ended && turn.stepsTaken < maxSteps && (turn.lookupsOnly || turn.replans < static_cast<int>(prompts.limit("maxRepliesPerDay", 8)) - 1))
	{
		if(continueDay(state, "") && (!turn.steps.empty() || turn.lookupsOnly))
			return chooseChatAction(state);
	}

	// Reported in the next day's summary, as a fact
	std::vector<std::string> idle;
	for(const auto & hero : state["heroes"].Vector())
		if(hero["movement"].Integer() > 0 && !hero["in_garrison"].Bool())
			idle.push_back(hero["name"].String() + " (" + std::to_string(hero["movement"].Integer()) + " movement points)");
	if(!idle.empty())
		addEvent("the day ended with movement left: " + boost::algorithm::join(idle, ", "));

	JsonNode endTurn;
	endTurn["type"].String() = "end_turn";
	return endTurn;
}

bool ModelAI::startDay(const JsonNode & state)
{
	const ChatObservation observation = ChatObservation::build(state, prompts);
	std::map<std::string, std::string> values = observation.values;
	{
		std::lock_guard lock(memoryMutex);
		values["notes"] = notes.empty() ? "none yet" : notes;
		std::string events;
		const size_t first = lastTurnEvents.size() > MAX_EVENTS_IN_PROMPT ? lastTurnEvents.size() - MAX_EVENTS_IN_PROMPT : 0;
		for(size_t i = first; i < lastTurnEvents.size(); ++i)
			events += (events.empty() ? "" : "\n") + PromptLibrary::fill(prompts.line("lastTurn"), {{"text", lastTurnEvents[i]}});
		values["last_turn"] = events.empty() ? "nothing to report" : events;
		turn.eventsSent = turnEvents.size();
	}
	turn.conversation.Vector() = {systemMessage(systemText), userMessage(PromptLibrary::render(prompts.prompt("turn"), values))};
	return askForActions(state, observation, "plan");
}

bool ModelAI::continueDay(const JsonNode & state, const std::string & interruption)
{
	// After a reply that only looked things up, the game is as the last summary shows it: no new summary
	const bool unchanged = turn.lookupsOnly && interruption.empty();
	if(!unchanged)
		++turn.replans;
	// Every call of the last reply gets a result; calls not run yet are dropped
	for(const auto & callId : turn.openCalls)
	{
		auto result = turn.callResults.find(callId);
		JsonNode message;
		message["role"].String() = "tool";
		message["tool_call_id"].String() = callId;
		message["content"].String() = result != turn.callResults.end() ? result->second
			: "not run: " + (interruption.empty() ? std::string("the reply's other calls ran first") : "interrupted (" + interruption + ")");
		turn.conversation.Vector().push_back(message);
	}
	turn.openCalls.clear();
	turn.steps.clear();

	const ChatObservation observation = ChatObservation::build(state, prompts);
	if(unchanged)
		return askForActions(state, observation, "lookup");
	std::map<std::string, std::string> values = observation.values;
	{
		std::lock_guard lock(memoryMutex);
		std::string events;
		for(size_t i = turn.eventsSent; i < turnEvents.size(); ++i)
			events += (events.empty() ? "" : "\n") + PromptLibrary::fill(prompts.line("lastTurn"), {{"text", turnEvents[i]}});
		turn.eventsSent = turnEvents.size();
		values["events"] = events.empty() ? "nothing else" : events;
	}
	values["interruption"] = interruption.empty() ? "" : "Your remaining calls were not run: " + interruption + "\n\n";
	turn.conversation.Vector().push_back(userMessage(PromptLibrary::render(prompts.prompt("continue"), values)));
	return askForActions(state, observation, "continue");
}

bool ModelAI::askForActions(const JsonNode & state, const ChatObservation & observation, const std::string & purpose)
{
	const JsonNode tools = buildPlanTools(state, observation, prompts, lookupsLeft());
	const int maxTokens = static_cast<int>(prompts.limit(purpose == "plan" ? "planMaxTokens" : "replanMaxTokens", 1500));

	CallResult result = callChat(purpose, compactConversation(turn.conversation), tools, maxTokens, [](const AiRouter::ChatResponse & response) -> std::string
	{
		return response.toolCalls.empty() ? "the model called no tool" : "";
	});
	turn.refusedByTurnCap = result.refusedByBudget && !stopped();
	turn.planned = true;
	if(!result.ok)
		return false;

	// The reply as the model sent it, with an id on every call so each result can answer it
	JsonNode assistant = result.response.message;
	assistant["role"].String() = "assistant";
	assistant["tool_calls"].Vector().clear();
	std::vector<AiRouter::ToolCall> calls = result.response.toolCalls;
	for(size_t i = 0; i < calls.size(); ++i)
	{
		if(calls[i].id.empty())
			calls[i].id = "call_" + std::to_string(turn.replans) + "_" + std::to_string(i);
		JsonNode call;
		call["id"].String() = calls[i].id;
		call["type"].String() = "function";
		call["function"]["name"].String() = calls[i].name;
		call["function"]["arguments"].String() = calls[i].rawArguments.empty() ? calls[i].arguments.toCompactString() : calls[i].rawArguments;
		assistant["tool_calls"].Vector().push_back(call);
	}
	turn.conversation.Vector().push_back(assistant);

	std::deque<PlanStep> steps;
	std::string newIntent;
	std::string newNotes;
	JsonNode rejected;
	rejected.Vector();
	JsonNode lookupLog;
	lookupLog.Vector();
	const int lookupsBefore = turn.lookups;
	for(const auto & call : calls)
	{
		turn.openCalls.push_back(call.id);
		PlanStep step = toPlanStep(call, observation);
		if(!step.error.empty())
		{
			rejected.Vector().emplace_back(call.name + ": " + step.error);
			turn.callResults[call.id] = "refused: " + step.error;
			continue;
		}
		if(step.tool == "note")
		{
			newIntent = step.intent;
			newNotes = step.notes;
			turn.callResults[call.id] = "noted";
			continue;
		}
		if(step.tool == "lookup")
		{
			const std::string answer = answerLookup(step);
			turn.callResults[call.id] = answer;
			JsonNode lookup;
			lookup["call"].String() = step.label;
			lookup["result_chars"].Integer() = static_cast<int64_t>(answer.size());
			lookupLog.Vector().push_back(lookup);
			continue;
		}
		steps.push_back(step);
		if(step.tool == "end_turn")
			break;
	}
	// A reply with no action ends the day, unless it looked something up: the model goes on with the answers
	turn.lookupsOnly = steps.empty() && turn.lookups > lookupsBefore;
	if(steps.empty() && !turn.lookupsOnly)
		turn.ended = true;

	turn.steps = steps;
	for(auto enemy : observation.visibleEnemyHeroes)
		turn.enemyHeroesAtPlan.insert(enemy);

	const auto maxNotes = static_cast<size_t>(prompts.limit("notesMaxChars", 800));
	const auto maxIntent = static_cast<size_t>(prompts.limit("intentMaxChars", 240));
	std::string announced;
	{
		std::lock_guard lock(memoryMutex);
		if(!newIntent.empty())
			intent = plainLine(newIntent, maxIntent);
		if(!newNotes.empty())
			notes = newNotes.size() > maxNotes ? newNotes.substr(0, maxNotes) : newNotes;
		announced = intent;
	}

	JsonNode entry;
	entry["type"].String() = "plan";
	entry["purpose"].String() = purpose;
	entry["player"].String() = playerID.toString();
	entry["day"].Integer() = state["day"].Integer();
	entry["intent"].String() = newIntent;
	entry["steps"].Vector();
	for(const auto & step : steps)
		entry["steps"].Vector().emplace_back(step.label);
	entry["rejected_calls"] = rejected;
	if(!lookupLog.Vector().empty())
		entry["lookups"] = lookupLog;
	transcript.write(entry);

	if(purpose == "plan" && !newIntent.empty())
		say("Day " + std::to_string(state["day"].Integer()) + ": " + announced);
	return true;
}

bool ModelAI::lookupsLeft() const
{
	return turn.lookups < static_cast<int>(prompts.limit("maxLookupsPerDay", 12));
}

std::string ModelAI::answerLookup(const PlanStep & step)
{
	if(!lookupsLeft())
		return "refused: no lookups left today";
	std::string answer;
	{
		// The turn's thread releases the game state while the model thinks
		std::shared_lock gsLock(CGameState::mutex);
		const CGTownInstance * town = nullptr;
		if(!step.query["town"].isNull())
		{
			town = cc->getTown(ObjectInstanceID(static_cast<int32_t>(step.query["town"].Integer())));
			if(!town || town->getOwner() != playerID)
				return "refused: #" + std::to_string(step.query["town"].Integer()) + " is not one of your towns";
		}
		answer = AICore::GameReference::lookup(step.query["kind"].String(), step.query["name"].String(), town);
	}
	const auto maxChars = static_cast<size_t>(prompts.limit("lookupMaxChars", 1500));
	if(answer.size() > maxChars)
		answer = answer.substr(0, maxChars) + "...";
	++turn.lookups;
	std::lock_guard lock(statsMutex);
	++lookups;
	return answer;
}

JsonNode ModelAI::systemMessage(const std::string & text) const
{
	JsonNode message;
	message["role"].String() = "system";
	message["content"].String() = text;
	return message;
}

JsonNode ModelAI::userMessage(const std::string & text) const
{
	JsonNode message;
	message["role"].String() = "user";
	message["content"].String() = text;
	return message;
}

// ---------------------------------------------------------------------------
// Calls

bool ModelAI::rateLimited() const
{
	const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
	return now < rateLimitedUntilMs;
}

bool ModelAI::turnTimeUp() const
{
	const auto limit = config.turnTimeout();
	return limit.count() > 0 && std::chrono::steady_clock::now() - turn.started - std::chrono::milliseconds(waitedThisTurnMs.load()) > limit;
}

bool ModelAI::waitForCredits(const std::string & error, const std::function<bool()> & call)
{
	const auto started = std::chrono::steady_clock::now();
	const auto retry = std::max(config.creditRetry(), std::chrono::milliseconds(1000));
	const int64_t retryMinutes = std::chrono::duration_cast<std::chrono::minutes>(retry).count();
	const std::string every = retryMinutes > 0 ? std::to_string(retryMinutes) + " minutes" : std::to_string(retry.count() / 1000) + " seconds";

	std::string saveName;
	try
	{
		// Called with the game-state lock released (model calls); reading the game and sending a request needs it
		std::shared_lock gsLock(CGameState::mutex);
		saveName = SavegamePath::getPath(*cc->getStartInfo(), *cc->getMapHeader(), "AI out of credits " + playerID.toString());
		cc->save(saveName, false);
	}
	catch(const std::exception & e)
	{
		logAi->error("ModelAI %s: could not save the game before waiting for credits: %s", playerID.toString(), e.what());
		saveName.clear();
	}
	logAi->warn("ModelAI %s: out of credits (%s); saved as '%s', calling again every %s", playerID.toString(), error, saveName, every);
	const std::string who = subscription ? "The host's " + std::string(id && id->cli() == "codex" ? "Codex" : "Claude Code") + " sign-in is out of credits or past its usage limit"
		: std::string("The AI provider reports that the account's credits are used up");
	say(who + ". The game " + (saveName.empty() ? std::string("") : "is saved as \"" + saveName + "\" and ") + "waits for this player, calling again every " + every + ".");

	JsonNode entry;
	entry["type"].String() = "credits_wait";
	entry["player"].String() = playerID.toString();
	entry["error"].String() = error;
	entry["save"].String() = saveName;
	transcript.write(entry);

	int64_t attempts = 0;
	bool ended = false;
	do
	{
		const auto until = std::chrono::steady_clock::now() + retry;
		while(std::chrono::steady_clock::now() < until && !status.gameEnded()
#ifdef ENABLE_LIBCURL
			&& !cancellation->isCancelled()
#endif
		)
			std::this_thread::sleep_for(std::chrono::milliseconds(500));
		ended = status.gameEnded();
#ifdef ENABLE_LIBCURL
		ended |= cancellation->isCancelled();
#endif
		if(ended)
			break;
		++attempts;
	}
	while(call());

	const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
	waitedThisTurnMs += waited.count();
	JsonNode back;
	back["type"].String() = "credits_back";
	back["player"].String() = playerID.toString();
	back["waited_seconds"].Float() = static_cast<double>(waited.count()) / 1000;
	back["calls"].Integer() = attempts;
	back["game_ended"].Bool() = ended;
	transcript.write(back);
	if(ended)
		return false;
	logAi->info("ModelAI %s: credits are back after %d s", playerID.toString(), waited.count() / 1000);
	say("Credits are back after " + std::to_string(waited.count() / 60000) + " minutes; this player goes on.");
	return true;
}

bool ModelAI::budgetAllows(size_t requestChars)
{
	if(subscription)
	{
		if(budget->allowsSubscriptionCall())
			return true;
		stopModels("The subscription call cap for this game is used up");
		return false;
	}
	const double estimate = static_cast<double>(requestChars) * TOKENS_PER_CHAR * inputCostPerToken;
	if(!budget->allows(estimate))
	{
		// no amounts: the chat reaches guests too, and only the host sees the spend (W11)
		stopModels("The AI budget for this game is used up");
		return false;
	}
	const double turnCap = config.maxTurnCostUsd();
	std::lock_guard lock(statsMutex);
	return turnCap <= 0 || turnSpentUsd + estimate <= turnCap;
}

void ModelAI::recordCall(const AiRouter::Usage & callUsage, bool ok, std::chrono::milliseconds latency, const std::string & error, const std::string & purpose)
{
	budget->record(playerID.toString(), callUsage, latency, ok, subscription);
	std::lock_guard lock(statsMutex);
	turnSpentUsd += callUsage.costUsd;
	++calls;
	++callsByPurpose[purpose];
	usage += callUsage;
	totalLatency += latency;
	if(!ok)
	{
		++failedCalls;
		lastError = error;
	}
}

ModelAI::CallResult ModelAI::callChat(const std::string & purpose, const JsonNode & messages, const JsonNode & tools, int maxTokens,
	const std::function<std::string(const AiRouter::ChatResponse &)> & validate, std::chrono::milliseconds timeout)
{
	CallResult result;
#ifdef ENABLE_LIBCURL
	for(int attempt = 0; attempt < 2; ++attempt)
	{
		if(status.gameEnded())
		{
			result.error = "the game ended";
			break;
		}
		if(attempt > 0)
		{
			std::lock_guard lock(statsMutex);
			++retries;
		}

		AiRouter::ChatRequest request;
		request.model = clients.model;
		request.messages = messages;
		request.tools = tools;
		request.toolChoice = tools.isNull() ? "" : "required";
		request.maxTokens = maxTokens;
		request.effort = config.reasoningEffort();
		request.timeout = timeout.count() > 0 ? timeout : AiRouter::callTimeoutFor(config, *id);
		request.cancellation = cancellation;

		if(!budgetAllows(messages.toCompactString().size() + tools.toCompactString().size()))
		{
			std::lock_guard lock(statsMutex);
			++skippedForBudget;
			result.refusedByBudget = true;
			result.error = "budget";
			return result;
		}

		AiRouter::ChatResponse response = clients.chat->chat(request);
		if(response.outOfCredits && !waitForCredits(response.error, [&](){ response = clients.chat->chat(request); return response.outOfCredits; }))
		{
			result.error = "the game ended";
			return result;
		}
		const std::string error = response.ok ? validate(response) : response.error;
		recordCall(response.usage, error.empty(), response.latency, error, purpose);

		JsonNode entry;
		entry["type"].String() = "call";
		entry["purpose"].String() = purpose;
		entry["attempt"].Integer() = attempt;
		entry["player"].String() = playerID.toString();
		entry["model"].String() = clients.model;
		entry["effort"].String() = config.reasoningEffort().empty() ? "default" : config.reasoningEffort();
		entry["template_version"].String() = prompts.version();
		entry["prompt"] = messages.Vector().empty() ? JsonNode() : messages.Vector().back()["content"];
		entry["tools"].Vector();
		for(const auto & tool : tools.Vector())
			entry["tools"].Vector().push_back(tool["function"]["name"]);
		entry["reply"] = response.message;
		entry["tool_calls"] = toolCallsToJson(response.toolCalls);
		entry["ok"].Bool() = error.empty();
		if(!error.empty())
			entry["error"].String() = error;
		entry["http_status"].Integer() = response.httpStatus;
		entry["latency_ms"].Integer() = response.latency.count();
		entry["usage"] = response.usage.toJson();
		transcript.write(entry);

		result.response = response;
		if(error.empty())
		{
			result.ok = true;
			result.error.clear();
			return result;
		}
		result.error = error;
		logAi->warn("ModelAI %s: %s call failed: %s", playerID.toString(), purpose, error);
		if(response.rateLimited)
		{
			// a provider's rate limit lifts within minutes: no retry; the fallback plays meanwhile
			const auto now = std::chrono::steady_clock::now().time_since_epoch();
			rateLimitedUntilMs = std::chrono::duration_cast<std::chrono::milliseconds>(now + RATE_LIMIT_PAUSE).count();
			if(!rateLimitAnnounced.exchange(true))
				say("The AI provider reports a rate limit; the scripted fallback plays meanwhile (asked again after a minute).");
			break;
		}
		// HTTP 4xx (bad request, auth) won't get better on a retry; transport errors, 5xx and bad replies might
		if((response.httpStatus >= 400 && response.httpStatus < 500) || status.gameEnded())
			break;
	}
#else
	result.error = "this build has no libcurl";
#endif
	return result;
}

// ---------------------------------------------------------------------------
// Dialogs

JsonNode ModelAI::answerQuestion(const JsonNode & question)
{
	const std::string kind = question["kind"].String();
	if(kind == "recruit")
	{
		// A visited dwelling: recruit what can be afforded, most expensive creatures first
		std::vector<const JsonNode *> offers;
		for(const auto & offer : question["offers"].Vector())
			if(offer["available"].Integer() > 0)
				offers.push_back(&offer);
		std::sort(offers.begin(), offers.end(), [](const JsonNode * a, const JsonNode * b){ return (*a)["cost"]["gold"].Integer() > (*b)["cost"]["gold"].Integer(); });
		JsonNode reply;
		reply["value"].Integer() = 0;
		reply["recruit"].Vector();
		for(const auto * offer : offers)
		{
			JsonNode order;
			order["creature"].Integer() = (*offer)["creature_id"].Integer();
			order["amount"].Integer() = (*offer)["available"].Integer();
			reply["recruit"].Vector().push_back(order);
		}
		return reply;
	}

	const auto & choices = question["choices"].Vector();
	if(config.dialogs() == "default" || choices.size() < 2 || kind == "teleport" || !chatReady() || stopped() || failedPlanStreak >= 3 || rateLimited())
		return {};

	std::string questionText;
	if(kind == "level_up")
		questionText = "Hero #" + std::to_string(question["hero"].Integer()) + " reached level " + std::to_string(question["level"].Integer())
			+ " (+1 " + question["primary_skill"].String() + ") and can learn one secondary skill.";
	else
	{
		questionText = plainLine(question["text"].String(), 600);
		std::vector<std::string> components;
		for(const auto & component : question["components"].Vector())
			components.push_back(component.String());
		if(!components.empty())
			questionText += " (" + boost::algorithm::join(components, ", ") + ")";
		if(questionText.empty())
			questionText = kind;
	}
	std::string choiceText;
	JsonNode values;
	for(const auto & choice : choices)
	{
		choiceText += (choiceText.empty() ? "" : "\n") + std::to_string(choice["value"].Integer()) + ": " + choice["label"].String();
		values.Vector().push_back(choice["value"]);
	}

	std::map<std::string, std::string> v;
	v["question"] = questionText;
	v["choices"] = choiceText;
	{
		std::lock_guard lock(statsMutex);
		v["day"] = std::to_string(lastDay);
	}
	{
		std::lock_guard lock(memoryMutex);
		v["intent"] = intent.empty() ? "none yet" : intent;
		v["notes"] = notes.empty() ? "none yet" : notes;
	}
	JsonNode messages;
	messages.Vector() = {systemMessage(systemText), userMessage(PromptLibrary::render(prompts.prompt("dialog"), v))};

	JsonNode tool;
	tool["type"].String() = "function";
	tool["function"]["name"].String() = "answer";
	tool["function"]["description"].String() = prompts.toolDescription("answer");
	tool["function"]["parameters"]["type"].String() = "object";
	tool["function"]["parameters"]["properties"]["value"]["type"].String() = "integer";
	tool["function"]["parameters"]["properties"]["value"]["enum"] = values;
	tool["function"]["parameters"]["required"].Vector().emplace_back("value");
	JsonNode tools;
	tools.Vector().push_back(tool);

	auto valid = [&](const AiRouter::ChatResponse & response) -> std::string
	{
		if(response.toolCalls.empty())
			return "the model called no tool";
		const JsonNode & value = response.toolCalls.front().arguments["value"];
		for(const auto & choice : choices)
			if(value.isNumber() && choice["value"].Integer() == value.Integer())
				return "";
		return "the answer is not one of the choices";
	};
	CallResult result = callChat("dialog", messages, tools, static_cast<int>(prompts.limit("dialogMaxTokens", 300)), valid);
	if(!result.ok)
		return {};
	std::lock_guard lock(statsMutex);
	++dialogAnswers;
	JsonNode reply;
	reply["value"].Integer() = result.response.toolCalls.front().arguments["value"].Integer();
	return reply;
}

// ---------------------------------------------------------------------------
// Battles

JsonNode ModelAI::chooseBattleAction(const JsonNode & battle)
{
	JsonNode autoReply;
	autoReply["type"].String() = "auto";
	bool ready = false;
	{
		std::lock_guard lock(statsMutex);
		ready = modelReady;
	}
	const AiRouter::IDecisionClient * decider = battleDecider();
	if(!ready || stopped() || failedPlanStreak >= 3 || (!decider && !chatReady()))
	{
		std::lock_guard lock(statsMutex);
		++battleFallbacks;
		return autoReply;
	}

	const size_t maxChoices = static_cast<size_t>(prompts.limit(decider ? "decisionBattleOptions" : "battleOptions", 32));
	std::vector<BattleChoice> choices = pruneBattleOptions(battle, maxChoices);
	if(choices.empty())
	{
		std::lock_guard lock(statsMutex);
		++battleFallbacks;
		return autoReply;
	}
	if(choices.size() == 1)
		return choices.front().reply;
	return decider ? decisionBattleAction(battle, choices) : chatBattleAction(battle, choices);
}

JsonNode ModelAI::chatBattleAction(const JsonNode & battle, const std::vector<BattleChoice> & choices)
{
	JsonNode autoReply;
	autoReply["type"].String() = "auto";
	auto useBattleAI = [&]()
	{
		std::lock_guard lock(statsMutex);
		++battleFallbacks;
		return autoReply;
	};
	std::string optionText;
	JsonNode ids;
	for(const auto & choice : choices)
	{
		optionText += (optionText.empty() ? "" : "\n") + choice.id + ": " + choice.description;
		ids.Vector().emplace_back(choice.id);
	}
	std::map<std::string, std::string> v;
	v["side"] = battle["my_side"].String();
	v["units"] = describeBattleUnits(battle);
	v["abilities"] = describeBattleAbilities(battle);
	v["active"] = describeActiveUnit(battle);
	v["options"] = optionText;
	{
		std::lock_guard lock(memoryMutex);
		v["intent"] = intent.empty() ? "none yet" : intent;
	}
	JsonNode messages;
	messages.Vector() = {systemMessage(systemText), userMessage(PromptLibrary::render(prompts.prompt("battle"), v))};

	JsonNode tool;
	tool["type"].String() = "function";
	tool["function"]["name"].String() = "battle_action";
	tool["function"]["description"].String() = prompts.toolDescription("battle_action");
	tool["function"]["parameters"]["type"].String() = "object";
	tool["function"]["parameters"]["properties"]["option"]["type"].String() = "string";
	tool["function"]["parameters"]["properties"]["option"]["enum"] = ids;
	tool["function"]["parameters"]["required"].Vector().emplace_back("option");
	JsonNode tools;
	tools.Vector().push_back(tool);

	auto findChoice = [&](const AiRouter::ChatResponse & response) -> const BattleChoice *
	{
		if(response.toolCalls.empty())
			return nullptr;
		const std::string picked = response.toolCalls.front().arguments["option"].String();
		for(const auto & choice : choices)
			if(choice.id == picked)
				return &choice;
		return nullptr;
	};
	CallResult result = callChat("battle", messages, tools, static_cast<int>(prompts.limit("battleMaxTokens", 300)),
		[&](const AiRouter::ChatResponse & response) -> std::string { return findChoice(response) ? "" : "not one of the listed battle options"; },
		std::chrono::milliseconds(static_cast<int64_t>(prompts.limit("battleCallTimeoutS", 10) * 1000)));
	if(!result.ok)
		return useBattleAI();
	const BattleChoice * picked = findChoice(result.response);
	stageBattleReasoning(battle, picked->description, result.response.content);
	std::lock_guard lock(statsMutex);
	++battleDecisions;
	return picked->reply;
}

void ModelAI::stageBattleReasoning(const JsonNode & battle, const std::string & actionDesc, const std::string & reasoningText)
{
	AiRouter::BattleReasoningEntry entry;
	entry.player = playerID.toString();
	entry.modelName = displayName;
	entry.round = static_cast<int>(battle["round"].Integer());
	const int64_t activeId = battle["active"].Integer();
	for(const auto & unit : battle["units"].Vector())
	{
		if(unit["id"].Integer() == activeId)
		{
			std::string creature = unit["creature"].String();
			auto colon = creature.find(':');
			if(colon != std::string::npos)
				creature = creature.substr(colon + 1);
			const int64_t count = unit["count"].Integer();
			entry.unitName = count > 0 ? (std::to_string(count) + " " + creature) : creature;
			break;
		}
	}
	entry.chosenAction = actionDesc;
	entry.reasoning = reasoningText;
	std::lock_guard lock(reasoningMutex);
	pendingBattleReasoning = std::move(entry);
}

void ModelAI::commitPendingBattleReasoning()
{
	std::lock_guard lock(reasoningMutex);
	if(pendingBattleReasoning)
	{
		revealedBattleReasoning.push_back(std::move(*pendingBattleReasoning));
		pendingBattleReasoning.reset();
	}
}

std::vector<AiRouter::BattleReasoningEntry> ModelAI::battleReasoningEntries() const
{
	std::lock_guard lock(reasoningMutex);
	return revealedBattleReasoning;
}

void ModelAI::onBattleResult(const JsonNode & summary)
{
	std::lock_guard lock(memoryMutex);
	turnEvents.push_back(std::string(summary["won"].Bool() ? "won" : "lost") + " a battle against " + summary["enemy"].String());
	if(!summary["won"].Bool())
		++lostBattles;
}

// ---------------------------------------------------------------------------
// Decision models (W7): single decisions over the enumerated options

const AiRouter::IDecisionClient * ModelAI::battleDecider() const
{
#ifdef ENABLE_LIBCURL
	if(!battleId)
		return nullptr;
	if(clients.decision)
		return clients.decision.get();
	return battleClients.decision.get();
#else
	return nullptr;
#endif
}

bool ModelAI::holdBackDecision()
{
	if(failedDecisionStreak < 3)
		return false;
	return ++decisionsHeldBack % 8 != 0;
}

ModelAI::DecisionResult ModelAI::callDecision(const std::string & purpose, const AiRouter::IDecisionClient & client, const AiRouter::DecisionRequest & request)
{
	DecisionResult result;
	// After three failed calls in a row (router down), only every eighth call is tried, so battles
	// and turns don't wait through timeouts
	if(holdBackDecision())
		return result;
	for(int attempt = 0; attempt < 2; ++attempt)
	{
		if(status.gameEnded())
			break;
		if(attempt > 0)
		{
			std::lock_guard lock(statsMutex);
			++retries;
		}
		const size_t chars = request.state.toCompactString().size() + request.context.size() + request.question.size() + request.options.size() * 60;
		if(!budgetAllows(chars))
		{
			std::lock_guard lock(statsMutex);
			++skippedForBudget;
			result.refusedByBudget = true;
			return result;
		}

		AiRouter::DecisionResponse response = client.decide(request);
		if(response.outOfCredits && !waitForCredits(response.error, [&](){ response = client.decide(request); return response.outOfCredits; }))
			return result;
		bool listed = false;
		for(const auto & option : request.options)
			listed |= option.value == response.choice;
		const bool ok = response.ok && listed;
		const std::string error = response.ok && !listed ? "the model chose an option that is not listed" : response.error;
		recordCall(response.usage, ok, response.latency, error, purpose);

		JsonNode entry;
		entry["type"].String() = "decision";
		entry["purpose"].String() = purpose;
		entry["attempt"].Integer() = attempt;
		entry["player"].String() = playerID.toString();
		entry["model"].String() = request.model;
		entry["template_version"].String() = prompts.version();
		entry["state"] = request.state;
		entry["options"].Integer() = static_cast<int64_t>(request.options.size());
		entry["question"].String() = request.question;
		entry["menu"].Vector();
		for(const auto & option : request.options)
		{
			JsonNode offered;
			offered["value"].String() = option.value;
			offered["description"].String() = option.description;
			entry["menu"].Vector().push_back(offered);
		}
		entry["choice"].String() = response.choice;
		for(const auto & option : request.options)
			if(option.value == response.choice)
				entry["choice_description"].String() = option.description;
		entry["confidence"].Float() = response.confidence;
		entry["ok"].Bool() = ok;
		if(!error.empty())
			entry["error"].String() = error;
		if(response.refusal)
			entry["refusal"].Bool() = true;
		entry["http_status"].Integer() = response.httpStatus;
		entry["latency_ms"].Integer() = response.latency.count();
		entry["usage"] = response.usage.toJson();
		transcript.write(entry);

		result.response = response;
		failedDecisionStreak = ok ? 0 : failedDecisionStreak + 1;
		if(ok)
		{
			result.ok = true;
			std::lock_guard lock(statsMutex);
			confidenceSum += response.confidence;
			++confidenceCount;
			return result;
		}
		logAi->warn("ModelAI %s: %s decision failed: %s", playerID.toString(), purpose, error);
		if(response.refusal || (response.httpStatus >= 400 && response.httpStatus < 500) || status.gameEnded())
			break;
	}
	return result;
}

JsonNode ModelAI::chooseDecisionAction(const JsonNode & state)
{
	if(stopped())
		return fallbackAction(state, "the game's AI budget is used up");
	const AiRouter::IDecisionClient * decider = battleDecider();
	bool ready = false;
	{
		std::lock_guard lock(statsMutex);
		ready = modelReady;
		lastDay = state["day"].Integer();
	}
	if(!ready || !decider)
		return fallbackAction(state, setupError.empty() ? "the model is not ready" : "setup: " + setupError);
	if(turn.fallback)
		return fallbackAction(state, turn.fallbackReason);
	if(turnTimeUp())
	{
		{
			std::lock_guard lock(statsMutex);
			++skippedForTurnTime;
		}
		return fallbackAction(state, "turn time limit");
	}

	// The previous pick's result: an option that failed is not offered again this turn
	if(!turn.pendingOption.empty())
	{
		const JsonNode & result = state["last_result"];
		JsonNode entry;
		entry["step"].String() = turn.pendingOption;
		entry["ok"].Bool() = result["ok"].Bool();
		if(!result["error"].isNull())
			entry["error"] = result["error"];
		turn.log.push_back(entry);
		turn.doneToday.push_back(turn.pendingDescription + (result["ok"].Bool() ? "" : " (failed)"));
		if(!result["ok"].Bool())
		{
			turn.failedOptions.insert(turn.pendingOption);
			std::lock_guard lock(statsMutex);
			++failedModelActions;
		}
		else if(boost::algorithm::starts_with(turn.pendingOption, "move:"))
			turn.failedOptions.insert(turn.pendingOption); // made: the same move again would go nowhere
		turn.pendingOption.clear();
	}

	JsonNode endTurn;
	endTurn["type"].String() = "end_turn";
	if(turn.decisionsTaken >= static_cast<int>(prompts.limit("decisionsPerTurn", 30)))
		return endTurn;

	const DecisionMenu menu = buildAdventureMenu(state, static_cast<size_t>(prompts.limit("decisionOptions", 40)), turn.failedOptions);
	if(menu.options.size() < 2)
		return endTurn; // only end_turn is left

	AiRouter::DecisionRequest request;
	request.model = clients.model;
	request.context = decisionContextText;
	request.state = adventureDecisionState(state);
	request.state["today_done"].Vector();
	for(const auto & done : turn.doneToday)
		request.state["today_done"].Vector().emplace_back(done);
	request.state["still_possible"].Vector();
	for(const auto & group : menu.groups)
		if(menu.actions.count(group.value) == 0 || menu.actions.at(group.value)["type"].String() != "end_turn")
			request.state["still_possible"].Vector().emplace_back(group.description);
	request.question = "Which of these actions does the player take next today?";
	request.options = menu.options;
	request.timeout = AiRouter::callTimeoutFor(config, *id);
	request.cancellation = cancellation;

	const auto started = std::chrono::steady_clock::now();
	// Two steps: first the kind of action (a hero, or a town's building, recruiting...), then one action of that kind
	if(prompts.limit("decisionTwoStep", 0) > 0 && menu.groups.size() > 2)
	{
		AiRouter::DecisionRequest kind = request;
		kind.question = "Which kind of action does the player take next today?";
		kind.options = menu.groups;
		DecisionResult kindResult = callDecision("adventure_kind", *decider, kind);
		if(!kindResult.ok)
			return fallbackAction(state, stopped() ? "the game's AI budget is used up" : "the decision call failed");
		auto group = menu.groupOptions.find(kindResult.response.choice);
		if(group == menu.groupOptions.end())
			return endTurn; // the end_turn group
		request.question = "Which of these actions does the player take?";
		request.options = group->second;
	}
	DecisionResult result;
	if(request.options.size() == 1)
	{
		result.ok = true;
		result.response.choice = request.options.front().value;
		result.response.confidence = 1;
	}
	else
		result = callDecision("adventure", *decider, request);
	{
		std::lock_guard lock(statsMutex);
		adventureDecisionLatency += std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
	}
	if(!result.ok)
		return fallbackAction(state, stopped() ? "the game's AI budget is used up" : "the decision call failed");

	++turn.decisionsTaken;
	{
		std::lock_guard lock(statsMutex);
		++decisions;
	}
	// Unsure means less confident than decisionMinConfidence times a uniform pick (1 / options)
	const double adventureThreshold = prompts.limit("decisionMinConfidence", 0.0) / static_cast<double>(request.options.size());
	if(result.response.confidence < adventureThreshold)
	{
		// Unsure: the scripted fallback plays this step (its pick is not offered as the model's)
		{
			std::lock_guard lock(statsMutex);
			++lowConfidence;
			++fallbackActions;
		}
		return fallback.chooseAction(state);
	}

	const std::string & choice = result.response.choice;
	auto action = menu.actions.find(choice);
	if(action == menu.actions.end() || action->second["type"].String() == "end_turn")
		return endTurn;
	turn.pendingOption = choice;
	for(const auto & option : request.options)
		if(option.value == choice)
			turn.pendingDescription = option.description;
	std::lock_guard lock(statsMutex);
	++modelActions;
	return action->second;
}

JsonNode ModelAI::decisionBattleAction(const JsonNode & battle, const std::vector<BattleChoice> & choices)
{
	JsonNode autoReply;
	autoReply["type"].String() = "auto";
	const AiRouter::IDecisionClient * decider = battleDecider();

	AiRouter::DecisionRequest request;
	request.model = battleId ? battleId->model : clients.model;
	request.context = decisionBattleContextText;
	request.state = battleDecisionState(battle);
	request.question = "What should the active unit do now?";
	for(const auto & choice : choices)
		request.options.push_back({choice.id, choice.description});
	request.timeout = std::chrono::milliseconds(static_cast<int64_t>(prompts.limit("battleCallTimeoutS", 10) * 1000));
	request.cancellation = cancellation;

	const auto started = std::chrono::steady_clock::now();
	DecisionResult result = callDecision("battle", *decider, request);
	{
		std::lock_guard lock(statsMutex);
		battleDecisionLatency += std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
		++battleDecisionCalls;
	}
	if(!result.ok)
	{
		std::lock_guard lock(statsMutex);
		++battleFallbacks;
		return autoReply;
	}

	if(result.response.confidence < prompts.limit("decisionMinConfidence", 0.0) / static_cast<double>(request.options.size()))
	{
		{
			std::lock_guard lock(statsMutex);
			++battleLowConfidence;
		}
		// Composite profiles ask their chat model (unless it is a CLI, seconds per call); otherwise VCMI's battle AI plays this unit turn
		if(chatReady() && !subscription && !rateLimited())
		{
			{
				std::lock_guard lock(statsMutex);
				++chatBattleRescues;
			}
			return chatBattleAction(battle, choices);
		}
		std::lock_guard lock(statsMutex);
		++battleFallbacks;
		return autoReply;
	}

	for(const auto & choice : choices)
	{
		if(choice.id == result.response.choice)
		{
			std::string detail = boost::str(boost::format("confidence %.2f") % result.response.confidence);
			if(!result.response.scores.empty())
			{
				std::vector<std::pair<std::string, double>> ranked(result.response.scores.begin(), result.response.scores.end());
				std::sort(ranked.begin(), ranked.end(), [](const auto & a, const auto & b){ return a.second > b.second; });
				detail += " (";
				for(size_t i = 0; i < ranked.size() && i < 4; ++i)
				{
					if(i > 0)
						detail += ", ";
					detail += ranked[i].first + "=" + boost::str(boost::format("%.2f") % ranked[i].second);
				}
				detail += ")";
			}
			stageBattleReasoning(battle, choice.description, detail);
			std::lock_guard lock(statsMutex);
			++battleDecisions;
			return choice.reply;
		}
	}
	std::lock_guard lock(statsMutex);
	++battleFallbacks;
	return autoReply;
}

// ---------------------------------------------------------------------------
// Results

JsonNode ModelAI::aiResults() const
{
	JsonNode result;
	{
		std::lock_guard lock(statsMutex);
		result["opponent"].String() = opponentId;
		result["kind"].String() = id ? AiRouter::toString(id->kind()) : "unknown";
		result["model_ready"].Bool() = modelReady;
		result["template_version"].String() = prompts.version();
		if(!setupError.empty())
			result["setup_error"].String() = setupError;
		if(!lastError.empty())
			result["last_error"].String() = lastError;
		result["turns"].Integer() = turns;
		const int64_t days = turns;
		result["calls"].Integer() = calls;
		result["calls_per_day"].Float() = days ? static_cast<double>(calls) / static_cast<double>(days) : 0.0;
		for(const auto & [purpose, count] : callsByPurpose)
			result["calls_by_purpose"][purpose].Integer() = count;
		result["failed_calls"].Integer() = failedCalls;
		result["retries"].Integer() = retries;
		result["average_latency_ms"].Integer() = calls ? totalLatency.count() / calls : 0;
		result["usage"] = usage.toJson();
		result["model_actions"].Integer() = modelActions;
		result["failed_model_actions"].Integer() = failedModelActions;
		result["skipped_battles"].Integer() = skippedBattles;
		result["lookups"].Integer() = lookups;
		result["fallback_actions"].Integer() = fallbackActions;
		result["fallback_turns"].Integer() = fallbackTurns;
		for(const auto & [reason, count] : fallbackReasons)
			result["fallback_reasons"][reason].Integer() = count;
		result["skipped_for_budget"].Integer() = skippedForBudget;
		result["skipped_for_turn_time"].Integer() = skippedForTurnTime;
		result["dialog_answers"].Integer() = dialogAnswers;
		result["battle_decisions"].Integer() = battleDecisions;
		result["battle_fallbacks"].Integer() = battleFallbacks;
		// Share of steps the model chose; the rest were played by VCMI (scripted policy, BattleAI)
		if(modelActions + fallbackActions > 0)
			result["model_share"].Float() = static_cast<double>(modelActions) / static_cast<double>(modelActions + fallbackActions);
		if(battleDecisions + battleFallbacks > 0)
			result["battle_model_share"].Float() = static_cast<double>(battleDecisions) / static_cast<double>(battleDecisions + battleFallbacks);
		if(battleId)
		{
			result["battle_model"].String() = battleId->toString();
			result["battle_low_confidence"].Integer() = battleLowConfidence;
			result["battle_decision_calls"].Integer() = battleDecisionCalls;
			result["battle_decision_average_ms"].Integer() = battleDecisionCalls ? battleDecisionLatency.count() / battleDecisionCalls : 0;
			if(id && id->kind() == AiRouter::ModelKind::CHAT)
				result["chat_battle_rescues"].Integer() = chatBattleRescues;
		}
		if(id && id->kind() == AiRouter::ModelKind::DECISION)
		{
			result["decisions"].Integer() = decisions;
			result["low_confidence"].Integer() = lowConfidence;
			result["adventure_decision_average_ms"].Integer() = decisions ? adventureDecisionLatency.count() / decisions : 0;
		}
		if(confidenceCount)
			result["average_confidence"].Float() = confidenceSum / static_cast<double>(confidenceCount);
		result["battles"].String() = battlesMode() == "model" ? "model" : "battle AI (" + getBattleAIName() + ")";
#ifdef ENABLE_LIBCURL
		const bool hasChat = clients.chat != nullptr;
#else
		const bool hasChat = false;
#endif
		result["dialogs"].String() = config.dialogs() == "default" || !hasChat ? "default answers" : "model";
		result["transcript"].String() = transcript.path().string();
	}
	std::lock_guard lock(memoryMutex);
	if(modelsStopped)
		result["models_stopped"].String() = stopReason;
	result["notes"].String() = notes;
	return result;
}
