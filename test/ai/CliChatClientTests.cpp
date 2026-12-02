/*
 * CliChatClientTests.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../../lib/ai/AiCatalog.h"
#include "../../lib/ai/CliChatClient.h"
#include "../../lib/json/JsonNode.h"

#ifdef VCMI_AI_CLI

#include "../../lib/network/HttpClient.h"

#ifndef VCMI_WINDOWS
#include <csignal>
#endif

namespace
{
/// A folder with "claude" linked to AI/python/tests/fake_claude.py (VCMI_AI_FAKE_CLAUDE, set by
/// run_cpp_tests.sh) and its settings file; VCMI_AI_CLAUDE_CLI points detection at it
class FakeClaude
{
public:
	boost::filesystem::path folder;
	boost::filesystem::path executable;

	explicit FakeClaude(const std::string & settingsJson)
	{
		folder = boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("vcmi-fake-claude-%%%%%%");
		boost::filesystem::create_directories(folder);
		executable = folder / "claude";
		boost::filesystem::create_symlink(std::getenv("VCMI_AI_FAKE_CLAUDE"), executable);
		std::ofstream((executable.string() + ".json").c_str()) << settingsJson;
		setenv("VCMI_AI_CLAUDE_CLI", executable.string().c_str(), 1);
	}

	~FakeClaude()
	{
		unsetenv("VCMI_AI_CLAUDE_CLI");
		boost::system::error_code ec;
		boost::filesystem::remove_all(folder, ec);
	}

	std::vector<JsonNode> calls() const
	{
		std::vector<JsonNode> result;
		std::ifstream file((executable.string() + ".calls.jsonl").c_str());
		std::string line;
		while(std::getline(file, line))
			result.emplace_back(line.data(), line.size(), "calls");
		return result;
	}
};

bool haveFake()
{
	return std::getenv("VCMI_AI_FAKE_CLAUDE") != nullptr;
}

JsonNode planTools()
{
	JsonNode tools;
	for(const std::string name : {"note", "end_turn"})
	{
		JsonNode tool;
		tool["type"].String() = "function";
		tool["function"]["name"].String() = name;
		tool["function"]["description"].String() = "the " + name + " tool";
		tool["function"]["parameters"]["type"].String() = "object";
		tools.Vector().push_back(tool);
	}
	return tools;
}

AiRouter::ChatRequest planRequest()
{
	AiRouter::ChatRequest request;
	request.model = "haiku";
	JsonNode system;
	system["role"].String() = "system";
	system["content"].String() = "You play.";
	JsonNode user;
	user["role"].String() = "user";
	user["content"].String() = "Day 1. Plan.";
	request.messages.Vector() = {system, user};
	request.tools = planTools();
	request.timeout = std::chrono::seconds(20);
	return request;
}
}

TEST(CliChatClientTest, detectsVersionLockDownAndSignIn)
{
	if(!haveFake())
		GTEST_SKIP() << "VCMI_AI_FAKE_CLAUDE not set (run AI/python/tests/run_cpp_tests.sh)";
	{
		FakeClaude fake("{}");
		auto status = AiRouter::detectCli("claude", true);
		EXPECT_TRUE(status.usable()) << status.unavailableReason;
		EXPECT_EQ(status.version, "2.1.309");
		EXPECT_TRUE(status.lockedDown);
		EXPECT_TRUE(status.signedIn);
	}
	{
		FakeClaude fake(R"({"signed_in": false})");
		auto status = AiRouter::detectCli("claude", true);
		EXPECT_FALSE(status.usable());
		EXPECT_NE(status.unavailableReason.find("not signed in"), std::string::npos) << status.unavailableReason;
	}
	{
		FakeClaude fake(R"({"version": "2.0.77"})");
		EXPECT_NE(AiRouter::detectCli("claude", true).unavailableReason.find("not a checked version"), std::string::npos);
	}
	{
		FakeClaude fake(R"({"version": "3.0.0"})");
		EXPECT_FALSE(AiRouter::detectCli("claude", true).usable()) << "a new major version is not trusted blindly";
	}
	{
		FakeClaude fake(R"({"missing_flag": "--safe-mode"})");
		auto status = AiRouter::detectCli("claude", true);
		EXPECT_FALSE(status.lockedDown);
		EXPECT_NE(status.unavailableReason.find("--safe-mode"), std::string::npos) << status.unavailableReason;
	}
}

TEST(CliChatClientTest, runsLockedDownAndReturnsToolCalls)
{
	if(!haveFake())
		GTEST_SKIP() << "VCMI_AI_FAKE_CLAUDE not set";
	FakeClaude fake("{}");
	setenv("ANTHROPIC_API_KEY", "sk-ant-not-for-the-cli", 1);
	setenv("VCMI_AI_ROUTER_KEY", "router-key-not-for-the-cli", 1);
	AiRouter::ClaudeCliClient client(fake.executable.string());
	auto response = client.chat(planRequest());
	unsetenv("ANTHROPIC_API_KEY");
	unsetenv("VCMI_AI_ROUTER_KEY");

	ASSERT_TRUE(response.ok) << response.error;
	ASSERT_EQ(response.toolCalls.size(), 1);
	EXPECT_EQ(response.toolCalls[0].name, "end_turn");
	EXPECT_TRUE(response.usage.costReported);
	EXPECT_GT(response.usage.inputTokens, 0);

	auto calls = fake.calls();
	ASSERT_EQ(calls.size(), 1);
	const JsonNode & call = calls[0];
	EXPECT_TRUE(call["cwd_files"].Vector().empty()) << "the CLI runs in an empty folder";
	std::vector<std::string> args;
	for(const auto & arg : call["args"].Vector())
		args.push_back(arg.String());
	auto valueOf = [&](const std::string & flag) -> std::string
	{
		auto it = std::find(args.begin(), args.end(), flag);
		return it != args.end() && it + 1 != args.end() ? *(it + 1) : "<missing>";
	};
	EXPECT_EQ(valueOf("--tools"), "");
	EXPECT_EQ(valueOf("--setting-sources"), "");
	EXPECT_EQ(valueOf("--permission-mode"), "dontAsk");
	EXPECT_EQ(valueOf("--mcp-config"), "{\"mcpServers\":{}}");
	EXPECT_EQ(valueOf("--system-prompt"), "You play.");
	for(const std::string flag : {"--strict-mcp-config", "--safe-mode", "--restricted", "--no-session-persistence", "--disable-slash-commands"})
		EXPECT_TRUE(vstd::contains(args, flag)) << flag;
	for(const auto & name : call["env"].Vector())
	{
		EXPECT_EQ(name.String().find("API_KEY"), std::string::npos) << name.String();
		EXPECT_EQ(name.String().find("VCMI_AI"), std::string::npos) << name.String();
	}
}

TEST(CliChatClientTest, usageLimitIsReportedAsRateLimited)
{
	if(!haveFake())
		GTEST_SKIP() << "VCMI_AI_FAKE_CLAUDE not set";
	FakeClaude fake(R"({"mode": "quota"})");
	AiRouter::ClaudeCliClient client(fake.executable.string());
	auto response = client.chat(planRequest());
	EXPECT_FALSE(response.ok);
	EXPECT_TRUE(response.rateLimited) << response.error;
}

#ifndef VCMI_WINDOWS
TEST(CliChatClientTest, timeoutKillsTheWholeProcessTree)
{
	if(!haveFake())
		GTEST_SKIP() << "VCMI_AI_FAKE_CLAUDE not set";
	FakeClaude fake(R"({"mode": "slow", "slow_seconds": 30})");
	AiRouter::ClaudeCliClient client(fake.executable.string());
	auto request = planRequest();
	request.timeout = std::chrono::seconds(2);
	auto started = std::chrono::steady_clock::now();
	auto response = client.chat(request);
	EXPECT_FALSE(response.ok);
	EXPECT_NE(response.error.find("did not answer"), std::string::npos) << response.error;
	EXPECT_LT(std::chrono::steady_clock::now() - started, std::chrono::seconds(10));

	std::ifstream pidFile((fake.executable.string() + ".child.pid").c_str());
	pid_t child = 0;
	pidFile >> child;
	ASSERT_GT(child, 0);
	bool gone = false;
	for(int i = 0; i < 50 && !gone; ++i)
	{
		gone = kill(child, 0) != 0;
		if(!gone)
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
	}
	EXPECT_TRUE(gone) << "the CLI's child process outlived the timeout";
}

TEST(CliChatClientTest, cancellationStopsTheCall)
{
	if(!haveFake())
		GTEST_SKIP() << "VCMI_AI_FAKE_CLAUDE not set";
	FakeClaude fake(R"({"mode": "slow", "slow_seconds": 30})");
	AiRouter::ClaudeCliClient client(fake.executable.string());
	auto request = planRequest();
	request.cancellation = std::make_shared<HttpCancellation>();
	std::thread canceller([cancel = request.cancellation](){ std::this_thread::sleep_for(std::chrono::seconds(1)); cancel->cancel(); });
	auto response = client.chat(request);
	canceller.join();
	EXPECT_EQ(response.error, "cancelled");
}
#endif

#endif

TEST(CliChatClientTest, outputParsing)
{
#ifdef VCMI_AI_CLI
	auto bad = AiRouter::ClaudeCliClient::parseOutput("not json", 0);
	EXPECT_FALSE(bad.ok);
	auto noStructured = AiRouter::ClaudeCliClient::parseOutput(R"({"type":"result","is_error":false,"result":"hello"})", 0);
	EXPECT_FALSE(noStructured.ok);
	auto limited = AiRouter::ClaudeCliClient::parseOutput(R"({"type":"result","is_error":true,"api_error_status":429,"result":"Too many requests"})", 1);
	EXPECT_TRUE(limited.rateLimited);
	auto ok = AiRouter::ClaudeCliClient::parseOutput(
		R"({"type":"result","is_error":false,"structured_output":{"calls":[{"tool":"note","arguments":{"intent":"x"}},{"tool":"end_turn","arguments":{}}]},)"
		R"("usage":{"input_tokens":2,"cache_creation_input_tokens":100,"cache_read_input_tokens":50,"output_tokens":30},"total_cost_usd":0.001})", 0);
	ASSERT_TRUE(ok.ok) << ok.error;
	ASSERT_EQ(ok.toolCalls.size(), 2);
	EXPECT_EQ(ok.toolCalls[0].arguments["intent"].String(), "x");
	EXPECT_EQ(ok.usage.inputTokens, 152);
	EXPECT_EQ(ok.usage.cachedInputTokens, 50);

	JsonNode schema = AiRouter::ClaudeCliClient::schemaForTools(planTools());
	EXPECT_EQ(schema["properties"]["calls"]["items"]["anyOf"].Vector().size(), 2);
	EXPECT_EQ(schema["properties"]["calls"]["items"]["anyOf"].Vector()[1]["properties"]["tool"]["enum"].Vector()[0].String(), "end_turn");
#endif

	// ids and names
	auto id = AiRouter::OpponentId::parse("cli-claude:haiku");
	ASSERT_TRUE(id.has_value());
	EXPECT_TRUE(id->isModel());
	EXPECT_TRUE(id->isSubscription());
	EXPECT_EQ(id->cli(), "claude");
	EXPECT_EQ(id->kind(), AiRouter::ModelKind::CHAT);
	EXPECT_EQ(AiRouter::displayName("cli-claude:haiku"), "Claude Code Haiku");
	EXPECT_TRUE(AiRouter::usesSubscription("composite:cli-claude:sonnet+litellm-decisions:openrouter/jev"));
	EXPECT_FALSE(AiRouter::usesSubscription("litellm:global.anthropic.claude-haiku-5-5"));
}
