/*
 * DirectChatClients.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#ifdef ENABLE_LIBCURL

#include "AiTypes.h"

class HttpClient;

/// Chat models reached directly with a provider key, without a LiteLLM proxy (W13 in
/// docs/ai/PLAN-ai-opponents.md). Opponent ids anthropic:<model>, openai:<model>, openrouter:<model>.
namespace AiRouter
{
/// Prices per token from config/ai/prices.json, for providers that report no cost
struct DLL_LINKAGE TokenPrices
{
	double input = 0;
	double output = 0;
	double cacheWrite = 0; ///< tokens written to a prompt cache (Anthropic)
	double cacheRead = 0; ///< tokens served from a prompt cache

	bool known() const { return input > 0 || output > 0; }
	/// Cost of a call; cached tokens are part of inputTokens
	double cost(const Usage & usage, int64_t cacheWriteTokens = 0) const;
};

/// The price of a provider's model: the entry whose key is the longest prefix of the model id
DLL_LINKAGE TokenPrices bundledPrices(const std::string & provider, const std::string & model);

/// Anthropic's Messages API (POST /v1/messages, GET /v1/models). Requests in OpenAI format are
/// converted: system messages become the system prompt (marked for prompt caching when the same
/// tools and system prompt were sent before), tools become
/// Anthropic tools, tool_use blocks come back as tool calls. Forced tool choice is sent as "auto",
/// because current models refuse forced tool use; the prompts ask for a tool call anyway.
class DLL_LINKAGE AnthropicChatClient : public IChatClient
{
	const HttpClient & http;
	std::string baseUrl;
	std::string key;

	mutable std::mutex prefixMutex;
	mutable std::set<size_t> seenPrefixes; ///< hashes of tools + system prompts sent before
	/// Whether this tools + system prefix was sent before. A cache write costs 1.25 times the input
	/// price, so only prefixes that repeat are marked; turn plans change their tools every call.
	bool prefixRepeats(const JsonNode & body) const;

public:
	static constexpr const char * API_VERSION = "2026-10-21";
	/// Room for the model's thinking on top of the caller's max_tokens (thinking is on by default)
	static constexpr int THINKING_HEADROOM_TOKENS = 8000;

	AnthropicChatClient(const HttpClient & http, const std::string & baseUrl, const std::string & key);

	ChatResponse chat(const ChatRequest & request) const override;
	bool listModelInfo(std::vector<ModelInfo> & models, std::string & error, std::chrono::milliseconds timeout) const override;

	/// The request body for a chat request; cache marks the system prompt for prompt caching
	static JsonNode buildBody(const ChatRequest & request, bool cache);
	/// Parses a Messages API reply; costs from the bundled prices
	static ChatResponse parseReply(const JsonNode & reply, const std::string & model);
};

/// OpenAI's Chat Completions API (provider "openai", https://api.openai.com) and OpenRouter's
/// OpenAI-compatible API (provider "openrouter", https://openrouter.ai/api): POST /v1/chat/completions,
/// GET /v1/models. OpenRouter reports each call's cost and each model's prices; OpenAI's costs are
/// estimated from the bundled prices.
class DLL_LINKAGE OpenAiChatClient : public IChatClient
{
	const HttpClient & http;
	std::string provider;
	std::string baseUrl;
	std::string key;

	mutable std::mutex pricesMutex;
	mutable std::map<std::string, TokenPrices> prices; ///< OpenRouter: from its model list

public:
	OpenAiChatClient(const HttpClient & http, const std::string & provider, const std::string & baseUrl, const std::string & key);

	ChatResponse chat(const ChatRequest & request) const override;
	bool listModelInfo(std::vector<ModelInfo> & models, std::string & error, std::chrono::milliseconds timeout) const override;

	/// Whether an OpenAI model id is a chat model that takes tools (not embeddings, audio, images, ...)
	static bool isOpenAiChatModel(const std::string & id);
};

/// The tool calls, content and finish reason of an OpenAI-style chat completion (shared with LiteLlmClient)
DLL_LINKAGE bool parseChatCompletion(const JsonNode & reply, ChatResponse & result);
}

#endif
