/*
 * AiRouterTests.cpp, part of VCMI engine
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

#include "../../lib/ai/AiHttp.h"
#include "../../lib/ai/DecisionClients.h"
#include "../../lib/ai/LiteLlmClient.h"
#include "../../lib/network/HttpClient.h"

using namespace AiRouter;

namespace
{
DecisionRequest sampleDecision(const std::string & model)
{
	DecisionRequest request;
	request.model = model;
	request.context = "You play a strategy game.";
	request.state["day"].Integer() = 3;
	request.question = "Which action should the player take now?";
	request.options = {{"move:h1:o2", "Hero goes to a mine"}, {"end_turn", "End the turn"}};
	request.timeout = std::chrono::seconds(10);
	return request;
}

ChatRequest sampleChat(const std::string & model, bool withTools)
{
	ChatRequest request;
	request.model = model;
	JsonNode message;
	message["role"].String() = "user";
	message["content"].String() = "Pick an option.";
	request.messages.Vector().push_back(message);
	if(withTools)
	{
		JsonNode tool;
		tool["type"].String() = "function";
		tool["function"]["name"].String() = "choose_option";
		tool["function"]["parameters"]["type"].String() = "object";
		tool["function"]["parameters"]["properties"]["option"]["type"].String() = "string";
		tool["function"]["parameters"]["required"].Vector().emplace_back("option");
		request.tools.Vector().push_back(tool);
		request.toolChoice = "required";
	}
	request.timeout = std::chrono::seconds(10);
	return request;
}

const ModelInfo * findModel(const std::vector<ModelInfo> & models, const std::string & id)
{
	for(const auto & model : models)
		if(model.opponentId == id)
			return &model;
	return nullptr;
}
}

// --- No server needed ---------------------------------------------------------

TEST(AiRouterTest, baseUrlIsNormalised)
{
	EXPECT_EQ(normaliseBaseUrl("http://localhost:4000/"), "http://localhost:4000");
	EXPECT_EQ(normaliseBaseUrl(" http://localhost:4000/v1/ "), "http://localhost:4000");
	EXPECT_EQ(normaliseBaseUrl("https://openrouter.ai/api/v1"), "https://openrouter.ai/api");
}

TEST(AiRouterTest, invalidJsonIsReportedNotThrown)
{
	JsonNode result;
	std::string error;
	EXPECT_FALSE(parseJson("<html>", result, error));
	EXPECT_FALSE(error.empty());
	EXPECT_TRUE(parseJson(R"({"a": 1.5})", result, error));
	EXPECT_DOUBLE_EQ(numberOf(result["a"]), 1.5);
	EXPECT_DOUBLE_EQ(numberOf(JsonNode("0.25")), 0.25);
}

TEST(AiRouterTest, openAiDecisionBodyHasOneChoiceQuestion)
{
	JsonNode body = OpenAiDecisionsClient::buildBody(sampleDecision("gpt-6-luna"));
	EXPECT_EQ(body["model"].String(), "gpt-6-luna");
	// one user message with text parts: what both OpenAI and LiteLLM's /v1/decisions accept
	ASSERT_EQ(body["input"].Vector().size(), 1);
	const JsonNode & message = body["input"].Vector()[0];
	EXPECT_EQ(message["role"].String(), "user");
	ASSERT_EQ(message["content"].Vector().size(), 2);
	EXPECT_EQ(message["content"].Vector()[0]["text"].String(), "You play a strategy game.");
	EXPECT_EQ(message["content"].Vector()[1]["type"].String(), "input_text");
	JsonNode state;
	std::string error;
	ASSERT_TRUE(parseJson(message["content"].Vector()[1]["text"].String(), state, error)) << error;
	EXPECT_EQ(state["day"].Integer(), 3);
	ASSERT_EQ(body["questions"].Vector().size(), 1);
	const JsonNode & question = body["questions"].Vector()[0];
	EXPECT_EQ(question["type"].String(), "choice");
	ASSERT_EQ(question["choices"].Vector().size(), 2);
	EXPECT_EQ(question["choices"].Vector()[1]["value"].String(), "end_turn");
}

TEST(AiRouterTest, openRouterDecisionBodyKeysOptionsByValue)
{
	JsonNode body = OpenRouterDecisionsClient::buildBody(sampleDecision("typesafe/jev-1.14"));
	EXPECT_EQ(body["state"]["situation"]["day"].Integer(), 3);
	const JsonNode & question = body["questions"]["action"];
	EXPECT_EQ(question["type"].String(), "choice");
	EXPECT_EQ(question["criteria"]["end_turn"].String(), "End the turn");
	EXPECT_EQ(question["criteria"].Struct().size(), 2);
}

TEST(AiRouterTest, singleOptionNeedsNoCall)
{
	HttpClient http;
	OpenAiDecisionsClient client(http, "http://127.0.0.1:1", "");
	DecisionRequest request = sampleDecision("gpt-6-luna");
	request.options.resize(1);
	DecisionResponse response = client.decide(request);
	EXPECT_TRUE(response.ok);
	EXPECT_EQ(response.choice, "move:h1:o2");
	EXPECT_EQ(response.usage.costUsd, 0);
}

// --- Against the mock router ---------------------------------------------------

TEST(AiRouterTest, liteLlmListsModels)
{
	REQUIRE_MOCK_ROUTER();
	HttpClient http;
	LiteLlmClient client(http, MockRouter::url() + "/v1", MockRouter::key());
	std::vector<std::string> models;
	std::string error;
	ASSERT_TRUE(client.listModels(models, error)) << error;
	EXPECT_TRUE(vstd::contains(models, "mock/chat-large"));
}

TEST(AiRouterTest, liteLlmModelInfoSortsKindsAndAvailability)
{
	REQUIRE_MOCK_ROUTER();
	HttpClient http;
	LiteLlmClient client(http, MockRouter::url(), MockRouter::key());
	std::vector<ModelInfo> models;
	std::string error;
	ASSERT_TRUE(client.listModelInfo(models, error)) << error;

	const ModelInfo * large = findModel(models, "litellm:mock/chat-large");
	ASSERT_NE(large, nullptr);
	EXPECT_EQ(large->kind, ModelKind::CHAT);
	EXPECT_TRUE(large->supportsTools);
	EXPECT_TRUE(large->available);
	EXPECT_EQ(large->contextWindow, 200000);
	EXPECT_DOUBLE_EQ(large->inputCostPerToken, 3e-06);
	EXPECT_EQ(large->provider, "anthropic");

	const ModelInfo * small = findModel(models, "litellm:mock/chat-small");
	ASSERT_NE(small, nullptr);
	EXPECT_FALSE(small->available);

	const ModelInfo * noTools = findModel(models, "litellm:mock/no-tools");
	ASSERT_NE(noTools, nullptr);
	EXPECT_FALSE(noTools->available);
	EXPECT_EQ(noTools->unavailableReason, "no tool calling");

	EXPECT_EQ(findModel(models, "litellm:mock/embedding"), nullptr);

	// LiteLLM has no data on these: supports_function_calling is false by default, the params decide
	const ModelInfo * unknown = findModel(models, "litellm:mock/unknown-info");
	ASSERT_NE(unknown, nullptr);
	EXPECT_TRUE(unknown->supportsTools);
	EXPECT_TRUE(unknown->available);
	const ModelInfo * autoRouter = findModel(models, "litellm:mock/auto-router");
	ASSERT_NE(autoRouter, nullptr);
	EXPECT_FALSE(autoRouter->available);

	const ModelInfo * luna = findModel(models, "litellm-decisions:openai/gpt-6-luna");
	ASSERT_NE(luna, nullptr);
	EXPECT_EQ(luna->kind, ModelKind::DECISION);
}

TEST(AiRouterTest, liteLlmChatReturnsToolCallAndReportedCost)
{
	REQUIRE_MOCK_ROUTER();
	HttpClient http;
	LiteLlmClient client(http, MockRouter::url(), MockRouter::key());
	ChatResponse response = client.chat(sampleChat("mock/chat-large", true));
	ASSERT_TRUE(response.ok) << response.error;
	ASSERT_EQ(response.toolCalls.size(), 1);
	EXPECT_EQ(response.toolCalls[0].name, "choose_option");
	EXPECT_TRUE(response.toolCalls[0].arguments["option"].isString());
	EXPECT_EQ(response.finishReason, "tool_calls");
	EXPECT_GT(response.usage.inputTokens, 0);
	EXPECT_TRUE(response.usage.costReported);
	EXPECT_GT(response.usage.costUsd, 0);
	EXPECT_FALSE(response.message["tool_calls"].isNull());
}

TEST(AiRouterTest, liteLlmChatEstimatesCostWhenNotReported)
{
	REQUIRE_MOCK_ROUTER();
	HttpClient http;
	LiteLlmClient client(http, MockRouter::url(), MockRouter::key());
	std::vector<ModelInfo> models;
	std::string error;
	ASSERT_TRUE(client.listModelInfo(models, error)) << error; // learns prices
	ChatResponse response = client.chat(sampleChat("nocost/chat", false));
	ASSERT_TRUE(response.ok) << response.error;
	EXPECT_EQ(response.content, "mock reply");
	EXPECT_FALSE(response.usage.costReported);
	EXPECT_NEAR(response.usage.costUsd, response.usage.inputTokens * 1e-06 + response.usage.outputTokens * 2e-06, 1e-12);
}

TEST(AiRouterTest, liteLlmChatErrorsAreReported)
{
	REQUIRE_MOCK_ROUTER();
	HttpClient http;
	LiteLlmClient client(http, MockRouter::url(), MockRouter::key());
	ChatResponse response = client.chat(sampleChat("error/x", false));
	EXPECT_FALSE(response.ok);
	EXPECT_EQ(response.httpStatus, 500);
	EXPECT_NE(response.error.find("mock upstream failure"), std::string::npos);

	response = client.chat(sampleChat("badjson/x", false));
	EXPECT_FALSE(response.ok);
	EXPECT_NE(response.error.find("JSON"), std::string::npos);
}

TEST(AiRouterTest, wrongKeyIsReportedWithoutTheKey)
{
	REQUIRE_MOCK_ROUTER();
	if(MockRouter::key().empty())
		GTEST_SKIP() << "mock router runs without a key";
	HttpClient http;
	const std::string wrongKey = "sk-wrong-key-123";
	LiteLlmClient client(http, MockRouter::url(), wrongKey);
	std::vector<std::string> models;
	std::string error;
	EXPECT_FALSE(client.listModels(models, error));
	EXPECT_NE(error.find("401"), std::string::npos);
	EXPECT_EQ(error.find(wrongKey), std::string::npos);
}

TEST(AiRouterTest, openAiDecisionPicksAnOption)
{
	REQUIRE_MOCK_ROUTER();
	HttpClient http;
	OpenAiDecisionsClient client(http, MockRouter::url(), MockRouter::key());
	DecisionResponse response = client.decide(sampleDecision("gpt-6-luna"));
	ASSERT_TRUE(response.ok) << response.error;
	EXPECT_EQ(response.choice, "move:h1:o2");
	EXPECT_DOUBLE_EQ(response.confidence, 0.9);
	EXPECT_GT(response.usage.inputTokens, 0);
	EXPECT_FALSE(response.usage.costReported);
	EXPECT_NEAR(response.usage.costUsd, response.usage.inputTokens * OpenAiDecisionsClient::DEFAULT_INPUT_COST_PER_TOKEN, 1e-12);
}

TEST(AiRouterTest, openAiDecisionRefusalIsNotAChoice)
{
	REQUIRE_MOCK_ROUTER();
	HttpClient http;
	OpenAiDecisionsClient client(http, MockRouter::url(), MockRouter::key());
	DecisionResponse response = client.decide(sampleDecision("refuse/luna"));
	EXPECT_FALSE(response.ok);
	EXPECT_TRUE(response.refusal);
}

TEST(AiRouterTest, openRouterDecisionPicksAnOptionWithReportedCost)
{
	REQUIRE_MOCK_ROUTER();
	HttpClient http;
	OpenRouterDecisionsClient client(http, MockRouter::url() + "/api", MockRouter::key());
	DecisionRequest request = sampleDecision("typesafe/jev-1.14");
	DecisionResponse response = client.decide(request);
	ASSERT_TRUE(response.ok) << response.error;
	// options travel as JSON object keys, whose order is not kept
	EXPECT_TRUE(response.choice == request.options[0].value || response.choice == request.options[1].value);
	EXPECT_DOUBLE_EQ(response.confidence, 0.8);
	EXPECT_TRUE(response.usage.costReported);
	EXPECT_GT(response.usage.costUsd, 0);
}

TEST(AiRouterTest, decisionTimeoutIsAnError)
{
	REQUIRE_MOCK_ROUTER();
	HttpClient http;
	OpenRouterDecisionsClient client(http, MockRouter::url() + "/api", MockRouter::key());
	DecisionRequest request = sampleDecision("slow/jev");
	request.timeout = std::chrono::milliseconds(400);
	DecisionResponse response = client.decide(request);
	EXPECT_FALSE(response.ok);
	EXPECT_NE(response.error.find("timed out"), std::string::npos);
}

#endif
