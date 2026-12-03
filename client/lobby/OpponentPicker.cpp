/*
 * OpponentPicker.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "OpponentPicker.h"

#include "../GameEngine.h"
#include "../GameInstance.h"
#include "../CServerHandler.h"
#include "../gui/WindowHandler.h"
#include "../windows/InfoWindows.h"

#include "../../lib/CConfigHandler.h"
#include "../../lib/GameLibrary.h"
#include "../../lib/ai/AiBudget.h"
#include "../../lib/ai/AiCatalog.h"
#include "../../lib/ai/AiConfig.h"
#include "../../lib/callback/AIFactory.h"
#include "../../lib/texts/CGeneralTextHandler.h"
#include "../../lib/texts/MetaString.h"

#ifdef ENABLE_LIBCURL
#include "../../lib/network/HttpClient.h"
#endif

namespace
{
constexpr int CACHE_SECONDS = 60;
const std::string GREY = "#808080";

std::string grey(const std::string & text)
{
	return "{" + GREY + "|" + text + "}";
}

std::string header(const std::string & text)
{
	return "{-- " + text + " --}";
}

std::string battlesFor(const AiRouter::AiConfig & config, AiRouter::ModelKind kind)
{
	std::string mode = config.battles();
	if(mode.empty())
		mode = kind == AiRouter::ModelKind::DECISION ? "model" : "auto";
	return mode == "model" ? "the model, one decision per unit turn" : "VCMI's battle AI";
}

/// Shown once, before the host first picks a model that plays through their own CLI (W12)
std::string subscriptionNotice(const std::string & cli)
{
	const bool claude = cli != "codex";
	return std::string("Uses your own ") + (claude ? "Claude Code" : "Codex") + " sign-in on this computer and counts against your "
		+ "subscription's usage limits, together with your own use of the CLI. Subject to " + (claude ? "Anthropic" : "OpenAI")
		+ "'s terms. The CLI runs with its tools, MCP servers and settings turned off, and this game never sees your sign-in.";
}

/// Days the lobby's cost estimate covers
constexpr int ESTIMATE_DAYS = 60;

/// "~$0.03 per 60 days" (short: "~$0.03/60d") for one model, or the sum of a composite's chat and
/// decision model; empty if a price is unknown
std::string estimateText(const std::vector<const AiRouter::ModelInfo *> & models, bool shortForm = false)
{
	double total = 0;
	for(const auto * model : models)
	{
		auto cost = model ? AiRouter::estimateGameCostUsd(*model, ESTIMATE_DAYS) : std::nullopt;
		if(!cost)
			return "";
		total += *cost;
	}
	const std::string amount = boost::str(boost::format(total < 0.1 ? "~$%.3f" : "~$%.2f") % total);
	return amount + (shortForm ? "/" + std::to_string(ESTIMATE_DAYS) + "d" : " per " + std::to_string(ESTIMATE_DAYS) + " days");
}

/// Estimate and cap for the details popup
std::string costLines(const std::string & estimate, double capUsd)
{
	std::string text = "\nEstimated cost: " + (estimate.empty() ? std::string("unknown (the router lists no prices)") : estimate + ", from the listed prices and the tokens a game used in our tests; an estimate, not a promise");
	return text + "\nThe game's AI spend is capped at " + boost::str(boost::format("$%.2f") % capUsd) + " for all model players together";
}

std::string battleEstimateText(const AiRouter::ModelInfo * model)
{
	auto cost = model ? AiRouter::estimateBattleCostUsd(*model) : std::nullopt;
	if(!cost)
		return "";
	return boost::str(boost::format(*cost < 0.01 ? "~$%.4f/battle" : (*cost < 0.1 ? "~$%.3f/battle" : "~$%.2f/battle")) % *cost);
}

std::string price(double perToken)
{
	return boost::str(boost::format("$%.2f") % (perToken * 1e6));
}
}

struct OpponentCatalog::State
{
	mutable std::mutex mx;
	bool inProgress = false;
	bool loadedOnce = false;
	std::chrono::steady_clock::time_point loadedAt;
	AiRouter::AiConfig config;
	bool routerConfigured = false;
	bool routerOk = false;
	std::string routerError;
	std::vector<AiRouter::ModelInfo> models;
	std::function<void()> listener;
};

OpponentCatalog::OpponentCatalog()
	: state(std::make_shared<State>())
{
}

OpponentCatalog & OpponentCatalog::get()
{
	static OpponentCatalog instance;
	return instance;
}

void OpponentCatalog::setListener(std::function<void()> listener)
{
	std::lock_guard lock(state->mx);
	state->listener = std::move(listener);
}

bool OpponentCatalog::loading() const
{
	std::lock_guard lock(state->mx);
	return state->inProgress;
}

int OpponentCatalog::ageSeconds() const
{
	std::lock_guard lock(state->mx);
	if(!state->loadedOnce)
		return -1;
	return static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - state->loadedAt).count());
}

void OpponentCatalog::ensureFresh(bool force)
{
	{
		std::lock_guard lock(state->mx);
		if(state->inProgress)
			return;
		const bool fresh = state->loadedOnce && std::chrono::steady_clock::now() - state->loadedAt < std::chrono::seconds(CACHE_SECONDS);
		if(fresh && !force)
			return;
		state->inProgress = true;
	}

	// The router is asked on a thread of its own (two HTTP calls, up to 20 s each when it is down);
	// the thread keeps the state alive, so closing the game while it runs is safe
	std::thread([shared = state]()
	{
		AiRouter::AiConfig config = AiRouter::AiConfig::load();
		bool configured = !config.routerUrl().empty();
		bool ok = false;
		std::string error;
		std::vector<AiRouter::ModelInfo> models;
#ifdef ENABLE_LIBCURL
		try
		{
			HttpClient http;
			AiRouter::Catalog catalog = AiRouter::Catalog::build(config, http);
			configured = catalog.routerConfigured;
			ok = catalog.routerOk;
			error = catalog.routerError;
			models = catalog.models;
		}
		catch(const std::exception & e)
		{
			error = e.what();
		}
#else
		error = "this build has no HTTP support";
#endif
		std::function<void()> listener;
		{
			std::lock_guard lock(shared->mx);
			shared->config = config;
			shared->routerConfigured = configured;
			shared->routerOk = ok;
			shared->routerError = error;
			shared->models = models;
			shared->loadedOnce = true;
			shared->loadedAt = std::chrono::steady_clock::now();
			shared->inProgress = false;
			listener = shared->listener;
		}
		logGlobal->info("Opponent picker: %d models from the AI router%s", models.size(), error.empty() ? "" : " (" + error + ")");
		if(listener && ENGINE)
			ENGINE->dispatchMainThread(listener);
	}).detach();
}

std::string OpponentCatalog::routerStatus() const
{
	std::lock_guard lock(state->mx);
	if(state->inProgress && !state->loadedOnce)
		return "Loading the model list...";
	if(!state->loadedOnce)
		return "";
	if(!state->routerConfigured)
		return "No AI router configured";
	if(!state->routerOk)
		return "AI router unreachable";
	return "AI router: " + std::to_string(state->models.size()) + " models";
}

std::vector<OpponentChoice> OpponentCatalog::choices(const std::string & current) const
{
	std::vector<OpponentChoice> result;
	auto addHeader = [&](const std::string & text)
	{
		OpponentChoice choice;
		choice.label = header(text);
		result.push_back(choice);
	};
	auto addStatus = [&](const std::string & text, const std::string & tooltip)
	{
		OpponentChoice choice;
		choice.label = grey(text);
		choice.tooltip = tooltip;
		choice.reason = tooltip;
		result.push_back(choice);
	};

	addHeader("VCMI");
	{
		OpponentChoice choice;
		choice.id = "builtin:Nullkiller2";
		choice.label = "Nullkiller2";
		choice.tooltip = describe(choice.id);
		choice.selectable = true;
		result.push_back(choice);
	}

	std::lock_guard lock(state->mx);

	// Chat models, by provider
	std::map<std::string, std::vector<const AiRouter::ModelInfo *>> chatByProvider;
	std::vector<const AiRouter::ModelInfo *> decisionModels;
	std::vector<const AiRouter::ModelInfo *> subscriptionModels;
	for(const auto & model : state->models)
	{
		if(model.kind == AiRouter::ModelKind::DECISION)
			decisionModels.push_back(&model);
		else if(AiRouter::usesSubscription(model.opponentId))
			subscriptionModels.push_back(&model);
		else
			chatByProvider[model.provider.empty() ? "other" : model.provider].push_back(&model);
	}
	auto addModel = [&](const AiRouter::ModelInfo & model)
	{
		OpponentChoice choice;
		choice.id = model.opponentId;
		const std::string name = AiRouter::displayName(model.opponentId);
		choice.selectable = model.available;
		const std::string estimate = AiRouter::usesSubscription(model.opponentId) ? "subscription" : estimateText({&model}, true);
		choice.label = model.available ? (estimate.empty() ? name : name + "  " + grey(estimate)) : grey(name + " - " + model.unavailableReason);
		choice.reason = model.available ? "" : name + " can't be picked: " + model.unavailableReason + ".";
		result.push_back(choice);
	};

	if(state->inProgress && !state->loadedOnce)
	{
		addHeader("AI models");
		addStatus("Loading the model list...", "The list of models is being asked from the AI router.");
	}
	else if(!state->routerConfigured)
	{
		addHeader("AI models");
		addStatus("No AI router configured", "Set VCMI_AI_ROUTER_URL and VCMI_AI_ROUTER_KEY in ai.env in the VCMI config folder (see AI/.env.example), then refresh.");
	}
	else if(!state->routerOk)
	{
		addHeader("AI models");
		addStatus("AI router unreachable", "The AI router did not answer: " + state->routerError + ". Check its URL and key, then refresh.");
	}
	for(const auto & [provider, models] : chatByProvider)
	{
		addHeader("Chat models: " + provider);
		for(const auto * model : models)
			addModel(*model);
	}

	// Never preselected: the host picks it here, and confirms a notice the first time (W12)
	if(!subscriptionModels.empty())
	{
		addHeader("Your subscription");
		std::set<std::string> unavailableClis;
		for(const auto * model : subscriptionModels)
		{
			// a CLI that can't be used gets one line with the reason, not one per model
			if(!model->available)
			{
				if(unavailableClis.insert(model->router).second)
				{
					const std::string cliName = model->router == "cli-claude" ? "Claude Code" : "Codex";
					addStatus(cliName + " - " + model->unavailableReason, model->provider + " can't be used: " + model->unavailableReason + ".");
				}
				continue;
			}
			addModel(*model);
		}
	}

	addHeader("Decision models");
	for(const auto * model : decisionModels)
		addModel(*model);
	// The direct decision models need their own keys; say so when they are missing
	if(state->loadedOnce && state->config.openAiKey().empty())
		addStatus(AiRouter::displayName("openai-decisions:gpt-6-luna") + " - no OPENAI_API_KEY", "GPT 6 Luna through OpenAI's Decisions API needs OPENAI_API_KEY (or a LiteLLM route).");
	if(state->loadedOnce && state->config.openRouterKey().empty())
		addStatus(AiRouter::displayName("openrouter-decisions:typesafe/jev-1.14") + " - no OPENROUTER_API_KEY", "Jev through OpenRouter needs OPENROUTER_API_KEY (or a LiteLLM route).");

	// Composites: the slot's chat model plays the turns, a decision model the battles
	std::optional<AiRouter::OpponentId> currentChat;
	if(auto currentId = AiRouter::OpponentId::parse(current))
	{
		if(auto parts = currentId->compositeParts())
			currentChat = parts->first;
		else if(currentId->isModel() && currentId->kind() == AiRouter::ModelKind::CHAT)
			currentChat = currentId;
	}
	std::vector<const AiRouter::ModelInfo *> usableDeciders;
	for(const auto * model : decisionModels)
		if(model->available)
			usableDeciders.push_back(model);
	if(!usableDeciders.empty())
	{
		addHeader("Chat model + decision-model battles");
		if(currentChat)
		{
			for(const auto * decider : usableDeciders)
			{
				OpponentChoice choice;
				choice.id = "composite:" + currentChat->toString() + "+" + decider->opponentId;
				choice.label = AiRouter::displayName(choice.id);
				const AiRouter::ModelInfo * chatInfo = nullptr;
				for(const auto & model : state->models)
					if(model.opponentId == currentChat->toString())
						chatInfo = &model;
				const std::string estimate = estimateText({chatInfo, decider}, true);
				if(!estimate.empty())
					choice.label += "  " + grey(estimate);
				choice.selectable = true;
				result.push_back(choice);
			}
		}
		else
			addStatus("Pick a chat model first", "Choose a chat model for this slot, then open the picker again to let a decision model play its battles.");
	}

	if(settings["ai"]["modelOpponents"]["showExternalBots"].Bool())
	{
		addHeader("External bot");
		OpponentChoice choice;
		const int port = static_cast<int>(settings["ai"]["modelOpponents"]["externalBotPort"].Integer());
		choice.id = "external:" + std::to_string(port > 0 ? port : 7777);
		choice.label = AiRouter::displayName(choice.id);
		choice.selectable = true;
		result.push_back(choice);
	}

	{
		OpponentChoice choice;
		choice.refresh = true;
		choice.label = "{Refresh the model list}";
		choice.tooltip = "Ask the AI router for its models again.";
		result.push_back(choice);
	}

	// Tooltips need the lock released (describe takes it), so fill them in afterwards
	return result;
}

std::vector<OpponentChoice> OpponentCatalog::battleChoices(const std::string & current, bool allowHuman) const
{
	std::vector<OpponentChoice> result;
	auto addHeader = [&](const std::string & text)
	{
		OpponentChoice choice;
		choice.label = header(text);
		result.push_back(choice);
	};
	auto addStatus = [&](const std::string & text, const std::string & tooltip)
	{
		OpponentChoice choice;
		choice.label = grey(text);
		choice.tooltip = tooltip;
		choice.reason = tooltip;
		result.push_back(choice);
	};

	if(allowHuman)
	{
		addHeader(LIBRARY->generaltexth->translate("vcmi.lobby.battleLab.controller.human"));
		OpponentChoice choice;
		choice.id = "human";
		choice.label = LIBRARY->generaltexth->translate("vcmi.lobby.battleLab.controller.human");
		choice.tooltip = LIBRARY->generaltexth->translate("vcmi.lobby.battleLab.controller.human.help");
		choice.selectable = true;
		result.push_back(choice);
	}

	addHeader("VCMI");
	for(const std::string & aiName : {"BattleAI", "StupidAI", "MMAI"})
	{
		if(!AIFactory::isAvailableBattleAI(aiName))
			continue;
		OpponentChoice choice;
		choice.id = "builtin:" + aiName;
		choice.label = aiName;
		choice.selectable = true;
		result.push_back(choice);
	}

	std::lock_guard lock(state->mx);

	std::map<std::string, std::vector<const AiRouter::ModelInfo *>> chatByProvider;
	std::vector<const AiRouter::ModelInfo *> decisionModels;
	std::vector<const AiRouter::ModelInfo *> subscriptionModels;
	for(const auto & model : state->models)
	{
		if(model.kind == AiRouter::ModelKind::DECISION)
			decisionModels.push_back(&model);
		else if(AiRouter::usesSubscription(model.opponentId))
			subscriptionModels.push_back(&model);
		else
			chatByProvider[model.provider.empty() ? "other" : model.provider].push_back(&model);
	}

	auto addBattleModel = [&](const AiRouter::ModelInfo & model)
	{
		OpponentChoice choice;
		choice.id = model.opponentId;
		const std::string name = AiRouter::displayName(model.opponentId);
		choice.selectable = model.available;
		const std::string estimate = battleEstimateText(&model);
		choice.label = model.available ? (estimate.empty() ? name : name + "  " + grey(estimate)) : grey(name + " - " + model.unavailableReason);
		choice.reason = model.available ? "" : name + " can't be picked: " + model.unavailableReason + ".";
		result.push_back(choice);
	};

	if(state->inProgress && !state->loadedOnce)
	{
		addHeader("AI models");
		addStatus("Loading the model list...", "The list of models is being asked from the AI router.");
	}
	else if(!state->routerConfigured && chatByProvider.empty() && decisionModels.empty())
	{
		addHeader("AI models");
		addStatus("No AI router configured", "Set VCMI_AI_ROUTER_URL and VCMI_AI_ROUTER_KEY in ai.env in the VCMI config folder (see AI/.env.example), then refresh.");
	}
	else if(state->routerConfigured && !state->routerOk)
	{
		addHeader("AI models");
		addStatus("AI router unreachable", "The AI router did not answer: " + state->routerError + ". Check its URL and key, then refresh.");
	}

	for(const auto & [provider, models] : chatByProvider)
	{
		addHeader("Chat models: " + provider);
		for(const auto * model : models)
			addBattleModel(*model);
	}

	// Subscriptions (Claude Code / Codex) are too slow per unit turn, so they are always greyed in battles (W14)
	if(!subscriptionModels.empty())
	{
		addHeader("Your subscription");
		const std::string tooSlow = LIBRARY->generaltexth->translate("vcmi.lobby.battleLab.subscriptionTooSlow");
		std::set<std::string> seenClis;
		for(const auto * model : subscriptionModels)
		{
			if(!seenClis.insert(model->router).second)
				continue;
			const std::string cliName = model->router == "cli-claude" ? "Claude Code" : "Codex";
			addStatus(cliName + " - " + tooSlow, cliName + ": " + tooSlow);
		}
	}

	addHeader("Decision models");
	for(const auto * model : decisionModels)
		addBattleModel(*model);
	if(state->loadedOnce && state->config.openAiKey().empty())
		addStatus(AiRouter::displayName("openai-decisions:gpt-6-luna") + " - no OPENAI_API_KEY", "GPT 6 Luna through OpenAI's Decisions API needs OPENAI_API_KEY (or a LiteLLM route).");
	if(state->loadedOnce && state->config.openRouterKey().empty())
		addStatus(AiRouter::displayName("openrouter-decisions:typesafe/jev-1.14") + " - no OPENROUTER_API_KEY", "Jev through OpenRouter needs OPENROUTER_API_KEY (or a LiteLLM route).");

	if(settings["ai"]["modelOpponents"]["showExternalBots"].Bool())
	{
		addHeader("External bot");
		OpponentChoice choice;
		const int port = static_cast<int>(settings["ai"]["modelOpponents"]["externalBotPort"].Integer());
		choice.id = "external:" + std::to_string(port > 0 ? port : 7777);
		choice.label = AiRouter::displayName(choice.id);
		choice.selectable = true;
		result.push_back(choice);
	}

	{
		OpponentChoice choice;
		choice.refresh = true;
		choice.label = "{Refresh the model list}";
		choice.tooltip = "Ask the AI router for its models again.";
		result.push_back(choice);
	}

	return result;
}

std::string OpponentCatalog::battleCostEstimate(const std::string & opponentId) const
{
	auto id = AiRouter::OpponentId::parse(opponentId);
	if(!id || !id->isModel())
		return "";
	std::lock_guard lock(state->mx);
	const std::string lookupId = id->compositeParts() ? id->compositeParts()->second.toString() : opponentId;
	for(const auto & model : state->models)
		if(model.opponentId == lookupId)
			return battleEstimateText(&model);
	return "";
}

double OpponentCatalog::maxCostUsd() const
{
	std::lock_guard lock(state->mx);
	return state->loadedOnce ? state->config.maxCostUsd() : AiRouter::AiConfig::load().maxCostUsd();
}

std::string OpponentCatalog::describe(const std::string & opponentId) const
{
	const std::string name = AiRouter::displayName(opponentId);
	auto id = AiRouter::OpponentId::parse(opponentId);
	if(opponentId.empty())
		return "Default AI\n\nThe computer opponent set in the game's settings (Nullkiller2 unless changed).";
	if(!id)
		return name;
	if(id->isBuiltin())
		return name + "\n\nId: " + opponentId + "\nKind: VCMI's built-in AI\nBattles: VCMI's battle AI\nPlays on this computer, no AI router needed.";
	if(id->isExternal())
		return name + "\n\nId: " + opponentId + "\nKind: a program connected over a local socket (see AI/python)\nBattles and dialogs: as the program chooses.";

	if(auto parts = id->compositeParts())
	{
		std::string text = name + "\n\nId: " + opponentId + "\nKind: chat model for the turns and dialogs, decision model for the battles"
			+ "\nTurns: " + AiRouter::displayName(parts->first.toString()) + " (" + parts->first.toString() + ")"
			+ "\nBattles: " + AiRouter::displayName(parts->second.toString()) + " (" + parts->second.toString() + "), one decision per unit turn; when it is unsure, the chat model decides";
		std::lock_guard lock(state->mx);
		const AiRouter::ModelInfo * chatInfo = nullptr;
		const AiRouter::ModelInfo * decisionInfo = nullptr;
		for(const auto & model : state->models)
		{
			if(model.opponentId == parts->first.toString())
				chatInfo = &model;
			if(model.opponentId == parts->second.toString())
				decisionInfo = &model;
		}
		return text + costLines(estimateText({chatInfo, decisionInfo}), state->config.maxCostUsd());
	}

	if(id->isSubscription())
		return name + "\n\nId: " + opponentId + "\nKind: chat model through your own " + (id->cli() == "claude" ? "Claude Code" : "Codex")
			+ " sign-in on this computer\nBattles: VCMI's battle AI (a CLI call takes seconds)\nCost: calls count against your subscription's limits, "
			+ "not dollars; this game allows " + std::to_string(state->config.maxSubscriptionCalls()) + " calls for all subscription players together"
			+ "\n\n" + subscriptionNotice(id->cli());

	std::lock_guard lock(state->mx);
	std::string text = name + "\n\nId: " + opponentId + "\nKind: " + (id->kind() == AiRouter::ModelKind::DECISION ? "decision model (picks one of the listed options)" : "chat model (plans each turn with tools)")
		+ "\nBattles: " + battlesFor(state->config, id->kind());
	for(const auto & model : state->models)
	{
		if(model.opponentId != opponentId)
			continue;
		if(!model.provider.empty())
			text += "\nProvider: " + model.provider;
		if(model.contextWindow > 0)
			text += "\nContext window: " + std::to_string(model.contextWindow) + " tokens";
		if(model.inputCostPerToken > 0)
			text += "\nPrice per million tokens: " + price(model.inputCostPerToken) + " in, " + price(model.outputCostPerToken) + " out";
		if(!model.available)
			text += "\nUnavailable: " + model.unavailableReason;
		return text + costLines(estimateText({&model}), state->config.maxCostUsd()) + "\n\nGame state is sent to the AI router and the model's provider.";
	}
	if(state->loadedOnce)
		text += "\n\nThe AI router does not list this model now; the scripted fallback would play.";
	return text;
}

OpponentPickerWindow::OpponentPickerWindow(PlayerColor color, const std::vector<OpponentChoice> & choices, const std::string & current, const std::string & title, const std::string & description)
	: CObjectListWindow(
		[&]()
		{
			std::vector<std::string> labels;
			for(const auto & choice : choices)
				labels.push_back(choice.label);
			return labels;
		}(),
		nullptr, title, description,
		[color, choices](int index)
		{
			if(index < 0 || index >= static_cast<int>(choices.size()))
				return;
			const OpponentChoice & choice = choices[index];
			if(choice.refresh)
			{
				OpponentCatalog::get().ensureFresh(true);
				ENGINE->dispatchMainThread([color](){ OpponentPickerWindow::open(color, ""); });
				return;
			}
			if(!choice.selectable)
			{
				if(!choice.reason.empty())
					CRClickPopup::createAndPush(choice.reason);
				return;
			}
			if(AiRouter::usesSubscription(choice.id) && !settings["ai"]["modelOpponents"]["subscriptionNoticeAccepted"].Bool())
			{
				const std::string id = choice.id;
				auto parsed = AiRouter::OpponentId::parse(id);
				const std::string cli = parsed && parsed->compositeParts() ? parsed->compositeParts()->first.cli() : (parsed ? parsed->cli() : "claude");
				CInfoWindow::showYesNoDialog(subscriptionNotice(cli) + "\n\nUse it for this slot?", {}, [color, id]()
				{
					Settings accepted = settings.write["ai"]["modelOpponents"]["subscriptionNoticeAccepted"];
					accepted->Bool() = true;
					GAME->server().setPlayerOpponent(color, id);
				}, nullptr);
				return;
			}
			GAME->server().setPlayerOpponent(color, choice.id);
			remember(color, choice.id);
		},
		[&]()
		{
			for(size_t i = 0; i < choices.size(); ++i)
				if(choices[i].selectable && choices[i].id == current)
					return i;
			for(size_t i = 0; i < choices.size(); ++i)
				if(choices[i].selectable) // the default AI when none is set
					return i;
			return static_cast<size_t>(0);
		}(),
		std::vector<std::shared_ptr<IImage>>(), true)
	, color(color)
{
	onPopup = [choices](int index)
	{
		if(index < 0 || index >= static_cast<int>(choices.size()))
			return;
		const OpponentChoice & choice = choices[index];
		std::string text = choice.tooltip;
		if(text.empty() && !choice.id.empty())
			text = OpponentCatalog::get().describe(choice.id);
		if(!text.empty())
			CRClickPopup::createAndPush(text);
	};
}

void OpponentPickerWindow::open(PlayerColor color, const std::string & current)
{
	OpponentCatalog & catalog = OpponentCatalog::get();
	catalog.ensureFresh();
	catalog.setListener([]()
	{
		// A load finished: show the new list in an open picker
		for(const auto & window : ENGINE->windows().findWindows<OpponentPickerWindow>())
		{
			const PlayerColor pickerColor = window->getColor();
			window->close();
			OpponentPickerWindow::open(pickerColor, "");
		}
	});

	std::string selected = current;
	if(selected.empty() && GAME->server().si)
	{
		auto it = GAME->server().si->playerInfos.find(color);
		if(it != GAME->server().si->playerInfos.end())
			selected = it->second.opponent;
	}

	// One short line: the window shows it as a single label
	std::string description = catalog.routerStatus();
	const int age = catalog.ageSeconds();
	if(age >= 0 && !catalog.loading() && description.size() < 30)
		description += ", " + std::to_string(age) + " s ago";
	if(description.size() > 38)
		description = description.substr(0, 35) + "...";

	MetaString title;
	title.appendRawString("Who plays ");
	title.appendName(color);
	title.appendRawString("?");
	ENGINE->windows().createAndPushWindow<OpponentPickerWindow>(color, catalog.choices(selected), selected, title.toString(&GAME->translator()), description);
}

void OpponentPickerWindow::remember(PlayerColor color, const std::string & opponentId)
{
	if(AiRouter::usesSubscription(opponentId))
		return; // never preselected for a new game: picked by hand each time (W12)
	Settings last = settings.write["ai"]["modelOpponents"]["lastOpponents"];
	last[color.toString()].String() = opponentId;
}
