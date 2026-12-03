/*
 * DecisionClients.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "DecisionClients.h"

#ifdef ENABLE_LIBCURL

#include "AiHttp.h"
#include "../network/HttpClient.h"

namespace AiRouter
{
namespace
{
constexpr size_t MAX_OPTIONS = 255;
const std::string QUESTION_NAME = "action";

/// Requests that need no call: fewer than 2 options. Returns true and fills `response` if so.
bool trivialDecision(const DecisionRequest & request, DecisionResponse & response)
{
	if(request.options.empty())
	{
		response.error = "no options to choose from";
		return true;
	}
	if(request.options.size() == 1)
	{
		response.ok = true;
		response.choice = request.options.front().value;
		response.confidence = 1;
		return true;
	}
	return false;
}

bool isOption(const DecisionRequest & request, const std::string & value)
{
	for(const auto & option : request.options)
		if(option.value == value)
			return true;
	return false;
}

DecisionResponse post(const HttpClient & http, const std::string & url, const std::string & key, const DecisionRequest & request, const JsonNode & body, JsonNode & reply, HttpResponse & response)
{
	DecisionResponse result;
	HttpRequest httpRequest = HttpRequest::postJson(url, body.toCompactString());
	addBearer(httpRequest, key);
	httpRequest.timeout = request.timeout;
	httpRequest.cancellation = request.cancellation;

	auto started = std::chrono::steady_clock::now();
	response = http.perform(httpRequest);
	result.latency = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
	result.httpStatus = response.status;
	if(!response.ok())
	{
		result.error = describeFailure(response);
		result.outOfCredits = isOutOfCredits(response);
		return result;
	}
	if(!parseJson(response.body, reply, result.error))
		return result;
	result.ok = true;
	return result;
}

/// Cost reported by LiteLLM when the call went through it
bool routerCost(const HttpResponse & response, double & cost)
{
	const std::string header = response.header("x-litellm-response-cost");
	if(header.empty())
		return false;
	try
	{
		cost = std::stod(header);
		return true;
	}
	catch(const std::exception &)
	{
		return false;
	}
}
}

// ---------------------------------------------------------------------------
// OpenAI Decisions API

OpenAiDecisionsClient::OpenAiDecisionsClient(const HttpClient & http, const std::string & baseUrl, const std::string & key, double inputCostPerToken)
	: http(http)
	, baseUrl(normaliseBaseUrl(baseUrl.empty() ? DEFAULT_BASE_URL : baseUrl))
	, key(key)
	, inputCostPerToken(inputCostPerToken)
{
}

JsonNode OpenAiDecisionsClient::buildBody(const DecisionRequest & request)
{
	JsonNode body;
	body["model"].String() = request.model;

	// One user message with text parts: LiteLLM's /v1/decisions accepts only role "user" and the
	// input_text / input_image parts, although OpenAI also documents developer messages and input_json
	JsonNode message;
	message["type"].String() = "message";
	message["role"].String() = "user";
	if(!request.context.empty())
	{
		JsonNode part;
		part["type"].String() = "input_text";
		part["text"].String() = request.context;
		message["content"].Vector().push_back(part);
	}
	JsonNode statePart;
	statePart["type"].String() = "input_text";
	statePart["text"].String() = request.state.isString() ? request.state.String() : request.state.toCompactString();
	message["content"].Vector().push_back(statePart);
	body["input"].Vector().push_back(message);

	JsonNode question;
	question["type"].String() = "choice";
	question["name"].String() = QUESTION_NAME;
	question["instructions"].String() = request.question;
	question["choices"].Vector();
	for(size_t i = 0; i < request.options.size() && i < MAX_OPTIONS; ++i)
	{
		JsonNode choice;
		choice["value"].String() = request.options[i].value;
		if(!request.options[i].description.empty())
			choice["description"].String() = request.options[i].description;
		question["choices"].Vector().push_back(choice);
	}
	body["questions"].Vector().push_back(question);
	return body;
}

DecisionResponse OpenAiDecisionsClient::decide(const DecisionRequest & request) const
{
	DecisionResponse result;
	if(trivialDecision(request, result))
		return result;

	JsonNode reply;
	HttpResponse response;
	result = post(http, baseUrl + "/v1/decisions", key, request, buildBody(request), reply, response);
	if(!result.ok)
	{
		result.error = "POST /v1/decisions: " + result.error;
		return result;
	}

	const JsonNode & usage = reply["usage"];
	result.usage.inputTokens = static_cast<int64_t>(numberOf(usage["input_tokens"]));
	result.usage.cachedInputTokens = static_cast<int64_t>(numberOf(usage["input_tokens_details"]["cached_tokens"]));
	result.usage.outputTokens = static_cast<int64_t>(numberOf(usage["output_tokens"]));
	if(routerCost(response, result.usage.costUsd))
		result.usage.costReported = true;
	else
		result.usage.costUsd = std::max<int64_t>(0, result.usage.inputTokens - result.usage.cachedInputTokens) * inputCostPerToken;

	result.ok = false;
	if(!reply["answers"].isVector() || reply["answers"].Vector().empty())
	{
		result.error = "POST /v1/decisions: no answers in the response";
		return result;
	}
	const JsonNode & answer = reply["answers"].Vector().front();
	if(answer["type"].String() == "refusal")
	{
		result.refusal = true;
		result.error = "the model refused to decide";
		return result;
	}
	const JsonNode & choice = answer["choice"];
	std::string value = choice.isString() ? choice.String() : choice.toCompactString();
	if(!isOption(request, value))
	{
		result.error = "POST /v1/decisions: the answer is not one of the options";
		return result;
	}
	result.choice = value;
	result.confidence = numberOf(answer["confidence"]);
	if(answer["scores"].isStruct())
	{
		for(const auto & [opt, val] : answer["scores"].Struct())
			if(val.isNumber())
				result.scores[opt] = val.Float();
	}
	else if(answer["probabilities"].isStruct())
	{
		for(const auto & [opt, val] : answer["probabilities"].Struct())
			if(val.isNumber())
				result.scores[opt] = val.Float();
	}
	result.ok = true;
	return result;
}

// ---------------------------------------------------------------------------
// Jev on OpenRouter (alpha decisions API)

OpenRouterDecisionsClient::OpenRouterDecisionsClient(const HttpClient & http, const std::string & baseUrl, const std::string & key)
	: http(http)
	, baseUrl(normaliseBaseUrl(baseUrl.empty() ? DEFAULT_BASE_URL : baseUrl))
	, key(key)
{
}

JsonNode OpenRouterDecisionsClient::buildBody(const DecisionRequest & request)
{
	JsonNode body;
	body["model"].String() = request.model;
	if(request.context.empty())
		body["state"] = request.state;
	else
	{
		body["state"]["rules"].String() = request.context;
		body["state"]["situation"] = request.state;
	}

	JsonNode & question = body["questions"][QUESTION_NAME];
	question["type"].String() = "choice";
	question["instructions"].String() = request.question;
	question["criteria"].Struct();
	for(size_t i = 0; i < request.options.size() && i < MAX_OPTIONS; ++i)
	{
		const auto & option = request.options[i];
		question["criteria"][option.value].String() = option.description.empty() ? option.value : option.description;
	}
	return body;
}

DecisionResponse OpenRouterDecisionsClient::decide(const DecisionRequest & request) const
{
	DecisionResponse result;
	if(trivialDecision(request, result))
		return result;

	JsonNode reply;
	HttpResponse response;
	result = post(http, baseUrl + "/alpha/decisions", key, request, buildBody(request), reply, response);
	if(!result.ok)
	{
		result.error = "POST /alpha/decisions: " + result.error;
		return result;
	}

	const JsonNode & usage = reply["usage"];
	result.usage.inputTokens = static_cast<int64_t>(numberOf(usage["input_tokens"]));
	result.usage.cachedInputTokens = static_cast<int64_t>(numberOf(usage["input_tokens_details"]["cached_tokens"]));
	result.usage.outputTokens = static_cast<int64_t>(numberOf(usage["output_tokens"]));
	if(usage["cost"].isNumber())
	{
		result.usage.costUsd = numberOf(usage["cost"]);
		result.usage.costReported = true;
	}
	else if(routerCost(response, result.usage.costUsd))
		result.usage.costReported = true;

	result.ok = false;
	const JsonNode & answer = reply["answers"][QUESTION_NAME];
	if(answer.isNull())
	{
		result.error = "POST /alpha/decisions: no answer in the response";
		return result;
	}
	if(answer["type"].String() == "refusal")
	{
		result.refusal = true;
		result.error = "the model refused to decide";
		return result;
	}
	if(!answer["choice"].isString() || !isOption(request, answer["choice"].String()))
	{
		result.error = "POST /alpha/decisions: the answer is not one of the options";
		return result;
	}
	result.choice = answer["choice"].String();
	result.confidence = numberOf(answer["confidence"]);
	if(answer["scores"].isStruct())
	{
		for(const auto & [opt, val] : answer["scores"].Struct())
			if(val.isNumber())
				result.scores[opt] = val.Float();
	}
	else if(answer["probabilities"].isStruct())
	{
		for(const auto & [opt, val] : answer["probabilities"].Struct())
			if(val.isNumber())
				result.scores[opt] = val.Float();
	}
	result.ok = true;
	return result;
}
}

#endif
