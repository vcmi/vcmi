/*
 * DirectChatClientTests.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "MockRouter.h"

#include "../../lib/ai/AiConfig.h"
#include "../../lib/ai/AiCatalog.h"
#include "../../lib/ai/DirectChatClients.h"
#include "../../lib/network/HttpClient.h"

using namespace AiRouter;

namespace
{
/// A turn-plan request in OpenAI format, as ModelAI sends it
ChatRequest planRequest(const std::string & model)
{
	ChatRequest request;
	request.model = model;
	JsonNode system;
	system["role"].String() = "system";
	system["content"].String() = "You command one player.";
	JsonNode user;
	user["role"].String() = "user";
	user["content"].String() = "Day 1. Plan the turn.";
	request.messages.Vector() = {system, user};
	for(const std::string name : {"note", "end_turn"})
	{
		JsonNode tool;
		tool["type"].String() = "function";
		tool["function"]["name"].String() = name;
		tool["function"]["description"].String() = name;
		tool["function"]["parameters"]["type"].String() = "object";
		if(name == "note")
		{
			tool["function"]["parameters"]["properties"]["intent"]["type"].String() = "string";
			tool["function"]["parameters"]["properties"]["notes"]["type"].String() = "string";
			tool["function"]["parameters"]["required"].Vector() = {JsonNode("intent"), JsonNode("notes")};
		}
		request.tools.Vector().push_back(tool);
	}
	request.toolChoice = "required";
	request.maxTokens = 1500;
	request.timeout = std::chrono::seconds(10);
	return request;
}

JsonNode parse(const std::string & text)
{
	return JsonNode(text.data(), text.size(), "test");
}

bool called(const ChatResponse & response, const std::string & tool)
{
	return std::any_of(response.toolCalls.begin(), response.toolCalls.end(), [&](const ToolCall & call){ return call.name == tool; });
}

/// The request after `reply`: the reply, a result for each of its calls and a new user message
ChatRequest followUp(ChatRequest request, const ChatResponse & reply)
{
	request.messages.Vector().push_back(reply.message);
	for(const auto & call : reply.toolCalls)
	{
		JsonNode result;
		result["role"].String() = "tool";
		result["tool_call_id"].String() = call.id;
		result["content"].String() = "done";
		request.messages.Vector().push_back(result);
	}
	JsonNode user;
	user["role"].String() = "user";
	user["content"].String() = "Results above. Go on.";
	request.messages.Vector().push_back(user);
	return request;
}
}

TEST(DirectChatClientTest, anthropicBodyUsesItsOwnFormat)
{
	JsonNode body = AnthropicChatClient::buildBody(planRequest("claude-haiku-5-5"), true);
	EXPECT_EQ(body["system"].Vector().at(0)["text"].String(), "You command one player.");
	EXPECT_EQ(body["system"].Vector().at(0)["cache_control"]["type"].String(), "ephemeral");
	ASSERT_EQ(body["messages"].Vector().size(), 1) << "system messages move to the system prompt";
	EXPECT_EQ(body["messages"].Vector()[0]["role"].String(), "user");
	ASSERT_EQ(body["tools"].Vector().size(), 2);
	EXPECT_EQ(body["tools"].Vector()[0]["name"].String(), "note");
	EXPECT_FALSE(body["tools"].Vector()[0]["input_schema"].isNull());
	EXPECT_EQ(body["tool_choice"]["type"].String(), "auto") << "forced tool use is refused by current models";
	EXPECT_GT(body["max_tokens"].Integer(), 1500) << "room for thinking";
	EXPECT_TRUE(AnthropicChatClient::buildBody(planRequest("claude-haiku-5-5"), false)["system"].Vector().at(0)["cache_control"].isNull());
	EXPECT_TRUE(body["output_config"].isNull()) << "no effort set: the model's default";

	ChatRequest withEffort = planRequest("claude-opus-5-5");
	withEffort.effort = "xhigh";
	EXPECT_EQ(AnthropicChatClient::buildBody(withEffort, true)["output_config"]["effort"].String(), "xhigh");
}

TEST(DirectChatClientTest, anthropicReplyBecomesToolCallsWithCacheCosts)
{
	JsonNode reply = parse(R"({"content":[{"type":"thinking","thinking":""},{"type":"text","text":"Plan."},
		{"type":"tool_use","id":"toolu_1","name":"note","input":{"intent":"expand","notes":"n"}},
		{"type":"tool_use","id":"toolu_2","name":"end_turn","input":{}}],
		"stop_reason":"tool_use","usage":{"input_tokens":100,"cache_creation_input_tokens":0,"cache_read_input_tokens":1000,"output_tokens":200}})");
	ChatResponse response = AnthropicChatClient::parseReply(reply, "claude-haiku-5-5");
	ASSERT_TRUE(response.ok) << response.error;
	ASSERT_EQ(response.toolCalls.size(), 2);
	EXPECT_EQ(response.toolCalls[0].arguments["intent"].String(), "expand");
	EXPECT_EQ(response.message["tool_calls"].Vector().size(), 2);
	EXPECT_EQ(response.usage.inputTokens, 1100);
	EXPECT_EQ(response.usage.cachedInputTokens, 1000);
	EXPECT_FALSE(response.usage.costReported);
	// $0.10 per million input, $0.01 cached, $0.50 output
	EXPECT_NEAR(response.usage.costUsd, 100 * 0.1e-6 + 1000 * 0.01e-6 + 200 * 0.5e-6, 1e-12);

	ChatResponse refused = AnthropicChatClient::parseReply(parse(R"({"content":[],"stop_reason":"refusal","usage":{}})"), "claude-haiku-5-5");
	EXPECT_FALSE(refused.ok);
}

TEST(DirectChatClientTest, bundledPricesMatchTheLongestPrefix)
{
	EXPECT_NEAR(bundledPrices("openai", "gpt-4o-mini-2024-07-18").input, 0.15e-6, 1e-15);
	EXPECT_NEAR(bundledPrices("openai", "gpt-4o-2024-08-06").input, 2.5e-6, 1e-15);
	EXPECT_FALSE(bundledPrices("openai", "unknown-model").known());
	EXPECT_FALSE(bundledPrices("openai", "gpt-5.4-mini").known()) << "not a snapshot of gpt-5";
	EXPECT_FALSE(bundledPrices("openai", "gpt-5-pro").known());
	EXPECT_NEAR(bundledPrices("openai", "gpt-5-2025-08-07").input, 1.25e-6, 1e-15);
	EXPECT_TRUE(OpenAiChatClient::isOpenAiChatModel("gpt-4o-mini"));
	EXPECT_FALSE(OpenAiChatClient::isOpenAiChatModel("gpt-4o-mini-tts"));
	EXPECT_FALSE(OpenAiChatClient::isOpenAiChatModel("text-embedding-3-small"));
}

TEST(DirectChatClientTest, anthropicThroughTheMock)
{
	REQUIRE_MOCK_ROUTER();
	HttpClient http;
	AnthropicChatClient client(http, MockRouter::url() + "/anthropic", MockRouter::key());
	std::vector<ModelInfo> models;
	std::string error;
	ASSERT_TRUE(client.listModelInfo(models, error, std::chrono::seconds(10))) << error;
	ASSERT_FALSE(models.empty());
	EXPECT_EQ(models[0].opponentId, "anthropic:claude-haiku-5-5");
	EXPECT_GT(models[0].inputCostPerToken, 0);

	ChatResponse first = client.chat(planRequest("claude-haiku-5-5"));
	ASSERT_TRUE(first.ok) << first.error;
	EXPECT_TRUE(called(first, "note"));
	EXPECT_FALSE(called(first, "end_turn")) << "the mock ends the day only after it got results";
	EXPECT_EQ(first.usage.cachedInputTokens, 0);
	ChatResponse second = client.chat(followUp(planRequest("claude-haiku-5-5"), first));
	ASSERT_TRUE(second.ok) << second.error;
	EXPECT_TRUE(called(second, "end_turn")) << "tool results reach the mock as tool_result blocks";
	// the same prefix again is marked for caching, and a third call reads it
	client.chat(planRequest("claude-haiku-5-5"));
	ChatResponse third = client.chat(planRequest("claude-haiku-5-5"));
	ASSERT_TRUE(third.ok) << third.error;
	EXPECT_GT(third.usage.cachedInputTokens, 0);

	ChatResponse limited = client.chat(planRequest("ratelimit/claude"));
	EXPECT_FALSE(limited.ok);
	EXPECT_TRUE(limited.rateLimited);
	EXPECT_FALSE(limited.outOfCredits);
	EXPECT_EQ(limited.httpStatus, 429);
	ChatResponse noCredits = client.chat(planRequest("nocredits/claude"));
	EXPECT_TRUE(noCredits.outOfCredits) << noCredits.error;
	EXPECT_FALSE(noCredits.rateLimited);

	AnthropicChatClient badKey(http, MockRouter::url() + "/anthropic", "wrong-key");
	EXPECT_FALSE(badKey.chat(planRequest("claude-haiku-5-5")).ok);
}

TEST(DirectChatClientTest, openAiAndOpenRouterThroughTheMock)
{
	REQUIRE_MOCK_ROUTER();
	HttpClient http;
	OpenAiChatClient openAi(http, "openai", MockRouter::url() + "/openai", MockRouter::key());
	std::vector<ModelInfo> models;
	std::string error;
	ASSERT_TRUE(openAi.listModelInfo(models, error, std::chrono::seconds(10))) << error;
	for(const auto & model : models)
		EXPECT_TRUE(OpenAiChatClient::isOpenAiChatModel(model.model)) << model.model;
	ChatResponse reply = openAi.chat(planRequest("gpt-4o-mini"));
	ASSERT_TRUE(reply.ok) << reply.error;
	ChatResponse next = openAi.chat(followUp(planRequest("gpt-4o-mini"), reply));
	ASSERT_TRUE(next.ok) << next.error;
	EXPECT_TRUE(called(next, "end_turn"));
	EXPECT_FALSE(reply.usage.costReported);
	EXPECT_GT(reply.usage.costUsd, 0);

	OpenAiChatClient openRouter(http, "openrouter", MockRouter::url() + "/api", MockRouter::key());
	models.clear();
	ASSERT_TRUE(openRouter.listModelInfo(models, error, std::chrono::seconds(10))) << error;
	auto llama = std::find_if(models.begin(), models.end(), [](const ModelInfo & m){ return m.model == "meta-llama/llama-tiny"; });
	ASSERT_NE(llama, models.end());
	EXPECT_FALSE(llama->available) << "no tool calling";
	reply = openRouter.chat(planRequest("anthropic/claude-haiku-5-5"));
	ASSERT_TRUE(reply.ok) << reply.error;
	EXPECT_TRUE(reply.usage.costReported) << "OpenRouter reports the cost when asked";
}

TEST(DirectChatClientTest, catalogListsProvidersWhoseKeysAreSet)
{
	REQUIRE_MOCK_ROUTER();
	AiConfig::CommandLine commandLine;
	commandLine.values["ANTHROPIC_API_KEY"] = MockRouter::key();
	commandLine.values["VCMI_AI_ANTHROPIC_BASE_URL"] = MockRouter::url() + "/anthropic";
	auto env = [](const std::string &) -> std::optional<std::string> { return std::nullopt; };
	AiConfig config = AiConfig::resolve(commandLine, env, JsonNode(), "/nonexistent/ai.env");
	HttpClient http;
	Catalog catalog = Catalog::build(config, http);
	EXPECT_NE(catalog.find("anthropic:claude-haiku-5-5"), nullptr);
	EXPECT_EQ(catalog.find("openai:gpt-4o-mini"), nullptr) << "no OpenAI key";

	ModelClients clients;
	std::string error;
	ASSERT_TRUE(ModelClients::create(*OpponentId::parse("anthropic:claude-haiku-5-5"), config, http, clients, error)) << error;
	EXPECT_NE(clients.chat, nullptr);
	EXPECT_FALSE(ModelClients::create(*OpponentId::parse("openai:gpt-4o-mini"), config, http, clients, error));
	EXPECT_NE(error.find("OPENAI_API_KEY"), std::string::npos);
	EXPECT_EQ(displayName("anthropic:claude-haiku-5-5"), "Claude Haiku 5.5");
	EXPECT_EQ(displayName("openrouter:openai/gpt-4o-mini"), "GPT 4o Mini");
}
