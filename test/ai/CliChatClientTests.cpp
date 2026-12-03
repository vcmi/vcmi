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
/// A folder with "claude" or "codex" linked to AI/python/tests/fake_<cli>.py (VCMI_AI_FAKE_CLAUDE / VCMI_AI_FAKE_CODEX,
/// set by run_cpp_tests.sh) and its settings file; VCMI_AI_<CLI>_CLI points detection at it
class FakeCli
{
	std::string variable;

public:
	boost::filesystem::path folder;
	boost::filesystem::path executable;

	FakeCli(const std::string & cli, const std::string & settingsJson)
		: variable("VCMI_AI_" + boost::algorithm::to_upper_copy(cli) + "_CLI")
	{
		folder = boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("vcmi-fake-" + cli + "-%%%%%%");
		boost::filesystem::create_directories(folder);
		executable = folder / cli;
		boost::filesystem::create_symlink(std::getenv(("VCMI_AI_FAKE_" + boost::algorithm::to_upper_copy(cli)).c_str()), executable);
		std::ofstream((executable.string() + ".json").c_str()) << settingsJson;
		setenv(variable.c_str(), executable.string().c_str(), 1);
	}

	~FakeCli()
	{
		unsetenv(variable.c_str());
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

bool haveFakeCodex()
{
	return std::getenv("VCMI_AI_FAKE_CODEX") != nullptr;
}

std::vector<std::string> argsOf(const JsonNode & call)
{
	std::vector<std::string> args;
	for(const auto & arg : call["args"].Vector())
		args.push_back(arg.String());
	return args;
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
		FakeCli fake("claude", "{}");
		auto status = AiRouter::detectCli("claude", true);
		EXPECT_TRUE(status.usable()) << status.unavailableReason;
		EXPECT_EQ(status.version, "2.1.309");
		EXPECT_TRUE(status.lockedDown);
		EXPECT_TRUE(status.signedIn);
	}
	{
		FakeCli fake("claude", R"({"signed_in": false})");
		auto status = AiRouter::detectCli("claude", true);
		EXPECT_FALSE(status.usable());
		EXPECT_NE(status.unavailableReason.find("not signed in"), std::string::npos) << status.unavailableReason;
	}
	{
		FakeCli fake("claude", R"({"version": "2.0.77"})");
		EXPECT_NE(AiRouter::detectCli("claude", true).unavailableReason.find("not a checked version"), std::string::npos);
	}
	{
		FakeCli fake("claude", R"({"version": "3.0.0"})");
		EXPECT_FALSE(AiRouter::detectCli("claude", true).usable()) << "a new major version is not trusted blindly";
	}
	{
		FakeCli fake("claude", R"({"missing_flag": "--safe-mode"})");
		auto status = AiRouter::detectCli("claude", true);
		EXPECT_FALSE(status.lockedDown);
		EXPECT_NE(status.unavailableReason.find("--safe-mode"), std::string::npos) << status.unavailableReason;
	}
}

TEST(CliChatClientTest, runsLockedDownAndReturnsToolCalls)
{
	if(!haveFake())
		GTEST_SKIP() << "VCMI_AI_FAKE_CLAUDE not set";
	FakeCli fake("claude", "{}");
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
	FakeCli fake("claude", R"({"mode": "quota"})");
	AiRouter::ClaudeCliClient client(fake.executable.string());
	auto response = client.chat(planRequest());
	EXPECT_FALSE(response.ok);
	EXPECT_TRUE(response.outOfCredits) << response.error;
}

TEST(CliChatClientTest, detectsCodexVersionLockDownAndSignIn)
{
	if(!haveFakeCodex())
		GTEST_SKIP() << "VCMI_AI_FAKE_CODEX not set (run AI/python/tests/run_cpp_tests.sh)";
	{
		FakeCli fake("codex", "{}");
		auto status = AiRouter::detectCli("codex", true);
		EXPECT_TRUE(status.usable()) << status.unavailableReason;
		EXPECT_EQ(status.version, "0.173.0");
		EXPECT_TRUE(status.lockedDown);
		EXPECT_TRUE(status.signedIn);
	}
	{
		FakeCli fake("codex", R"({"login": "Logged in using an API key - sk-proj-***"})");
		EXPECT_NE(AiRouter::detectCli("codex", true).unavailableReason.find("API key"), std::string::npos) << "an API key bills the API, not the subscription";
	}
	{
		FakeCli fake("codex", R"({"login": "Not logged in"})");
		EXPECT_NE(AiRouter::detectCli("codex", true).unavailableReason.find("not signed in"), std::string::npos);
	}
	{
		FakeCli fake("codex", R"({"version": "0.150.2"})");
		EXPECT_NE(AiRouter::detectCli("codex", true).unavailableReason.find("not a checked version"), std::string::npos);
	}
	{
		FakeCli fake("codex", R"({"missing_feature": "shell_tool"})");
		auto status = AiRouter::detectCli("codex", true);
		EXPECT_FALSE(status.lockedDown) << "--disable accepts unknown names, so a renamed feature must be caught here";
		EXPECT_NE(status.unavailableReason.find("shell_tool"), std::string::npos) << status.unavailableReason;
	}
}

TEST(CliChatClientTest, codexRunsLockedDownAndReturnsToolCalls)
{
	if(!haveFakeCodex())
		GTEST_SKIP() << "VCMI_AI_FAKE_CODEX not set";
	FakeCli fake("codex", "{}");
	setenv("OPENAI_API_KEY", "sk-not-for-the-cli", 1);
	AiRouter::CodexCliClient client(fake.executable.string());
	auto request = planRequest();
	request.model = "gpt-6.2-astra";
	request.tools.Vector()[1]["function"]["parameters"]["properties"]["reason"]["type"].String() = "string";
	auto response = client.chat(request);
	unsetenv("OPENAI_API_KEY");

	ASSERT_TRUE(response.ok) << response.error;
	ASSERT_EQ(response.toolCalls.size(), 1);
	EXPECT_EQ(response.toolCalls[0].name, "end_turn");
	EXPECT_TRUE(response.toolCalls[0].arguments.Struct().empty()) << "an optional argument left out comes back without the null";
	EXPECT_FALSE(response.usage.costReported);
	EXPECT_EQ(response.usage.cachedInputTokens, 4000);

	auto calls = fake.calls();
	ASSERT_EQ(calls.size(), 1);
	const JsonNode & call = calls[0];
	EXPECT_TRUE(call["cwd_files"].Vector().empty()) << "the CLI runs in an empty folder";
	EXPECT_EQ(call["system"].String(), "You play.");
	auto args = argsOf(call);
	auto valueOf = [&](const std::string & flag) -> std::string
	{
		auto it = std::find(args.begin(), args.end(), flag);
		return it != args.end() && it + 1 != args.end() ? *(it + 1) : "<missing>";
	};
	EXPECT_EQ(args.front(), "exec");
	EXPECT_EQ(valueOf("--sandbox"), "read-only");
	EXPECT_EQ(valueOf("--model"), "gpt-6.2-astra");
	for(const std::string flag : {"--ignore-user-config", "--ignore-rules", "--ephemeral"})
		EXPECT_TRUE(vstd::contains(args, flag)) << flag;
	for(const std::string feature : {"shell_tool", "apps", "plugins", "computer_use", "browser_use"})
		EXPECT_NE(std::find(args.begin(), args.end(), feature), args.end()) << feature;
	EXPECT_TRUE(vstd::contains(args, "web_search=\"disabled\""));
	for(const auto & name : call["env"].Vector())
	{
		EXPECT_EQ(name.String().find("API_KEY"), std::string::npos) << name.String();
		EXPECT_EQ(name.String().find("VCMI_AI"), std::string::npos) << name.String();
	}
}

TEST(CliChatClientTest, codexUsageLimitAndIgnoredSettingsFail)
{
	if(!haveFakeCodex())
		GTEST_SKIP() << "VCMI_AI_FAKE_CODEX not set";
	{
		FakeCli fake("codex", R"({"mode": "quota"})");
		auto response = AiRouter::CodexCliClient(fake.executable.string()).chat(planRequest());
		EXPECT_FALSE(response.ok);
		EXPECT_TRUE(response.outOfCredits) << response.error;
	}
	{
		FakeCli fake("codex", R"({"mode": "unknown_config"})");
		auto response = AiRouter::CodexCliClient(fake.executable.string()).chat(planRequest());
		EXPECT_FALSE(response.ok) << "a setting of the lock-down that Codex ignores leaves something on";
		EXPECT_NE(response.error.find("locked down"), std::string::npos) << response.error;
	}
}

#ifndef VCMI_WINDOWS
TEST(CliChatClientTest, timeoutKillsTheWholeProcessTree)
{
	if(!haveFake())
		GTEST_SKIP() << "VCMI_AI_FAKE_CLAUDE not set";
	FakeCli fake("claude", R"({"mode": "slow", "slow_seconds": 30})");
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
	FakeCli fake("claude", R"({"mode": "slow", "slow_seconds": 30})");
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

TEST(CliChatClientTest, effortIsPassedOnlyWhenSet)
{
	auto claude = AiRouter::claudeArguments("opus", "high", "{}", "You play.");
	auto it = std::find(claude.begin(), claude.end(), "--effort");
	ASSERT_NE(it, claude.end());
	EXPECT_EQ(*(it + 1), "high");
	EXPECT_TRUE(vstd::contains(AiRouter::codexArguments("gpt-6.1-sol", "xhigh", "s.json", "p.txt"), "model_reasoning_effort=\"xhigh\""));

	EXPECT_FALSE(vstd::contains(AiRouter::claudeArguments("opus", "", "{}", "You play."), "--effort"));
	for(const auto & arg : AiRouter::codexArguments("gpt-6.1-sol", "", "s.json", "p.txt"))
		EXPECT_EQ(arg.find("model_reasoning_effort"), std::string::npos);
}

TEST(CliChatClientTest, outputParsing)
{
#ifdef VCMI_AI_CLI
	auto bad = AiRouter::ClaudeCliClient::parseOutput("not json", 0);
	EXPECT_FALSE(bad.ok);
	auto noStructured = AiRouter::ClaudeCliClient::parseOutput(R"({"type":"result","is_error":false,"result":"hello"})", 0);
	EXPECT_FALSE(noStructured.ok);
	auto limited = AiRouter::ClaudeCliClient::parseOutput(R"({"type":"result","is_error":true,"api_error_status":429,"result":"Too many requests"})", 1);
	EXPECT_TRUE(limited.outOfCredits);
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

	// OpenAI's strict mode: every object closed and every property required; optional ones accept null
	JsonNode tools = planTools();
	JsonNode & parameters = tools.Vector()[0]["function"]["parameters"];
	parameters["properties"]["intent"]["type"].String() = "string";
	parameters["properties"]["hero"]["type"].String() = "integer";
	parameters["properties"]["hero"]["enum"].Vector().emplace_back(static_cast<int64_t>(3));
	parameters["required"].Vector().emplace_back("intent");
	JsonNode strict = AiRouter::CodexCliClient::strictSchemaForTools(tools);
	const JsonNode & arguments = strict["properties"]["calls"]["items"]["anyOf"].Vector()[0]["properties"]["arguments"];
	EXPECT_FALSE(arguments["additionalProperties"].Bool());
	EXPECT_EQ(arguments["required"].Vector().size(), 2);
	EXPECT_TRUE(arguments["properties"]["intent"]["type"].isString());
	EXPECT_EQ(arguments["properties"]["hero"]["type"].Vector()[1].String(), "null");
	EXPECT_TRUE(arguments["properties"]["hero"]["enum"].Vector()[1].isNull());

	auto codexLimited = AiRouter::CodexCliClient::parseOutput(R"({"type":"turn.failed","error":{"message":"You've hit your usage limit."}})", 1);
	EXPECT_TRUE(codexLimited.outOfCredits);
	auto codexNoCredits = AiRouter::CodexCliClient::parseOutput(R"({"type":"error","message":"Your workspace is out of credits. Add credits to continue."})", 1);
	EXPECT_TRUE(codexNoCredits.outOfCredits);
	EXPECT_FALSE(codexNoCredits.rateLimited);
	auto codexOk = AiRouter::CodexCliClient::parseOutput(
		R"({"type":"item.completed","item":{"type":"error","message":"Code Mode is unavailable"}})" "\n"
		R"({"type":"item.completed","item":{"type":"agent_message","text":"{\"calls\":[{\"tool\":\"move\",\"arguments\":{\"hero\":3,\"accept_battle\":null}}]}"}})" "\n"
		R"({"type":"turn.completed","usage":{"input_tokens":9000,"cached_input_tokens":4000,"output_tokens":100}})" "\n", 0);
	ASSERT_TRUE(codexOk.ok) << codexOk.error;
	ASSERT_EQ(codexOk.toolCalls.size(), 1);
	EXPECT_EQ(codexOk.toolCalls[0].arguments["hero"].Integer(), 3);
	EXPECT_FALSE(codexOk.toolCalls[0].arguments.Struct().count("accept_battle"));
	EXPECT_EQ(codexOk.usage.inputTokens, 9000);
#endif

	// ids and names
	auto id = AiRouter::OpponentId::parse("cli-claude:haiku");
	ASSERT_TRUE(id.has_value());
	EXPECT_TRUE(id->isModel());
	EXPECT_TRUE(id->isSubscription());
	EXPECT_EQ(id->cli(), "claude");
	EXPECT_EQ(id->kind(), AiRouter::ModelKind::CHAT);
	EXPECT_EQ(AiRouter::displayName("cli-claude:haiku"), "Claude Code Haiku");
	EXPECT_EQ(AiRouter::displayName("cli-codex:gpt-6.2-astra"), "Codex GPT-6.2-Astra");
	EXPECT_TRUE(AiRouter::usesSubscription("composite:cli-claude:sonnet+litellm-decisions:openrouter/jev"));
	EXPECT_FALSE(AiRouter::usesSubscription("litellm:global.anthropic.claude-haiku-5-5"));
}
