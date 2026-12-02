/*
 * HttpClient.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#ifdef ENABLE_LIBCURL

class HttpCurlSetup;

/// Lets another thread abort requests that are in flight. Shared by any number of requests.
class DLL_LINKAGE HttpCancellation
{
	std::atomic<bool> cancelled{false};

public:
	void cancel() { cancelled = true; }
	void reset() { cancelled = false; }
	bool isCancelled() const { return cancelled; }
};

struct DLL_LINKAGE HttpRequest
{
	std::string method = "GET"; ///< "GET" or "POST"
	std::string url;
	std::vector<std::pair<std::string, std::string>> headers; ///< e.g. {"Authorization", "Bearer ..."}
	std::string body; ///< sent with POST
	std::chrono::milliseconds timeout{60000}; ///< whole request, connection included
	std::shared_ptr<HttpCancellation> cancellation; ///< optional

	static HttpRequest get(const std::string & url);
	/// POST with "Content-Type: application/json"
	static HttpRequest postJson(const std::string & url, const std::string & json);
};

struct DLL_LINKAGE HttpResponse
{
	long status = 0; ///< HTTP status, 0 if no response was received
	std::string body;
	std::map<std::string, std::string> headers; ///< names in lower case
	std::string error; ///< transport error (no connection, TLS, timeout, cancelled); empty if a response arrived
	bool certificateError = false;
	bool timedOut = false;
	bool cancelled = false;

	/// A response arrived with a 2xx status
	bool ok() const { return error.empty() && status >= 200 && status < 300; }
	/// Header value, or empty string. `name` in lower case
	std::string header(const std::string & name) const;
	/// One line for logs: the transport error, or the status and the start of the body
	std::string describeError() const;
};

/// Small blocking HTTP(S) client on libcurl for JSON APIs: GET and POST with headers, the response
/// kept in memory, per-request timeouts and cancellation. Uses the same proxy, TLS and CA certificate
/// handling as HttpDownloader. Thread safe: requests may run on several threads at once.
/// Request URLs, headers and bodies are never logged, as they may carry API keys.
class DLL_LINKAGE HttpClient : boost::noncopyable
{
	std::unique_ptr<HttpCurlSetup> curlSetup;

public:
	/// proxy: proxy URL in libcurl format; if empty, proxy environment variables are used
	explicit HttpClient(const std::string & proxy = {}, bool ignoreSslErrors = false);
	~HttpClient();

	/// Performs the request and waits for it. Never throws for network or HTTP errors; see HttpResponse
	HttpResponse perform(const HttpRequest & request) const;
};

#endif
