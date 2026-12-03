/*
 * DirectChatClients.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "DirectChatClients.h"

#ifdef ENABLE_LIBCURL

#include "AiHttp.h"
#include "../filesystem/Filesystem.h"
#include "../network/HttpClient.h"

#include <regex>

namespace AiRouter
{
namespace
{
constexpr double PER_MILLION = 1e-6;
/// Smallest context window a chat model needs for a turn plan (as for LiteLLM models)
constexpr int64_t MIN_CONTEXT_WINDOW = 64000;
/// Without a price the game's cap could not count the model's calls
const std::string UNKNOWN_PRICE = "price unknown (not in config/ai/prices.json), so the game's AI budget could not apply";

const JsonNode & priceTable()
{
	static const JsonNode table = []()
	{
		const JsonPath path = JsonPath::builtin("config/ai/prices");
		if(!CResourceHandler::get() || !CResourceHandler::get()->existsResource(path))
		{
			logGlobal->warn("AI: config/ai/prices.json is missing; direct providers' costs are not estimated");
			return JsonNode();
		}
		return JsonNode(path);
	}();
	return table;
}

double perToken(const JsonNode & entry, const std::string & field)
{
	return numberOf(entry[field]) * PER_MILLION;
}

/// "Anthropic: 429 rate_limit_error ..." style errors; rate limits and used-up credits mark the response
void fail(ChatResponse & result, const std::string & what, const HttpResponse & response)
{
	result.error = what + ": " + describeFailure(response);
	result.outOfCredits = isOutOfCredits(response);
	result.rateLimited = response.status == 429 && !result.outOfCredits;
}

/// OpenAI-format content as plain text (a string, or an array of {"type": "text", "text"} parts)
std::string textOf(const JsonNode & content)
{
	if(content.isString())
		return content.String();
	std::string text;
	for(const auto & part : content.Vector())
		if(part["text"].isString())
			text += part["text"].String();
	return text;
}
}

double TokenPrices::cost(const Usage & usage, int64_t cacheWriteTokens) const
{
	const int64_t cached = usage.cachedInputTokens;
	const int64_t uncached = std::max<int64_t>(0, usage.inputTokens - cached - cacheWriteTokens);
	const double readPrice = cacheRead > 0 ? cacheRead : input;
	const double writePrice = cacheWrite > 0 ? cacheWrite : input;
	return uncached * input + cached * readPrice + cacheWriteTokens * writePrice + usage.outputTokens * output;
}

TokenPrices bundledPrices(const std::string & provider, const std::string & model)
{
	TokenPrices result;
	size_t bestLength = 0;
	// the key itself, or a dated snapshot of it: "gpt-4o-2024-08-06" is gpt-4o, but "gpt-5.4-mini" is not gpt-5
	static const std::regex snapshot(R"(^-(\d{4}-?\d{2}-?\d{2}|\d{8}|latest)$)");
	for(const auto & [key, entry] : priceTable()[provider].Struct())
	{
		if(!boost::algorithm::starts_with(model, key) || key.size() <= bestLength)
			continue;
		const std::string rest = model.substr(key.size());
		if(!rest.empty() && !std::regex_match(rest, snapshot))
			continue;
		bestLength = key.size();
		result.input = perToken(entry, "input");
		result.output = perToken(entry, "output");
		result.cacheWrite = perToken(entry, "cacheWrite");
		result.cacheRead = perToken(entry, "cacheRead");
	}
	return result;
}

bool parseChatCompletion(const JsonNode & reply, ChatResponse & result)
{
	if(!reply["choices"].isVector() || reply["choices"].Vector().empty())
	{
		result.error = "no choices in the response";
		return false;
	}
	const JsonNode & choice = reply["choices"].Vector().front();
	result.message = choice["message"];
	result.finishReason = choice["finish_reason"].isString() ? choice["finish_reason"].String() : "";
	const JsonNode & message = choice["message"];
	if(message["content"].isString())
		result.content = message["content"].String();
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
	return true;
}

// ---------------------------------------------------------------------------
// Anthropic

AnthropicChatClient::AnthropicChatClient(const HttpClient & http, const std::string & baseUrl, const std::string & key)
	: http(http)
	, baseUrl(normaliseBaseUrl(baseUrl))
	, key(key)
{
}

JsonNode AnthropicChatClient::buildBody(const ChatRequest & request, bool cache)
{
	JsonNode body;
	body["model"].String() = request.model;
	body["max_tokens"].Integer() = (request.maxTokens > 0 ? request.maxTokens : 4000) + THINKING_HEADROOM_TOKENS;
	if(!request.effort.empty())
		body["output_config"]["effort"].String() = request.effort;

	std::string system;
	body["messages"].Vector();
	for(const auto & message : request.messages.Vector())
	{
		const std::string & role = message["role"].String();
		if(role == "system")
		{
			system += (system.empty() ? "" : "\n\n") + textOf(message["content"]);
			continue;
		}
		JsonNode converted;
		if(role == "tool")
		{
			converted["role"].String() = "user";
			JsonNode block;
			block["type"].String() = "tool_result";
			block["tool_use_id"].String() = message["tool_call_id"].String();
			block["content"].String() = textOf(message["content"]);
			converted["content"].Vector().push_back(block);
		}
		else if(role == "assistant" && !message["tool_calls"].Vector().empty())
		{
			converted["role"].String() = "assistant";
			if(!textOf(message["content"]).empty())
			{
				JsonNode text;
				text["type"].String() = "text";
				text["text"].String() = textOf(message["content"]);
				converted["content"].Vector().push_back(text);
			}
			for(const auto & call : message["tool_calls"].Vector())
			{
				JsonNode block;
				block["type"].String() = "tool_use";
				block["id"].String() = call["id"].String();
				block["name"].String() = call["function"]["name"].String();
				std::string ignored;
				if(!call["function"]["arguments"].isString() || !parseJson(call["function"]["arguments"].String(), block["input"], ignored))
					block["input"].Struct();
				converted["content"].Vector().push_back(block);
			}
		}
		else
		{
			converted["role"].String() = role == "assistant" ? "assistant" : "user";
			converted["content"].String() = textOf(message["content"]);
		}
		body["messages"].Vector().push_back(converted);
	}

	if(!system.empty())
	{
		// Rendered after the tools: a cache entry is reused only while the tools stay the same
		JsonNode block;
		block["type"].String() = "text";
		block["text"].String() = system;
		if(cache)
			block["cache_control"]["type"].String() = "ephemeral";
		body["system"].Vector().push_back(block);
	}

	for(const auto & tool : request.tools.Vector())
	{
		JsonNode converted;
		converted["name"].String() = tool["function"]["name"].String();
		converted["description"].String() = tool["function"]["description"].String();
		converted["input_schema"] = tool["function"]["parameters"];
		if(converted["input_schema"].isNull())
			converted["input_schema"]["type"].String() = "object";
		body["tools"].Vector().push_back(converted);
	}
	if(!request.tools.Vector().empty())
	{
		// "required" and named tools are refused by current models (forced tool use); the prompts ask for tool calls
		body["tool_choice"]["type"].String() = request.toolChoice == "none" ? "none" : "auto";
	}
	return body;
}

ChatResponse AnthropicChatClient::parseReply(const JsonNode & reply, const std::string & model)
{
	ChatResponse result;
	const JsonNode & usage = reply["usage"];
	const auto uncached = static_cast<int64_t>(numberOf(usage["input_tokens"]));
	const auto cacheWrite = static_cast<int64_t>(numberOf(usage["cache_creation_input_tokens"]));
	const auto cacheRead = static_cast<int64_t>(numberOf(usage["cache_read_input_tokens"]));
	result.usage.inputTokens = uncached + cacheWrite + cacheRead;
	result.usage.cachedInputTokens = cacheRead;
	result.usage.outputTokens = static_cast<int64_t>(numberOf(usage["output_tokens"]));
	result.usage.costUsd = bundledPrices("anthropic", model).cost(result.usage, cacheWrite);
	result.usage.costReported = false;

	result.finishReason = reply["stop_reason"].isString() ? reply["stop_reason"].String() : "";
	if(result.finishReason == "refusal")
	{
		result.error = "the model declined to answer";
		return result;
	}

	// The assistant message in OpenAI format, as callers expect
	result.message["role"].String() = "assistant";
	int index = 0;
	for(const auto & block : reply["content"].Vector())
	{
		const std::string & type = block["type"].String();
		if(type == "text")
			result.content += block["text"].String();
		else if(type == "tool_use")
		{
			ToolCall call;
			call.id = block["id"].isString() ? block["id"].String() : "toolu_" + std::to_string(++index);
			call.name = block["name"].String();
			call.arguments = block["input"];
			call.rawArguments = block["input"].toCompactString();
			result.toolCalls.push_back(call);

			JsonNode openAiCall;
			openAiCall["id"].String() = call.id;
			openAiCall["type"].String() = "function";
			openAiCall["function"]["name"].String() = call.name;
			openAiCall["function"]["arguments"].String() = call.rawArguments;
			result.message["tool_calls"].Vector().push_back(openAiCall);
		}
		// thinking blocks are not needed: each call starts a new conversation
	}
	result.message["content"].String() = result.content;
	result.ok = true;
	return result;
}

bool AnthropicChatClient::prefixRepeats(const JsonNode & body) const
{
	const size_t hash = std::hash<std::string>()(body["tools"].toCompactString() + body["system"].toCompactString());
	std::lock_guard lock(prefixMutex);
	if(seenPrefixes.size() > 1000)
		seenPrefixes.clear();
	return !seenPrefixes.insert(hash).second;
}

ChatResponse AnthropicChatClient::chat(const ChatRequest & chatRequest) const
{
	const bool cache = prefixRepeats(buildBody(chatRequest, false));
	HttpRequest request = HttpRequest::postJson(baseUrl + "/v1/messages", buildBody(chatRequest, cache).toCompactString());
	request.headers.emplace_back("x-api-key", key);
	request.headers.emplace_back("anthropic-version", API_VERSION);
	request.timeout = chatRequest.timeout;
	request.cancellation = chatRequest.cancellation;

	const auto started = std::chrono::steady_clock::now();
	HttpResponse response = http.perform(request);
	const auto latency = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);

	ChatResponse result;
	if(!response.ok())
	{
		fail(result, "POST /v1/messages", response);
		result.httpStatus = response.status;
		result.latency = latency;
		return result;
	}
	JsonNode reply;
	if(!parseJson(response.body, reply, result.error))
	{
		result.httpStatus = response.status;
		result.latency = latency;
		return result;
	}
	result = parseReply(reply, chatRequest.model);
	result.httpStatus = response.status;
	result.latency = latency;
	return result;
}

bool AnthropicChatClient::listModelInfo(std::vector<ModelInfo> & models, std::string & error, std::chrono::milliseconds timeout) const
{
	std::string after;
	for(int page = 0; page < 10; ++page)
	{
		HttpRequest request;
		request.url = baseUrl + "/v1/models?limit=100" + (after.empty() ? "" : "&after_id=" + after);
		request.headers.emplace_back("x-api-key", key);
		request.headers.emplace_back("anthropic-version", API_VERSION);
		request.timeout = timeout;
		HttpResponse response = http.perform(request);
		if(!response.ok())
		{
			error = "GET /v1/models: " + describeFailure(response);
			return false;
		}
		JsonNode reply;
		if(!parseJson(response.body, reply, error))
			return false;
		for(const auto & entry : reply["data"].Vector())
		{
			ModelInfo model;
			model.router = "anthropic";
			model.model = entry["id"].String();
			model.opponentId = "anthropic:" + model.model;
			model.provider = "Anthropic (your key)";
			model.kind = ModelKind::CHAT;
			model.supportsTools = true;
			model.contextWindow = static_cast<int64_t>(numberOf(entry["max_input_tokens"]));
			const TokenPrices prices = bundledPrices("anthropic", model.model);
			model.inputCostPerToken = prices.input;
			model.outputCostPerToken = prices.output;
			if(!prices.known())
			{
				model.available = false;
				model.unavailableReason = UNKNOWN_PRICE;
			}
			else if(model.contextWindow > 0 && model.contextWindow < MIN_CONTEXT_WINDOW)
			{
				model.available = false;
				model.unavailableReason = "context window too small (" + std::to_string(model.contextWindow) + " tokens)";
			}
			models.push_back(model);
		}
		if(!reply["has_more"].Bool() || !reply["last_id"].isString())
			break;
		after = reply["last_id"].String();
	}
	return true;
}

// ---------------------------------------------------------------------------
// OpenAI and OpenRouter

OpenAiChatClient::OpenAiChatClient(const HttpClient & http, const std::string & provider, const std::string & baseUrl, const std::string & key)
	: http(http)
	, provider(provider)
	, baseUrl(normaliseBaseUrl(baseUrl))
	, key(key)
{
}

bool OpenAiChatClient::isOpenAiChatModel(const std::string & id)
{
	static const std::vector<std::string> prefixes = {"gpt-", "o1", "o3", "o4", "chatgpt-"};
	static const std::vector<std::string> excluded = {"audio", "realtime", "tts", "transcribe", "image", "search", "embedding", "instruct", "codex"};
	bool chat = false;
	for(const auto & prefix : prefixes)
		chat = chat || boost::algorithm::starts_with(id, prefix);
	for(const auto & word : excluded)
		chat = chat && id.find(word) == std::string::npos;
	return chat;
}

ChatResponse OpenAiChatClient::chat(const ChatRequest & chatRequest) const
{
	JsonNode body;
	body["model"].String() = chatRequest.model;
	body["messages"] = chatRequest.messages;
	if(!chatRequest.tools.Vector().empty())
	{
		body["tools"] = chatRequest.tools;
		if(!chatRequest.toolChoice.empty())
			body["tool_choice"].String() = chatRequest.toolChoice;
	}
	if(chatRequest.maxTokens > 0)
		body[provider == "openai" ? "max_completion_tokens" : "max_tokens"].Integer() = chatRequest.maxTokens;
	if(!chatRequest.effort.empty() && provider == "openrouter")
		body["reasoning"]["effort"].String() = chatRequest.effort;
	else if(!chatRequest.effort.empty())
		body["reasoning_effort"].String() = chatRequest.effort;
	if(provider == "openrouter")
		body["usage"]["include"].Bool() = true; // OpenRouter then reports the call's cost

	HttpRequest request = HttpRequest::postJson(baseUrl + "/v1/chat/completions", body.toCompactString());
	addBearer(request, key);
	request.timeout = chatRequest.timeout;
	request.cancellation = chatRequest.cancellation;

	ChatResponse result;
	const auto started = std::chrono::steady_clock::now();
	HttpResponse response = http.perform(request);
	result.latency = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
	result.httpStatus = response.status;
	if(!response.ok())
	{
		fail(result, "POST /v1/chat/completions", response);
		return result;
	}
	JsonNode reply;
	if(!parseJson(response.body, reply, result.error))
		return result;

	const JsonNode & usage = reply["usage"];
	result.usage.inputTokens = static_cast<int64_t>(numberOf(usage["prompt_tokens"]));
	result.usage.outputTokens = static_cast<int64_t>(numberOf(usage["completion_tokens"]));
	result.usage.cachedInputTokens = static_cast<int64_t>(numberOf(usage["prompt_tokens_details"]["cached_tokens"]));
	if(usage["cost"].isNumber())
	{
		result.usage.costUsd = usage["cost"].Float();
		result.usage.costReported = true;
	}
	else
	{
		TokenPrices known;
		{
			std::lock_guard lock(pricesMutex);
			auto it = prices.find(chatRequest.model);
			if(it != prices.end())
				known = it->second;
		}
		if(!known.known())
			known = bundledPrices(provider, chatRequest.model);
		result.usage.costUsd = known.cost(result.usage);
	}

	if(!parseChatCompletion(reply, result))
	{
		result.error = "POST /v1/chat/completions: " + result.error;
		return result;
	}
	result.ok = true;
	return result;
}

bool OpenAiChatClient::listModelInfo(std::vector<ModelInfo> & models, std::string & error, std::chrono::milliseconds timeout) const
{
	HttpRequest request;
	request.url = baseUrl + "/v1/models";
	addBearer(request, key);
	request.timeout = timeout;
	HttpResponse response = http.perform(request);
	if(!response.ok())
	{
		error = "GET /v1/models: " + describeFailure(response);
		return false;
	}
	JsonNode reply;
	if(!parseJson(response.body, reply, error))
		return false;

	for(const auto & entry : reply["data"].Vector())
	{
		ModelInfo model;
		model.router = provider;
		model.model = entry["id"].String();
		model.opponentId = provider + ":" + model.model;
		model.kind = ModelKind::CHAT;
		if(provider == "openai")
		{
			if(!isOpenAiChatModel(model.model))
				continue;
			model.provider = "OpenAI (your key)";
			model.supportsTools = true;
			const TokenPrices prices = bundledPrices("openai", model.model);
			model.inputCostPerToken = prices.input;
			model.outputCostPerToken = prices.output;
			if(!prices.known())
			{
				model.available = false;
				model.unavailableReason = UNKNOWN_PRICE;
			}
		}
		else
		{
			// OpenRouter: "anthropic/claude-haiku-5-5"; prices per token as strings; tool support in supported_parameters
			model.provider = "OpenRouter (your key)";
			model.contextWindow = static_cast<int64_t>(numberOf(entry["context_length"]));
			model.inputCostPerToken = numberOf(entry["pricing"]["prompt"]);
			model.outputCostPerToken = numberOf(entry["pricing"]["completion"]);
			for(const auto & parameter : entry["supported_parameters"].Vector())
				model.supportsTools = model.supportsTools || parameter.String() == "tools";
			if(model.inputCostPerToken > 0 || model.outputCostPerToken > 0)
			{
				std::lock_guard lock(pricesMutex);
				TokenPrices & known = prices[model.model];
				known.input = model.inputCostPerToken;
				known.output = model.outputCostPerToken;
			}
		}
		if(!model.available)
			; // the price check above already said why
		else if(!model.supportsTools)
		{
			model.available = false;
			model.unavailableReason = "no tool calling";
		}
		else if(model.contextWindow > 0 && model.contextWindow < MIN_CONTEXT_WINDOW)
		{
			model.available = false;
			model.unavailableReason = "context window too small (" + std::to_string(model.contextWindow) + " tokens)";
		}
		models.push_back(model);
	}
	return true;
}
}

#endif
