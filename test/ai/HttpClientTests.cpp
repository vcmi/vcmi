/*
 * HttpClientTests.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#ifdef ENABLE_LIBCURL

#include "MockRouter.h"

#include "../../lib/network/HttpClient.h"

namespace
{
HttpRequest authorised(HttpRequest request)
{
	request.headers.emplace_back("Authorization", "Bearer " + MockRouter::key());
	return request;
}

const std::string chatBody = R"({"model":"mock/chat-large","messages":[{"role":"user","content":"hi"}]})";
}

TEST(HttpClientTest, unreachableServerReportsTransportError)
{
	HttpClient client;
	HttpRequest request = HttpRequest::get("http://127.0.0.1:1/v1/models");
	request.timeout = std::chrono::seconds(5);
	HttpResponse response = client.perform(request);
	EXPECT_FALSE(response.ok());
	EXPECT_EQ(response.status, 0);
	EXPECT_FALSE(response.error.empty());
}

TEST(HttpClientTest, cancelledBeforeStartIsNotSent)
{
	HttpClient client;
	HttpRequest request = HttpRequest::get("http://127.0.0.1:1/");
	request.cancellation = std::make_shared<HttpCancellation>();
	request.cancellation->cancel();
	HttpResponse response = client.perform(request);
	EXPECT_TRUE(response.cancelled);
	EXPECT_FALSE(response.ok());
}

TEST(HttpClientTest, getKeepsBodyAndHeadersInMemory)
{
	REQUIRE_MOCK_ROUTER();
	HttpClient client;
	HttpResponse response = client.perform(authorised(HttpRequest::get(MockRouter::url() + "/v1/models")));
	ASSERT_TRUE(response.ok()) << response.describeError();
	EXPECT_EQ(response.status, 200);
	EXPECT_NE(response.body.find("mock/chat-large"), std::string::npos);
	EXPECT_EQ(response.header("content-type"), "application/json");
}

TEST(HttpClientTest, postSendsJsonBodyAndReadsResponseHeaders)
{
	REQUIRE_MOCK_ROUTER();
	HttpClient client;
	HttpResponse response = client.perform(authorised(HttpRequest::postJson(MockRouter::url() + "/v1/chat/completions", chatBody)));
	ASSERT_TRUE(response.ok()) << response.describeError();
	EXPECT_NE(response.body.find("mock reply"), std::string::npos);
	EXPECT_FALSE(response.header("x-litellm-response-cost").empty());
}

TEST(HttpClientTest, httpErrorIsAResponseNotATransportError)
{
	REQUIRE_MOCK_ROUTER();
	HttpClient client;
	HttpResponse response = client.perform(authorised(HttpRequest::postJson(MockRouter::url() + "/v1/chat/completions",
		R"({"model":"error/x","messages":[{"role":"user","content":"hi"}]})")));
	EXPECT_FALSE(response.ok());
	EXPECT_EQ(response.status, 500);
	EXPECT_TRUE(response.error.empty());
	EXPECT_NE(response.describeError().find("500"), std::string::npos);
}

TEST(HttpClientTest, missingKeyIsRejected)
{
	REQUIRE_MOCK_ROUTER();
	if(MockRouter::key().empty())
		GTEST_SKIP() << "mock router runs without a key";
	HttpClient client;
	HttpResponse response = client.perform(HttpRequest::get(MockRouter::url() + "/v1/models"));
	EXPECT_EQ(response.status, 401);
	EXPECT_FALSE(response.ok());
}

TEST(HttpClientTest, timeoutStopsASlowRequest)
{
	REQUIRE_MOCK_ROUTER();
	HttpClient client;
	HttpRequest request = authorised(HttpRequest::postJson(MockRouter::url() + "/v1/chat/completions",
		R"({"model":"slow/x","messages":[{"role":"user","content":"hi"}]})"));
	request.timeout = std::chrono::milliseconds(500);
	auto started = std::chrono::steady_clock::now();
	HttpResponse response = client.perform(request);
	auto elapsed = std::chrono::steady_clock::now() - started;
	EXPECT_TRUE(response.timedOut) << response.describeError();
	EXPECT_FALSE(response.ok());
	EXPECT_LT(elapsed, std::chrono::seconds(2));
}

TEST(HttpClientTest, cancellationFromAnotherThreadStopsARequest)
{
	REQUIRE_MOCK_ROUTER();
	HttpClient client;
	HttpRequest request = authorised(HttpRequest::postJson(MockRouter::url() + "/v1/chat/completions",
		R"({"model":"slow/x","messages":[{"role":"user","content":"hi"}]})"));
	request.timeout = std::chrono::seconds(30);
	request.cancellation = std::make_shared<HttpCancellation>();

	std::thread canceller([cancellation = request.cancellation]()
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(300));
		cancellation->cancel();
	});
	auto started = std::chrono::steady_clock::now();
	HttpResponse response = client.perform(request);
	auto elapsed = std::chrono::steady_clock::now() - started;
	canceller.join();

	EXPECT_TRUE(response.cancelled) << response.describeError();
	EXPECT_LT(elapsed, std::chrono::seconds(3));
}

TEST(HttpClientTest, requestsRunInParallel)
{
	REQUIRE_MOCK_ROUTER();
	HttpClient client;
	std::vector<std::thread> threads;
	std::vector<HttpResponse> responses(8);
	for(size_t i = 0; i < responses.size(); ++i)
		threads.emplace_back([&, i]()
		{
			responses[i] = client.perform(authorised(HttpRequest::postJson(MockRouter::url() + "/v1/chat/completions", chatBody)));
		});
	for(auto & thread : threads)
		thread.join();
	for(const auto & response : responses)
		EXPECT_TRUE(response.ok()) << response.describeError();
}

#endif
