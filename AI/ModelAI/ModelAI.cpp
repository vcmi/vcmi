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

#include "../../lib/StartInfo.h"
#include "../../lib/callback/CCallback.h"

#ifdef ENABLE_LIBCURL
#include "../../lib/ai/DecisionClients.h"
#include "../../lib/ai/LiteLlmClient.h"
#include "../../lib/network/HttpClient.h"
#endif

namespace
{
/// Options offered to the model per call; the rest are left to the fallback
constexpr size_t MAX_OPTIONS_PER_CALL = 60;
/// Rough tokens per character of a request, for cost estimates before a call
constexpr double TOKENS_PER_CHAR = 0.25;

const std::string RULES = "You command one player in Heroes of Might and Magic III (VCMI). "
	"Each turn you see a summary of your kingdom and the adventure-map actions you can take now. "
	"Pick the single action that best grows your economy and army, or captures what the enemy owns. "
	"Answer only by choosing one of the listed option ids.";
const std::string QUESTION = "Which of the listed actions should the player take first this turn?";
}

ModelAI::ModelAI(const std::string & opponentId)
	: opponentId(opponentId)
	, id(AiRouter::OpponentId::parse(opponentId))
#ifdef ENABLE_LIBCURL
	, cancellation(std::make_shared<HttpCancellation>())
#endif
{
}

ModelAI::~ModelAI()
{
	finish();
}

std::string ModelAI::aiName() const
{
	return "ModelAI";
}

bool ModelAI::controlsDialogs() const
{
	return false; // skeleton: default answers (W6 asks the model)
}

bool ModelAI::controlsBattles() const
{
	return false; // skeleton: VCMI's battle AI (W6/W7 follow VCMI_AI_BATTLES)
}

void ModelAI::interrupt()
{
#ifdef ENABLE_LIBCURL
	cancellation->cancel(); // abort a call in flight when the game ends
#endif
}

