/*
 * HttpClient.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "HttpClient.h"

#ifdef ENABLE_LIBCURL

#include "HttpCommon.h"

#include <curl/curl.h>

namespace
{
/// Longest a response body may be; protects against a misbehaving server
constexpr size_t MAX_RESPONSE_SIZE = 64 * 1024 * 1024;

struct Transfer
{
	HttpResponse response;
	const HttpCancellation * cancellation = nullptr;
	bool tooLarge = false;

	static size_t writeCallback(char * data, size_t size, size_t count, void * userdata)
	{
		auto * transfer = static_cast<Transfer *>(userdata);
		if(transfer->response.body.size() + size * count > MAX_RESPONSE_SIZE)
		{
			transfer->tooLarge = true;
			return 0;
		}
		transfer->response.body.append(data, size * count);
		return size * count;
	}

	static size_t headerCallback(char * data, size_t size, size_t count, void * userdata)
	{
		auto * transfer = static_cast<Transfer *>(userdata);
		std::string line(data, size * count);
		if(boost::starts_with(line, "HTTP/"))
			transfer->response.headers.clear(); // a new response (redirect, 100 Continue): forget earlier headers
		auto colon = line.find(':');
		if(colon != std::string::npos)
		{
			std::string name = boost::algorithm::to_lower_copy(line.substr(0, colon));
			std::string value = line.substr(colon + 1);
			boost::algorithm::trim(name);
			boost::algorithm::trim(value);
			transfer->response.headers[name] = value;
		}
		return size * count;
	}

	static int progressCallback(void * userdata, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
	{
		auto * transfer = static_cast<Transfer *>(userdata);
		return transfer->cancellation && transfer->cancellation->isCancelled() ? 1 : 0;
	}
};

template<typename T>
void setOption(CURL * handle, CURLoption option, T value)
{
	CURLcode result = curl_easy_setopt(handle, option, value);
	if(result != CURLE_OK)
		throw std::runtime_error("Failed to set libcurl option " + std::to_string(option) + ": " + curl_easy_strerror(result));
}
}

HttpRequest HttpRequest::get(const std::string & url)
{
	HttpRequest request;
	request.url = url;
	return request;
}

HttpRequest HttpRequest::postJson(const std::string & url, const std::string & json)
{
	HttpRequest request;
	request.method = "POST";
	request.url = url;
	request.body = json;
	request.headers.emplace_back("Content-Type", "application/json");
	return request;
}

std::string HttpResponse::header(const std::string & name) const
{
	auto it = headers.find(name);
	return it == headers.end() ? std::string() : it->second;
}

std::string HttpResponse::describeError() const
{
	if(!error.empty())
		return error;
	std::string excerpt = body.substr(0, 300);
	std::replace(excerpt.begin(), excerpt.end(), '\n', ' ');
	return "HTTP " + std::to_string(status) + (excerpt.empty() ? "" : ": " + excerpt);
}

HttpClient::HttpClient(const std::string & proxy, bool ignoreSslErrors)
	: curlSetup(std::make_unique<HttpCurlSetup>(proxy, ignoreSslErrors))
{
}

HttpClient::~HttpClient() = default;

HttpResponse HttpClient::perform(const HttpRequest & request) const
{
	Transfer transfer;
	transfer.cancellation = request.cancellation.get();
	if(transfer.cancellation && transfer.cancellation->isCancelled())
	{
		transfer.response.error = "cancelled";
		transfer.response.cancelled = true;
		return transfer.response;
	}

	std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle(curl_easy_init(), &curl_easy_cleanup);
	if(!handle)
	{
		transfer.response.error = "Failed to initialize libcurl handle";
		return transfer.response;
	}

	std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headerList(nullptr, &curl_slist_free_all);
	std::array<char, CURL_ERROR_SIZE> errorBuffer = {};

	try
	{
		curlSetup->apply(handle.get());

		const long timeoutMs = std::max<long>(1, static_cast<long>(request.timeout.count()));
		setOption(handle.get(), CURLOPT_URL, request.url.c_str());
		setOption(handle.get(), CURLOPT_ERRORBUFFER, errorBuffer.data());
		setOption(handle.get(), CURLOPT_TIMEOUT_MS, timeoutMs);
		setOption(handle.get(), CURLOPT_CONNECTTIMEOUT_MS, std::min<long>(timeoutMs, 30000));
		setOption(handle.get(), CURLOPT_WRITEFUNCTION, &Transfer::writeCallback);
		setOption(handle.get(), CURLOPT_WRITEDATA, &transfer);
		setOption(handle.get(), CURLOPT_HEADERFUNCTION, &Transfer::headerCallback);
		setOption(handle.get(), CURLOPT_HEADERDATA, &transfer);
		setOption(handle.get(), CURLOPT_XFERINFOFUNCTION, &Transfer::progressCallback);
		setOption(handle.get(), CURLOPT_XFERINFODATA, &transfer);
		setOption(handle.get(), CURLOPT_NOPROGRESS, 0L);
		// let curl pick any encoding it supports
		setOption(handle.get(), CURLOPT_ACCEPT_ENCODING, "");

		if(request.method == "POST")
		{
			setOption(handle.get(), CURLOPT_POST, 1L);
			setOption(handle.get(), CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(request.body.size()));
			setOption(handle.get(), CURLOPT_POSTFIELDS, request.body.c_str());
		}
		else if(request.method != "GET")
		{
			setOption(handle.get(), CURLOPT_CUSTOMREQUEST, request.method.c_str());
		}

		for(const auto & [name, value] : request.headers)
		{
			std::string line = name + ": " + value;
			curl_slist * extended = curl_slist_append(headerList.get(), line.c_str());
			if(!extended)
				throw std::runtime_error("Failed to build request headers");
			headerList.release();
			headerList.reset(extended);
		}
		// libcurl sends "Expect: 100-continue" for large bodies, which some proxies mishandle
		curl_slist * extended = curl_slist_append(headerList.get(), "Expect:");
		if(extended)
		{
			headerList.release();
			headerList.reset(extended);
		}
		setOption(handle.get(), CURLOPT_HTTPHEADER, headerList.get());
	}
	catch(const std::exception & e)
	{
		transfer.response.error = e.what();
		return transfer.response;
	}

	CURLcode result = curl_easy_perform(handle.get());
	curl_easy_getinfo(handle.get(), CURLINFO_RESPONSE_CODE, &transfer.response.status);

	if(result != CURLE_OK)
	{
		HttpResponse & response = transfer.response;
		response.status = 0;
		response.certificateError = result == CURLE_PEER_FAILED_VERIFICATION;
		response.timedOut = result == CURLE_OPERATION_TIMEDOUT;
		response.cancelled = result == CURLE_ABORTED_BY_CALLBACK;
		if(response.cancelled)
			response.error = "cancelled";
		else if(transfer.tooLarge)
			response.error = "response too large";
		else if(response.timedOut)
			response.error = "timed out after " + std::to_string(request.timeout.count()) + " ms";
		else if(errorBuffer.front() != '\0')
			response.error = errorBuffer.data();
		else
			response.error = curl_easy_strerror(result);
	}
	return transfer.response;
}

#endif
