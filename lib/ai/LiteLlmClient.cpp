/*
 * LiteLlmClient.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "LiteLlmClient.h"

#ifdef ENABLE_LIBCURL

#include "AiHttp.h"
#include "../network/HttpClient.h"

namespace AiRouter
{
namespace
{
/// Below this context window a chat model can't hold a game observation and its tools
constexpr int64_t MIN_CONTEXT_WINDOW = 64000;

/// Flat capability fields of one model, from /model_group/info or the model_info of /model/info
JsonNode flatInfo(const JsonNode & entry)
{
	if(entry["model_info"].isStruct())
	{
		JsonNode result = entry["model_info"];
		if(result["litellm_provider"].isString() && !result["providers"].isVector())
			result["providers"].Vector().push_back(result["litellm_provider"]);
		return result;
	}
	return entry;
}
}

LiteLlmClient::LiteLlmClient(const HttpClient & http, const std::string & baseUrl, const std::string & key)
	: http(http)
	, baseUrl(normaliseBaseUrl(baseUrl))
	, key(key)
{
}

void LiteLlmClient::setPrices(const std::string & model, double inputPerToken, double outputPerToken)
{
	std::lock_guard lock(pricesMutex);
	prices[model] = {inputPerToken, outputPerToken};
}

bool LiteLlmClient::listModels(std::vector<std::string> & models, std::string & error, std::chrono::milliseconds timeout) const
{
	HttpRequest request = HttpRequest::get(baseUrl + "/v1/models");
	addBearer(request, key);
	request.timeout = timeout;
	HttpResponse response = http.perform(request);
	if(!response.ok())
	{
		error = "GET /v1/models: " + describeFailure(response);
		return false;
	}
	JsonNode body;
	if(!parseJson(response.body, body, error))
		return false;
	if(!body["data"].isVector())
	{
		error = "GET /v1/models: no 'data' list in the response";
		return false;
	}
	models.clear();
	for(const auto & entry : body["data"].Vector())
		if(entry["id"].isString())
			models.push_back(entry["id"].String());
	return true;
}

bool LiteLlmClient::listModelInfo(std::vector<ModelInfo> & models, std::string & error, std::chrono::milliseconds timeout) const
{
	std::vector<std::string> ids;
	if(!listModels(ids, error, timeout))
		return false;

	// Capabilities: /model_group/info (flat fields), or /model/info (fields under model_info) on older proxies
	std::map<std::string, JsonNode> infos;
	for(const std::string & path : {std::string("/model_group/info"), std::string("/model/info")})
	{
		HttpRequest request = HttpRequest::get(baseUrl + path);
		addBearer(request, key);
		request.timeout = timeout;
		HttpResponse response = http.perform(request);
		JsonNode body;
		std::string parseError;
		if(!response.ok() || !parseJson(response.body, body, parseError) || !body["data"].isVector())
			continue;
		for(const auto & entry : body["data"].Vector())
		{
			std::string name = entry["model_group"].isString() ? entry["model_group"].String() : entry["model_name"].String();
			if(!name.empty() && !infos.count(name))
				infos[name] = flatInfo(entry);
		}
		break;
	}

	models.clear();
	for(const auto & id : ids)
	{
		const JsonNode & info = infos.count(id) ? infos.at(id) : JsonNode();
		const std::string mode = info["mode"].isString() ? info["mode"].String() : "chat";

		ModelInfo model;
		model.model = id;
		if(mode == "decisions" || mode == "evaluation")
		{
			model.kind = ModelKind::DECISION;
			model.router = "litellm-decisions";
		}
		else if(mode == "chat" || mode == "responses")
		{
			model.kind = ModelKind::CHAT;
			model.router = "litellm";
		}
		else
			continue; // embeddings, images, audio, ...

		model.opponentId = model.router + ":" + id;
		if(info["providers"].isVector() && !info["providers"].Vector().empty())
			model.provider = info["providers"].Vector().front().String();
		else if(auto slash = id.find('/'); slash != std::string::npos)
			model.provider = id.substr(0, slash);

		model.contextWindow = static_cast<int64_t>(numberOf(info["max_input_tokens"], numberOf(info["max_tokens"])));
		model.inputCostPerToken = numberOf(info["input_cost_per_token"]);
		model.outputCostPerToken = numberOf(info["output_cost_per_token"]);

		if(model.kind == ModelKind::CHAT)
		{
			// /model_group/info reports supports_function_calling = false for models LiteLLM has no data on
			// (mode and context window empty), so false alone doesn't rule a model out. The OpenAI params
			// the proxy accepts for the model are the better evidence when it lists them.
			const JsonNode & tools = info["supports_function_calling"];
			const JsonNode & params = info["supported_openai_params"];
			if(tools.isBool() && tools.Bool())
				model.supportsTools = true;
			else if(params.isVector() && !params.Vector().empty())
				model.supportsTools = vstd::contains(params.Vector(), JsonNode("tools"));
			else if(info["mode"].isNull())
				model.supportsTools = true; // nothing known: let the user try it
			else
				model.supportsTools = !tools.isBool() || tools.Bool();
			if(!model.supportsTools)
			{
				model.available = false;
				model.unavailableReason = "no tool calling";
			}
			else if(model.contextWindow > 0 && model.contextWindow < MIN_CONTEXT_WINDOW)
			{
				model.available = false;
				model.unavailableReason = "context window too small (" + std::to_string(model.contextWindow) + " tokens)";
			}
		}

		if(model.inputCostPerToken > 0 || model.outputCostPerToken > 0)
		{
			std::lock_guard lock(pricesMutex);
			prices[id] = {model.inputCostPerToken, model.outputCostPerToken};
		}
		models.push_back(model);
	}
	return true;
}

ChatResponse LiteLlmClient::chat(const ChatRequest & chatRequest) const
{
	ChatResponse result;

	JsonNode body;
	body["model"].String() = chatRequest.model;
	body["messages"] = chatRequest.messages;
	if(chatRequest.tools.isVector() && !chatRequest.tools.Vector().empty())
	{
		body["tools"] = chatRequest.tools;
		if(!chatRequest.toolChoice.empty())
			body["tool_choice"].String() = chatRequest.toolChoice;
	}
	if(chatRequest.maxTokens > 0)
		body["max_tokens"].Integer() = chatRequest.maxTokens;

	HttpRequest request = HttpRequest::postJson(baseUrl + "/v1/chat/completions", body.toCompactString());
	addBearer(request, key);
	request.timeout = chatRequest.timeout;
	request.cancellation = chatRequest.cancellation;

	auto started = std::chrono::steady_clock::now();
	HttpResponse response = http.perform(request);
	result.latency = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
	result.httpStatus = response.status;
	if(!response.ok())
	{
		result.error = "POST /v1/chat/completions: " + describeFailure(response);
		return result;
	}

	JsonNode reply;
	if(!parseJson(response.body, reply, result.error))
		return result;

	const JsonNode & usage = reply["usage"];
	result.usage.inputTokens = static_cast<int64_t>(numberOf(usage["prompt_tokens"]));
	result.usage.outputTokens = static_cast<int64_t>(numberOf(usage["completion_tokens"]));
	result.usage.cachedInputTokens = static_cast<int64_t>(numberOf(usage["prompt_tokens_details"]["cached_tokens"]));

	const std::string reportedCost = response.header("x-litellm-response-cost");
	if(!reportedCost.empty())
	{
		try
		{
			result.usage.costUsd = std::stod(reportedCost);
			result.usage.costReported = true;
		}
		catch(const std::exception &)
		{
		}
	}
	if(!result.usage.costReported)
	{
		std::lock_guard lock(pricesMutex);
		auto it = prices.find(chatRequest.model);
		if(it != prices.end())
			result.usage.costUsd = result.usage.inputTokens * it->second.first + result.usage.outputTokens * it->second.second;
	}

	if(!reply["choices"].isVector() || reply["choices"].Vector().empty())
	{
		result.error = "POST /v1/chat/completions: no choices in the response";
		return result;
	}
	const JsonNode & choice = reply["choices"].Vector().front();
	result.message = choice["message"];
	result.finishReason = choice["finish_reason"].isString() ? choice["finish_reason"].String() : "";
	if(std::as_const(result.message)["content"].isString())
		result.content = std::as_const(result.message)["content"].String();

	const JsonNode & message = result.message;
	for(const auto & call : message["tool_calls"].Vector())
	{
		ToolCall toolCall;
		toolCall.id = call["id"].String();
		toolCall.name = call["function"]["name"].String();
		const JsonNode & arguments = call["function"]["arguments"];
		if(arguments.isString())
		{
			toolCall.rawArguments = arguments.String();
			std::string ignored;
			if(!parseJson(toolCall.rawArguments, toolCall.arguments, ignored))
				toolCall.arguments = JsonNode();
		}
		else if(arguments.isStruct())
		{
			toolCall.arguments = arguments;
			toolCall.rawArguments = arguments.toCompactString();
		}
		result.toolCalls.push_back(toolCall);
	}

	result.ok = true;
	return result;
}
}

#endif
