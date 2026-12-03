/*
 * AiTypes.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../json/JsonNode.h"

class HttpCancellation;

/// Types shared by the AI router clients (lib/ai): models, chat calls and decision calls.
namespace AiRouter
{
/// Thinking effort levels that Claude Code, Codex and the providers' APIs all accept
inline const std::vector<std::string> REASONING_EFFORTS = {"low", "medium", "high", "xhigh", "max"};

/// Tokens and money spent by one call
struct DLL_LINKAGE Usage
{
	int64_t inputTokens = 0;
	int64_t cachedInputTokens = 0; ///< part of inputTokens served from the provider's prompt cache
	int64_t outputTokens = 0;
	double costUsd = 0; ///< as reported by the router or provider, else estimated from per-token prices
	bool costReported = false; ///< costUsd came from the router or provider, not an estimate

	Usage & operator+=(const Usage & other);
	JsonNode toJson() const;
};

enum class ModelKind
{
	CHAT, ///< chat completions with tool calling
	DECISION ///< picks one option from a fixed set (OpenAI Decisions API, Jev)
};

DLL_LINKAGE std::string toString(ModelKind kind);

/// A model a router offers, as the catalog and the lobby show it
struct DLL_LINKAGE ModelInfo
{
	std::string opponentId; ///< stable id used by saves and --opponent, e.g. "litellm:anthropic/claude-opus-5-5"
	std::string router; ///< "litellm", "litellm-decisions", "openai-decisions", "openrouter-decisions"
	std::string model; ///< the model name the router expects
	ModelKind kind = ModelKind::CHAT;
	std::string provider; ///< e.g. "anthropic", if the router says
	bool supportsTools = false;
	int64_t contextWindow = 0; ///< input tokens, 0 if unknown
	double inputCostPerToken = 0; ///< USD, 0 if unknown
	double outputCostPerToken = 0;
	bool available = true;
	std::string unavailableReason; ///< why the model can't be picked (no tool calling, context too small, ...)

	JsonNode toJson() const;
};

struct DLL_LINKAGE ToolCall
{
	std::string id;
	std::string name;
	JsonNode arguments; ///< parsed from the JSON string the model returned; null if it was not valid JSON
	std::string rawArguments;
};

struct DLL_LINKAGE ChatRequest
{
	std::string model;
	JsonNode messages; ///< OpenAI format: [{"role": "system"|"user"|"assistant"|"tool", "content": ...}]
	JsonNode tools; ///< OpenAI format: [{"type": "function", "function": {name, description, parameters}}], or null
	std::string toolChoice; ///< "auto", "required", "none", or empty for the router's default
	int maxTokens = 0; ///< 0 = router default
	std::string effort; ///< one of REASONING_EFFORTS, or empty for the model's default
	std::chrono::milliseconds timeout{60000};
	std::shared_ptr<HttpCancellation> cancellation;
};

struct DLL_LINKAGE ChatResponse
{
	bool ok = false;
	std::string error; ///< transport, HTTP or format error; never contains keys
	long httpStatus = 0;
	JsonNode message; ///< the assistant message as returned, to append to the conversation
	std::string content;
	std::vector<ToolCall> toolCalls;
	std::string finishReason;
	bool rateLimited = false; ///< the provider refused because of a rate limit that lifts within minutes
	bool outOfCredits = false; ///< the account's credits or the subscription's usage window are used up
	Usage usage;
	std::chrono::milliseconds latency{0};
};

/// Common interface of the chat-model clients (LiteLLM, the player's own CLI, direct providers)
class DLL_LINKAGE IChatClient
{
public:
	virtual ~IChatClient() = default;
	/// Tool calls come back in ChatResponse::toolCalls, whatever the client's own format is
	virtual ChatResponse chat(const ChatRequest & request) const = 0;
	/// The models this client can call, with capabilities and prices (also remembered for cost
	/// estimates); false and error if listing failed. Clients that can't list models (the player's
	/// own CLI) return true and leave models empty.
	virtual bool listModelInfo(std::vector<ModelInfo> & models, std::string & error, std::chrono::milliseconds timeout) const;
};

struct DLL_LINKAGE DecisionOption
{
	std::string value; ///< returned as the choice, e.g. an option id
	std::string description;
};

struct DLL_LINKAGE DecisionRequest
{
	std::string model;
	std::string context; ///< stable instructions (rules); sent before the state
	JsonNode state; ///< the situation, as JSON
	std::string question; ///< what to decide, e.g. "Which action should the player take now?"
	std::vector<DecisionOption> options; ///< 2..255 options; values must be unique
	std::chrono::milliseconds timeout{60000};
	std::shared_ptr<HttpCancellation> cancellation;
};

struct DLL_LINKAGE DecisionResponse
{
	bool ok = false;
	std::string error;
	long httpStatus = 0;
	bool refusal = false; ///< the model declined to answer
	bool outOfCredits = false; ///< the account's credits are used up
	std::string choice; ///< one of the request's option values
	double confidence = 0;
	std::map<std::string, double> scores; ///< optional per-option scores returned by the decision model
	Usage usage;
	std::chrono::milliseconds latency{0};
};

/// Common interface of the decision-model clients
class DLL_LINKAGE IDecisionClient
{
public:
	virtual ~IDecisionClient() = default;
	virtual DecisionResponse decide(const DecisionRequest & request) const = 0;
};
}
