/*
 * DecisionClients.h, part of VCMI engine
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

namespace AiRouter
{
/// OpenAI Decisions API: POST /v1/decisions with one "choice" question.
/// Works against api.openai.com (model gpt-6-luna) and against LiteLLM's native /v1/decisions route.
/// The response carries no cost: it comes from LiteLLM's x-litellm-response-cost header when routed,
/// else from the uncached input tokens at OpenAI's published price (output tokens are free).
class DLL_LINKAGE OpenAiDecisionsClient : public IDecisionClient
{
	const HttpClient & http;
	std::string baseUrl;
	std::string key;
	double inputCostPerToken;

public:
	static constexpr const char * DEFAULT_BASE_URL = "https://api.openai.com";
	/// USD per uncached input token (gpt-6-luna: $0.10 per million)
	static constexpr double DEFAULT_INPUT_COST_PER_TOKEN = 0.10 / 1000000;

	OpenAiDecisionsClient(const HttpClient & http, const std::string & baseUrl, const std::string & key, double inputCostPerToken = DEFAULT_INPUT_COST_PER_TOKEN);

	/// The JSON body sent for a request (exposed for tests and transcripts)
	static JsonNode buildBody(const DecisionRequest & request);

	DecisionResponse decide(const DecisionRequest & request) const override;
};

/// Jev on OpenRouter: POST /api/alpha/decisions (alpha API) with one "choice" question.
/// Cost comes from usage.cost in the response.
class DLL_LINKAGE OpenRouterDecisionsClient : public IDecisionClient
{
	const HttpClient & http;
	std::string baseUrl;
	std::string key;

public:
	/// The API root; the client appends /alpha/decisions
	static constexpr const char * DEFAULT_BASE_URL = "https://openrouter.ai/api";

	OpenRouterDecisionsClient(const HttpClient & http, const std::string & baseUrl, const std::string & key);

	static JsonNode buildBody(const DecisionRequest & request);

	DecisionResponse decide(const DecisionRequest & request) const override;
};
}

#endif
