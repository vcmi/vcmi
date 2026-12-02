/*
 * AiCatalog.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "AiCatalog.h"

#include "AiConfig.h"

#ifdef ENABLE_LIBCURL
#include "DecisionClients.h"
#include "LiteLlmClient.h"
#include "../network/HttpClient.h"
#endif

namespace AiRouter
{
namespace
{
const std::vector<std::string> knownRouters = {
	"builtin", "external", "litellm", "litellm-decisions", "openai-decisions", "openrouter-decisions", "composite"
};

/// Decision models offered directly (no LiteLLM) when their provider key is set
const std::string DIRECT_OPENAI_MODEL = "gpt-6-luna";
const std::string DIRECT_OPENROUTER_MODEL = "typesafe/jev-1.14";
}

std::optional<OpponentId> OpponentId::parse(const std::string & id)
{
	auto colon = id.find(':');
	if(colon == std::string::npos || colon == 0 || colon + 1 >= id.size())
		return std::nullopt;
	OpponentId result;
	result.router = id.substr(0, colon);
	result.model = id.substr(colon + 1);
	if(!vstd::contains(knownRouters, result.router))
		return std::nullopt;
	if(result.isExternal())
	{
		for(char c : result.model)
			if(!std::isdigit(static_cast<unsigned char>(c)))
				return std::nullopt;
		int port = std::stoi(result.model.substr(0, 6));
		if(port <= 0 || port > 65535)
			return std::nullopt;
	}
	if(result.isComposite() && !result.compositeParts())
		return std::nullopt;
	return result;
}

std::optional<std::pair<OpponentId, OpponentId>> OpponentId::compositeParts() const
{
	if(!isComposite())
		return std::nullopt;
	// "<chat id>+<decision id>": the split where the left is a chat model and the right a decision model
	for(size_t plus = model.find('+'); plus != std::string::npos; plus = model.find('+', plus + 1))
	{
		auto strategy = parse(model.substr(0, plus));
		auto battles = parse(model.substr(plus + 1));
		if(strategy && battles && strategy->isModel() && !strategy->isComposite() && strategy->kind() == ModelKind::CHAT
			&& battles->isModel() && battles->kind() == ModelKind::DECISION)
			return std::make_pair(*strategy, *battles);
	}
	return std::nullopt;
}

std::string OpponentId::toString() const
{
	return router + ":" + model;
}

ModelKind OpponentId::kind() const
{
	return boost::algorithm::ends_with(router, "-decisions") ? ModelKind::DECISION : ModelKind::CHAT;
}

std::string displayName(const std::string & opponentId)
{
	if(opponentId.empty())
		return "Default AI";
	auto id = OpponentId::parse(opponentId);
	if(!id)
		return opponentId;
	if(id->isBuiltin())
		return id->model;
	if(id->isExternal())
		return "External bot (port " + id->model + ")";
	if(auto parts = id->compositeParts())
		return displayName(parts->first.toString()) + " + " + displayName(parts->second.toString());

	std::string name = id->model;
	auto slash = name.rfind('/');
	if(slash != std::string::npos)
		name = name.substr(slash + 1);
	for(const std::string prefix : {"global.anthropic.", "us.anthropic.", "eu.anthropic.", "apac.anthropic.", "anthropic.", "openai.", "~"})
		if(boost::algorithm::starts_with(name, prefix))
			name = name.substr(prefix.size());
	if(boost::algorithm::ends_with(name, "-latest"))
		name.resize(name.size() - 7);

	// Words capitalised, version numbers joined with dots: claude-opus-5-5 -> Claude Opus 5.5
	std::vector<std::string> parts;
	boost::split(parts, name, boost::is_any_of("-_ "), boost::token_compress_on);
	std::string result;
	bool lastWasNumber = false;
	for(auto & part : parts)
	{
		if(part.empty())
			continue;
		const bool number = std::all_of(part.begin(), part.end(), [](char c){ return std::isdigit(static_cast<unsigned char>(c)) || c == '.'; });
		if(number && lastWasNumber)
			result += "." + part;
		else
		{
			if(part == "gpt" || part == "ai")
				boost::algorithm::to_upper(part);
			else
				part[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(part[0])));
			result += (result.empty() ? "" : " ") + part;
		}
		lastWasNumber = number;
	}
	return result.empty() ? opponentId : result;
}

#ifdef ENABLE_LIBCURL

Catalog Catalog::build(const AiConfig & config, const HttpClient & http)
{
	Catalog catalog;
	catalog.routerConfigured = !config.routerUrl().empty();
	if(catalog.routerConfigured)
	{
		LiteLlmClient client(http, config.routerUrl(), config.routerKey());
		auto started = std::chrono::steady_clock::now();
		catalog.routerOk = client.listModelInfo(catalog.models, catalog.routerError, std::min(config.callTimeout(), std::chrono::milliseconds(20000)));
		catalog.routerLatency = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
	}

	auto addDirect = [&](const std::string & router, const std::string & model, const std::string & provider)
	{
		ModelInfo info;
		info.router = router;
		info.model = model;
		info.opponentId = router + ":" + model;
		info.kind = ModelKind::DECISION;
		info.provider = provider;
		catalog.models.push_back(info);
	};
	if(!config.openAiKey().empty())
		addDirect("openai-decisions", DIRECT_OPENAI_MODEL, "openai");
	if(!config.openRouterKey().empty())
		addDirect("openrouter-decisions", DIRECT_OPENROUTER_MODEL, "typesafe");
	return catalog;
}

const ModelInfo * Catalog::find(const std::string & opponentId) const
{
	for(const auto & model : models)
		if(model.opponentId == opponentId)
			return &model;
	return nullptr;
}

ModelClients::ModelClients() = default;
ModelClients::~ModelClients() = default;
ModelClients::ModelClients(ModelClients &&) noexcept = default;
ModelClients & ModelClients::operator=(ModelClients &&) noexcept = default;

bool ModelClients::create(const OpponentId & id, const AiConfig & config, const HttpClient & http, ModelClients & result, std::string & error)
{
	result = ModelClients();
	result.model = id.model;
	if(id.router == "litellm" || id.router == "litellm-decisions")
	{
		if(config.routerUrl().empty())
		{
			error = "no AI router configured (VCMI_AI_ROUTER_URL)";
			return false;
		}
		if(id.router == "litellm")
			result.chat = std::make_unique<LiteLlmClient>(http, config.routerUrl(), config.routerKey());
		else
			result.decision = std::make_unique<OpenAiDecisionsClient>(http, config.routerUrl(), config.routerKey());
		return true;
	}
	if(id.router == "openai-decisions")
	{
		if(config.openAiKey().empty())
		{
			error = "OPENAI_API_KEY is missing";
			return false;
		}
		result.decision = std::make_unique<OpenAiDecisionsClient>(http, config.get("VCMI_AI_OPENAI_BASE_URL"), config.openAiKey());
		return true;
	}
	if(id.router == "openrouter-decisions")
	{
		if(config.openRouterKey().empty())
		{
			error = "OPENROUTER_API_KEY is missing";
			return false;
		}
		result.decision = std::make_unique<OpenRouterDecisionsClient>(http, config.get("VCMI_AI_OPENROUTER_BASE_URL"), config.openRouterKey());
		return true;
	}
	error = "'" + id.toString() + "' is not a model opponent";
	return false;
}

#endif
}

namespace AiRouter
{
int runAiCheck(std::ostream & out)
{
	AiConfig config = AiConfig::load();
	out << "AI opponents configuration (precedence: flag > env > env file > settings > default)\n";
	out << "Env file: " << config.envFile().string() << (config.envFileLoaded() ? " (loaded)" : " (not found)") << "\n";
	for(const auto & line : config.describe())
		out << "  " << line << "\n";
	if(!config.warnings().empty())
	{
		out << "Warnings:\n";
		for(const auto & warning : config.warnings())
			out << "  - " << warning << "\n";
	}

#ifdef ENABLE_LIBCURL
	HttpClient http;
	Catalog catalog = Catalog::build(config, http);
	if(!catalog.routerConfigured)
		out << "Router: not configured (set VCMI_AI_ROUTER_URL or --ai-router-url)\n";
	else if(catalog.routerOk)
		out << "Router: " << redactUrl(config.routerUrl()) << ": OK (" << catalog.routerLatency.count() << " ms)\n";
	else
		out << "Router: " << redactUrl(config.routerUrl()) << ": FAILED: " << catalog.routerError << "\n";

	out << "Catalog: " << catalog.models.size() << " model" << (catalog.models.size() == 1 ? "" : "s") << "\n";
	for(const auto & model : catalog.models)
	{
		std::string id = model.opponentId;
		id.resize(std::max<size_t>(id.size(), 44), ' ');
		out << "  " << id << " " << toString(model.kind);
		if(model.kind == ModelKind::CHAT)
			out << (model.supportsTools ? "  tools" : "  no-tools");
		if(model.contextWindow > 0)
			out << "  ctx " << model.contextWindow;
		if(model.inputCostPerToken > 0 || model.outputCostPerToken > 0)
		{
			std::ostringstream price;
			price << std::fixed << std::setprecision(2) << "  $" << model.inputCostPerToken * 1e6 << "/$" << model.outputCostPerToken * 1e6 << " per M tokens";
			out << price.str();
		}
		out << (model.available ? "" : "  UNAVAILABLE: " + model.unavailableReason) << "\n";
	}
	out.flush();
	return catalog.routerConfigured && !catalog.routerOk ? 1 : 0;
#else
	out << "Router: this build has no libcurl, model opponents are not available\n";
	out.flush();
	return 1;
#endif
}
}