void ModelAI::onGameStart()
{
	config = AiRouter::AiConfig::load();
	for(const auto & warning : config.warnings())
		logAi->warn("ModelAI: %s", warning);

	const StartInfo * startInfo = cc->getStartInfo();
	const std::string gameKey = startInfo ? std::to_string(startInfo->startTime) + "|" + startInfo->fileURI : "game";
	budget = AiRouter::GameBudget::forGame(gameKey, config.maxCostUsd());

	const std::string battles = config.battles().empty()
		? (id && id->kind() == AiRouter::ModelKind::DECISION ? "model" : "auto")
		: config.battles();
	logAi->info("ModelAI: player %s is %s; budget $%.2f per game (spent so far $%.4f); battles %s requested, played by %s in this version",
		playerID.toString(), opponentId, budget->cap(), budget->spent(), battles, getBattleAIName());

	if(!id || !id->isModel())
	{
		setupError = "'" + opponentId + "' is not a model opponent id";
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

	if(clients.chat)
	{
		// Confirms the router serves the model, and learns its prices for estimates
		std::vector<AiRouter::ModelInfo> models;
		std::string error;
		if(!clients.chat->listModelInfo(models, error, std::min(config.callTimeout(), std::chrono::milliseconds(20000))))
		{
			setupError = "router check failed: " + error;
			logAi->error("ModelAI: %s; the scripted fallback plays", setupError);
			return;
		}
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

	std::lock_guard lock(statsMutex);
	modelReady = true;
#else
	setupError = "this build has no libcurl";
	logAi->error("ModelAI: %s; the scripted fallback plays", setupError);
#endif
}

void ModelAI::onTurnStarted()
{
	consultedThisTurn = false;
	turnSpentUsd = 0;
	turnStarted = std::chrono::steady_clock::now();
	std::lock_guard lock(statsMutex);
	++turns;
}

JsonNode ModelAI::chooseAction(const JsonNode & state)
{
	if(!consultedThisTurn)
	{
		consultedThisTurn = true;
		JsonNode picked = consultModel(state);
		if(!picked.isNull())
		{
			std::lock_guard lock(statsMutex);
			++modelActions;
			return picked;
		}
		std::lock_guard lock(statsMutex);
		++fallbackTurns;
	}

	std::lock_guard lock(statsMutex);
	++fallbackActions;
	return fallback.chooseAction(state);
}

JsonNode ModelAI::compactState(const JsonNode & state) const
{
	JsonNode result;
	result["day"] = state["day"];
	result["resources"] = state["resources"];
	for(const auto & hero : state["heroes"].Vector())
	{
		JsonNode entry;
		entry["id"] = hero["id"];
		entry["name"] = hero["name"];
		entry["pos"] = hero["pos"];
		entry["movement"] = hero["movement"];
		entry["level"] = hero["level"];
		int64_t army = 0;
		for(const auto & stack : hero["army"].Vector())
			army += stack["count"].Integer();
		entry["army_units"].Integer() = army;
		result["heroes"].Vector().push_back(entry);
	}
	for(const auto & town : state["towns"].Vector())
	{
		JsonNode entry;
		entry["id"] = town["id"];
		entry["name"] = town["name"];
		entry["built"].Integer() = static_cast<int64_t>(town["built"].Vector().size());
		result["towns"].Vector().push_back(entry);
	}
	return result;
}

bool ModelAI::budgetAllows(size_t requestChars)
{
	const double estimate = requestChars * TOKENS_PER_CHAR * inputCostPerToken;
	if(!budget->allows(estimate))
		return false;
	const double turnCap = config.maxTurnCostUsd();
	return turnCap <= 0 || turnSpentUsd + estimate <= turnCap;
}

void ModelAI::recordCall(const AiRouter::Usage & callUsage, bool ok, std::chrono::milliseconds latency, const std::string & error)
{
	budget->record(playerID.toString(), callUsage);
	turnSpentUsd += callUsage.costUsd;
	std::lock_guard lock(statsMutex);
	++calls;
	usage += callUsage;
	totalLatency += latency;
	if(!ok)
	{
		++failedCalls;
		lastError = error;
	}
}

JsonNode ModelAI::consultModel(const JsonNode & state)
{
	{
		std::lock_guard lock(statsMutex);
		if(!modelReady)
			return {};
	}
#ifdef ENABLE_LIBCURL
	if(status.gameEnded())
		return {};
	if(config.turnTimeout().count() > 0 && std::chrono::steady_clock::now() - turnStarted > config.turnTimeout())
	{
		std::lock_guard lock(statsMutex);
		++skippedForTurnTime;
		return {};
	}

	std::vector<const JsonNode *> options;
	for(const auto & option : state["options"].Vector())
		if(option["type"].String() != "end_turn" && options.size() < MAX_OPTIONS_PER_CALL)
			options.push_back(&option);
	if(options.empty())
		return {};

	auto optionById = [&](const std::string & optionId) -> JsonNode
	{
		for(const auto * option : options)
			if((*option)["id"].String() == optionId)
				return *option;
		return {};
	};

	const JsonNode summary = compactState(state);
	for(int attempt = 0; attempt < 2; ++attempt)
	{
		if(attempt > 0)
		{
			std::lock_guard lock(statsMutex);
			++retries;
		}

		if(clients.chat)
		{
			AiRouter::ChatRequest request;
			request.model = clients.model;
			request.timeout = config.callTimeout();
			request.cancellation = cancellation;
			request.maxTokens = 300;
			request.toolChoice = "required";

			std::string optionText;
			JsonNode ids;
			for(const auto * option : options)
			{
				optionText += (*option)["id"].String() + ": " + (*option)["desc"].String() + "\n";
				ids.Vector().push_back((*option)["id"]);
			}
			JsonNode system;
			system["role"].String() = "system";
			system["content"].String() = RULES;
			JsonNode user;
			user["role"].String() = "user";
			user["content"].String() = "Kingdom: " + summary.toCompactString() + "\n\nOptions:\n" + optionText + "\n" + QUESTION;
			request.messages.Vector() = {system, user};

			JsonNode tool;
			tool["type"].String() = "function";
			tool["function"]["name"].String() = "choose_option";
			tool["function"]["description"].String() = "Take one of the listed actions";
			JsonNode & parameters = tool["function"]["parameters"];
			parameters["type"].String() = "object";
			parameters["properties"]["option_id"]["type"].String() = "string";
			parameters["properties"]["option_id"]["enum"] = ids;
			parameters["required"].Vector().emplace_back("option_id");
			request.tools.Vector().push_back(tool);

			if(!budgetAllows(user["content"].String().size() + RULES.size()))
			{
				std::lock_guard lock(statsMutex);
				++skippedForBudget;
				return {};
			}

			AiRouter::ChatResponse response = clients.chat->chat(request);
			std::string error = response.error;
			JsonNode picked;
			if(response.ok)
			{
				if(response.toolCalls.empty())
					error = "the model called no tool";
				else
				{
					picked = optionById(response.toolCalls.front().arguments["option_id"].String());
					if(picked.isNull())
						error = "the model picked an option that is not listed";
				}
			}
			recordCall(response.usage, !picked.isNull(), response.latency, error);
			if(!picked.isNull())
				return picked;
			logAi->warn("ModelAI %s: call failed: %s", playerID.toString(), error);
			// HTTP 4xx (bad request, auth) won't get better on a retry; transport errors and 5xx might
			if((response.httpStatus >= 400 && response.httpStatus < 500) || status.gameEnded())
				break;
		}
		else if(clients.decision)
		{
			AiRouter::DecisionRequest request;
			request.model = clients.model;
			request.context = RULES;
			request.state = summary;
			request.question = QUESTION;
			request.timeout = config.callTimeout();
			request.cancellation = cancellation;
			for(const auto * option : options)
				request.options.push_back({(*option)["id"].String(), (*option)["desc"].String()});

			if(!budgetAllows(summary.toCompactString().size() + RULES.size() + options.size() * 60))
			{
				std::lock_guard lock(statsMutex);
				++skippedForBudget;
				return {};
			}

			AiRouter::DecisionResponse response = clients.decision->decide(request);
			JsonNode picked = response.ok ? optionById(response.choice) : JsonNode();
			recordCall(response.usage, !picked.isNull(), response.latency, response.error);
			if(!picked.isNull())
				return picked;
			logAi->warn("ModelAI %s: decision failed: %s", playerID.toString(), response.error);
			if(response.refusal || (response.httpStatus >= 400 && response.httpStatus < 500) || status.gameEnded())
				break;
		}
	}
#endif
	return {};
}

JsonNode ModelAI::aiResults() const
{
	std::lock_guard lock(statsMutex);
	JsonNode result;
	result["opponent"].String() = opponentId;
	result["kind"].String() = id ? AiRouter::toString(id->kind()) : "unknown";
	result["model_ready"].Bool() = modelReady;
	if(!setupError.empty())
		result["setup_error"].String() = setupError;
	if(!lastError.empty())
		result["last_error"].String() = lastError;
	result["turns"].Integer() = turns;
	result["calls"].Integer() = calls;
	result["failed_calls"].Integer() = failedCalls;
	result["retries"].Integer() = retries;
	result["average_latency_ms"].Integer() = calls ? totalLatency.count() / calls : 0;
	result["usage"] = usage.toJson();
	result["model_actions"].Integer() = modelActions;
	result["fallback_actions"].Integer() = fallbackActions;
	result["fallback_turns"].Integer() = fallbackTurns;
	result["skipped_for_budget"].Integer() = skippedForBudget;
	result["skipped_for_turn_time"].Integer() = skippedForTurnTime;
	result["battles"].String() = "battle AI (" + getBattleAIName() + ")";
	result["dialogs"].String() = "default answers";
	return result;
}
