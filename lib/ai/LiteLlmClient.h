/*
 * LiteLlmClient.h, part of VCMI engine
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
/// Client of a LiteLLM proxy (OpenAI-compatible):
///   GET  /v1/models              model ids the key may use
///   GET  /model_group/info       capabilities and prices (falls back to /model/info)
///   POST /v1/chat/completions    chat with tools; cost from the x-litellm-response-cost header
/// Decision models behind LiteLLM are called through its /v1/decisions route with OpenAiDecisionsClient.
class DLL_LINKAGE LiteLlmClient : public IChatClient
{
	const HttpClient & http;
	std::string baseUrl;
	std::string key;

	mutable std::mutex pricesMutex;
	mutable std::map<std::string, std::pair<double, double>> prices; ///< model -> USD per input, output token

public:
	/// baseUrl: e.g. "http://localhost:4000" (a trailing "/v1" is accepted); key may be empty
	LiteLlmClient(const HttpClient & http, const std::string & baseUrl, const std::string & key);

	const std::string & getBaseUrl() const { return baseUrl; }

	/// Model ids from /v1/models; returns false and sets error on failure
	bool listModels(std::vector<std::string> & models, std::string & error, std::chrono::milliseconds timeout = std::chrono::seconds(20)) const;

	/// Every model with capabilities and prices: /v1/models joined with /model_group/info.
	/// Chat models get ids "litellm:<model>"; models whose mode is "decisions" or "evaluation"
	/// become "litellm-decisions:<model>". Also remembers prices for cost estimates.
	bool listModelInfo(std::vector<ModelInfo> & models, std::string & error, std::chrono::milliseconds timeout = std::chrono::seconds(20)) const override;

	ChatResponse chat(const ChatRequest & request) const override;

	/// Sets the prices used when the router does not report a call's cost
	void setPrices(const std::string & model, double inputPerToken, double outputPerToken);
};
}

#endif
