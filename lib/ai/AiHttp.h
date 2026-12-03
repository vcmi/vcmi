/*
 * AiHttp.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#ifdef ENABLE_LIBCURL

#include "../json/JsonNode.h"

class HttpClient;
struct HttpRequest;
struct HttpResponse;

/// Helpers shared by the router clients
namespace AiRouter
{
/// Base URL without trailing slashes or a trailing "/v1", e.g. "http://localhost:4000"
DLL_LINKAGE std::string normaliseBaseUrl(const std::string & url);

/// Strictly parses a JSON body; returns false and sets `error` if it is not valid JSON
DLL_LINKAGE bool parseJson(const std::string & body, JsonNode & result, std::string & error);

/// Number from a JSON number or numeric string, else `fallback`
DLL_LINKAGE double numberOf(const JsonNode & node, double fallback = 0);

/// A readable error for a failed call: transport error, or HTTP status plus the provider's
/// {"error": {"message": ...}} message when there is one
DLL_LINKAGE std::string describeFailure(const HttpResponse & response);

/// Whether a failed call says the account's credits or quota are used up (HTTP 402, OpenAI's insufficient_quota,
/// Anthropic's low credit balance, a LiteLLM budget), as opposed to a rate limit that lifts within minutes
DLL_LINKAGE bool isOutOfCredits(const HttpResponse & response);

/// Adds "Authorization: Bearer <key>" when the key is not empty
DLL_LINKAGE void addBearer(HttpRequest & request, const std::string & key);
}

#endif
