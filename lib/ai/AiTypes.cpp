/*
 * AiTypes.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "AiTypes.h"
#include "AiHttp.h"

#ifdef ENABLE_LIBCURL
#include "../network/HttpClient.h"
#endif

namespace AiRouter
{
Usage & Usage::operator+=(const Usage & other)
{
	inputTokens += other.inputTokens;
	cachedInputTokens += other.cachedInputTokens;
	outputTokens += other.outputTokens;
	costUsd += other.costUsd;
	costReported = costReported || other.costReported;
	return *this;
}

JsonNode Usage::toJson() const
{
	JsonNode result;
	result["input_tokens"].Integer() = inputTokens;
	result["cached_input_tokens"].Integer() = cachedInputTokens;
	result["output_tokens"].Integer() = outputTokens;
	result["cost_usd"].Float() = costUsd;
	return result;
}

bool IChatClient::listModelInfo(std::vector<ModelInfo> & models, std::string & error, std::chrono::milliseconds timeout) const
{
	return true;
}

std::string toString(ModelKind kind)
{
	return kind == ModelKind::CHAT ? "chat" : "decision";
}

JsonNode ModelInfo::toJson() const
{
	JsonNode result;
	result["id"].String() = opponentId;
	result["router"].String() = router;
	result["model"].String() = model;
	result["kind"].String() = toString(kind);
	if(!provider.empty())
		result["provider"].String() = provider;
	result["supports_tools"].Bool() = supportsTools;
	result["context_window"].Integer() = contextWindow;
	result["input_cost_per_token"].Float() = inputCostPerToken;
	result["output_cost_per_token"].Float() = outputCostPerToken;
	result["available"].Bool() = available;
	if(!unavailableReason.empty())
		result["unavailable_reason"].String() = unavailableReason;
	return result;
}

#ifdef ENABLE_LIBCURL

std::string normaliseBaseUrl(const std::string & url)
{
	std::string result = boost::algorithm::trim_copy(url);
	while(!result.empty() && result.back() == '/')
		result.pop_back();
	if(boost::algorithm::ends_with(result, "/v1"))
		result.resize(result.size() - 3);
	return result;
}

bool parseJson(const std::string & body, JsonNode & result, std::string & error)
{
	if(body.empty())
	{
		error = "empty response";
		return false;
	}
	try
	{
		JsonParsingSettings settings;
		settings.mode = JsonParsingSettings::JsonFormatMode::JSON;
		settings.strict = true;
		settings.maxDepth = 64;
		result = JsonNode(body.data(), body.size(), settings, "ai-router-response");
		return true;
	}
	catch(const std::exception & e)
	{
		error = std::string("invalid JSON in response: ") + e.what();
		return false;
	}
}

double numberOf(const JsonNode & node, double fallback)
{
	if(node.getType() == JsonNode::JsonType::DATA_FLOAT)
		return node.Float();
	if(node.getType() == JsonNode::JsonType::DATA_INTEGER)
		return static_cast<double>(node.Integer());
	if(node.isString())
	{
		try
		{
			return std::stod(node.String());
		}
		catch(const std::exception &)
		{
			return fallback;
		}
	}
	return fallback;
}

std::string describeFailure(const HttpResponse & response)
{
	if(!response.error.empty())
		return response.error;

	JsonNode body;
	std::string ignored;
	if(parseJson(response.body, body, ignored))
	{
		const JsonNode & error = body["error"];
		std::string message;
		if(error.isString())
			message = error.String();
		else if(error["message"].isString())
			message = error["message"].String();
		if(!message.empty())
			return "HTTP " + std::to_string(response.status) + ": " + message.substr(0, 300);
	}
	return response.describeError();
}

bool isOutOfCredits(const HttpResponse & response)
{
	if(response.status == 402)
		return true;
	if(response.status < 400)
		return false;
	const std::string body = boost::algorithm::to_lower_copy(response.body);
	for(const char * phrase : {"insufficient_quota", "exceeded your current quota", "credit balance", "out of credits", "insufficient credits", "budget has been exceeded"})
		if(body.find(phrase) != std::string::npos)
			return true;
	return false;
}

void addBearer(HttpRequest & request, const std::string & key)
{
	if(!key.empty())
		request.headers.emplace_back("Authorization", "Bearer " + key);
}

#endif
}
