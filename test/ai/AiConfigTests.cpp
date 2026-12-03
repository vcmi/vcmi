/*
 * AiConfigTests.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../../lib/ai/AiCatalog.h"
#include "../../lib/ai/AiConfig.h"

using namespace AiRouter;

namespace
{
struct TempEnvFile
{
	boost::filesystem::path path;

	explicit TempEnvFile(const std::string & text)
		: path(boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("vcmi-ai-%%%%-%%%%.env"))
	{
		std::ofstream(path.string()) << text;
	}
	~TempEnvFile()
	{
		boost::system::error_code ec;
		boost::filesystem::remove(path, ec);
	}
};

AiConfig::EnvLookup envFrom(std::map<std::string, std::string> values)
{
	return [values](const std::string & name) -> std::optional<std::string>
	{
		auto it = values.find(name);
		if(it == values.end())
			return std::nullopt;
		return it->second;
	};
}

const boost::filesystem::path noDefaultFile = "/nonexistent/vcmi-ai-test/ai.env";
}

TEST(AiConfigTest, envFileParserHandlesCommentsQuotesAndExport)
{
	auto values = AiConfig::parseEnvFile(
		"# comment\n"
		"\n"
		"VCMI_AI_ROUTER_URL=http://localhost:4000\n"
		"export VCMI_AI_BATTLES = model \n"
		"VCMI_AI_DIALOGS=\"default\"\n"
		"VCMI_AI_TRANSCRIPTS_DIR=/tmp/t # where they go\n"
		"QUOTED='a # b'\n"
		"EMPTY=\n"
		"not a line\n"
		"1BAD=x\n");
	EXPECT_EQ(values["VCMI_AI_ROUTER_URL"], "http://localhost:4000");
	EXPECT_EQ(values["VCMI_AI_BATTLES"], "model");
	EXPECT_EQ(values["VCMI_AI_DIALOGS"], "default");
	EXPECT_EQ(values["VCMI_AI_TRANSCRIPTS_DIR"], "/tmp/t");
	EXPECT_EQ(values["QUOTED"], "a # b");
	EXPECT_EQ(values["EMPTY"], "");
	EXPECT_EQ(values.count("1BAD"), 0);
}

TEST(AiConfigTest, defaultsFollowTheUsersDecisions)
{
	AiConfig config = AiConfig::resolve({}, envFrom({}), JsonNode(), noDefaultFile);
	EXPECT_DOUBLE_EQ(config.maxCostUsd(), 20);
	EXPECT_EQ(config.callTimeout(), std::chrono::seconds(60));
	EXPECT_EQ(config.turnTimeout(), std::chrono::seconds(300));
	EXPECT_EQ(config.creditRetry(), std::chrono::minutes(15));
	EXPECT_EQ(config.battles(), "");
	EXPECT_EQ(config.dialogs(), "model");
	EXPECT_EQ(config.reasoningEffort(), "low");
	EXPECT_EQ(AiConfig::resolve({}, envFrom({{"VCMI_AI_REASONING_EFFORT", "default"}}), JsonNode(), noDefaultFile).reasoningEffort(), "")
		<< "no effort is sent; each model thinks at its own default";
	EXPECT_EQ(config.setting("VCMI_AI_MAX_COST_USD").source, SettingSource::DEFAULT);
	EXPECT_EQ(config.setting("VCMI_AI_ROUTER_KEY").source, SettingSource::UNSET);
	EXPECT_FALSE(config.envFileLoaded());
	EXPECT_TRUE(config.warnings().empty()); // a missing default env file is not a problem
}

TEST(AiConfigTest, codexCallsWaitLongerUnlessTheTimeoutIsSet)
{
	const auto codex = *OpponentId::parse("cli-codex:gpt-6.2-astra");
	const auto claude = *OpponentId::parse("cli-claude:haiku");
	AiConfig defaults = AiConfig::resolve({}, envFrom({}), JsonNode(), noDefaultFile);
	EXPECT_EQ(callTimeoutFor(defaults, codex), std::chrono::seconds(120));
	EXPECT_EQ(callTimeoutFor(defaults, claude), std::chrono::seconds(60));

	AiConfig explicitTimeout = AiConfig::resolve({}, envFrom({{"VCMI_AI_CALL_TIMEOUT_S", "60"}}), JsonNode(), noDefaultFile);
	EXPECT_EQ(callTimeoutFor(explicitTimeout, codex), std::chrono::seconds(60));
}

TEST(AiConfigTest, precedenceIsFlagEnvEnvFileSettingsDefault)
{
	TempEnvFile file("VCMI_AI_MAX_COST_USD=7\nVCMI_AI_CALL_TIMEOUT_S=30\nVCMI_AI_TURN_TIMEOUT_S=200\nVCMI_AI_DIALOGS=default\n");
	JsonNode settingsNode;
	settingsNode["maxCostUsd"].Float() = 5;
	settingsNode["callTimeoutS"].Float() = 10;
	settingsNode["turnTimeoutS"].Float() = 100;
	settingsNode["maxTurnCostUsd"].Float() = 0.5;
	settingsNode["battles"].String() = "auto";

	AiConfig::CommandLine commandLine;
	commandLine.values["VCMI_AI_MAX_COST_USD"] = "9";
	commandLine.values["VCMI_AI_ENV_FILE"] = file.path.string();

	AiConfig config = AiConfig::resolve(commandLine, envFrom({{"VCMI_AI_MAX_COST_USD", "8"}, {"VCMI_AI_CALL_TIMEOUT_S", "40"}}), settingsNode, noDefaultFile);
	EXPECT_TRUE(config.envFileLoaded());
	EXPECT_DOUBLE_EQ(config.maxCostUsd(), 9); // flag beats env
	EXPECT_EQ(config.setting("VCMI_AI_MAX_COST_USD").source, SettingSource::FLAG);
	EXPECT_EQ(config.callTimeout(), std::chrono::seconds(40)); // env beats env file
	EXPECT_EQ(config.setting("VCMI_AI_CALL_TIMEOUT_S").source, SettingSource::ENV);
	EXPECT_EQ(config.turnTimeout(), std::chrono::seconds(200)); // env file beats settings
	EXPECT_EQ(config.setting("VCMI_AI_TURN_TIMEOUT_S").source, SettingSource::ENV_FILE);
	EXPECT_DOUBLE_EQ(config.maxTurnCostUsd(), 0.5); // settings beat default
	EXPECT_EQ(config.setting("VCMI_AI_MAX_TURN_COST_USD").source, SettingSource::SETTINGS);
	EXPECT_EQ(config.battles(), "auto");
	EXPECT_EQ(config.dialogs(), "default");
}

TEST(AiConfigTest, settingsEqualToTheDefaultCountAsDefault)
{
	JsonNode settingsNode;
	settingsNode["maxCostUsd"].Integer() = 20;
	settingsNode["dialogs"].String() = "model";
	AiConfig config = AiConfig::resolve({}, envFrom({}), settingsNode, noDefaultFile);
	EXPECT_EQ(config.setting("VCMI_AI_MAX_COST_USD").source, SettingSource::DEFAULT);
	EXPECT_EQ(config.setting("VCMI_AI_DIALOGS").source, SettingSource::DEFAULT);
}

TEST(AiConfigTest, envFileLocationComesFromEnvVar)
{
	TempEnvFile file("VCMI_AI_ROUTER_URL=http://router.example:4000\nVCMI_AI_ROUTER_KEY=sk-file-secret\n");
	AiConfig config = AiConfig::resolve({}, envFrom({{"VCMI_AI_ENV_FILE", file.path.string()}}), JsonNode(), noDefaultFile);
	EXPECT_EQ(config.routerUrl(), "http://router.example:4000");
	EXPECT_EQ(config.routerKey(), "sk-file-secret");
	EXPECT_EQ(config.setting("VCMI_AI_ROUTER_KEY").source, SettingSource::ENV_FILE);
}

TEST(AiConfigTest, missingExplicitEnvFileIsAWarning)
{
	AiConfig::CommandLine commandLine;
	commandLine.values["VCMI_AI_ENV_FILE"] = "/nonexistent/vcmi-ai.env";
	AiConfig config = AiConfig::resolve(commandLine, envFrom({}), JsonNode(), noDefaultFile);
	ASSERT_EQ(config.warnings().size(), 1);
	EXPECT_NE(config.warnings()[0].find("not found"), std::string::npos);
}

TEST(AiConfigTest, keyCanComeFromANamedEnvVar)
{
	TempEnvFile file("MY_OPENROUTER=sk-or-from-file\n");
	AiConfig::CommandLine commandLine;
	commandLine.values["VCMI_AI_ENV_FILE"] = file.path.string();
	commandLine.keyEnvNames["VCMI_AI_ROUTER_KEY"] = "MY_ROUTER";
	commandLine.keyEnvNames["OPENROUTER_API_KEY"] = "MY_OPENROUTER";
	commandLine.keyEnvNames["OPENAI_API_KEY"] = "NOT_SET_ANYWHERE";

	AiConfig config = AiConfig::resolve(commandLine, envFrom({{"MY_ROUTER", "sk-router"}, {"VCMI_AI_ROUTER_KEY", "sk-ignored"}}), JsonNode(), noDefaultFile);
	EXPECT_EQ(config.routerKey(), "sk-router");
	EXPECT_EQ(config.setting("VCMI_AI_ROUTER_KEY").source, SettingSource::FLAG);
	EXPECT_EQ(config.openRouterKey(), "sk-or-from-file");
	EXPECT_TRUE(config.openAiKey().empty());
	ASSERT_EQ(config.warnings().size(), 1);
	EXPECT_NE(config.warnings()[0].find("NOT_SET_ANYWHERE"), std::string::npos);
}

TEST(AiConfigTest, invalidValuesFallBackToDefaults)
{
	AiConfig config = AiConfig::resolve({}, envFrom({{"VCMI_AI_BATTLES", "sometimes"}, {"VCMI_AI_MAX_COST_USD", "-3"}, {"VCMI_AI_CALL_TIMEOUT_S", "soon"}, {"VCMI_AI_REASONING_EFFORT", "ultra"}}), JsonNode(), noDefaultFile);
	EXPECT_EQ(config.battles(), "");
	EXPECT_DOUBLE_EQ(config.maxCostUsd(), 20);
	EXPECT_EQ(config.callTimeout(), std::chrono::seconds(60));
	EXPECT_EQ(config.reasoningEffort(), "low");
	EXPECT_EQ(config.warnings().size(), 4);
}

TEST(AiConfigTest, secretsAreNeverDescribed)
{
	const std::string routerKey = "sk-router-very-secret";
	const std::string openAiKey = "sk-openai-very-secret";
	AiConfig config = AiConfig::resolve({}, envFrom({{"VCMI_AI_ROUTER_KEY", routerKey}, {"OPENAI_API_KEY", openAiKey}, {"VCMI_AI_ROUTER_URL", "https://user:pass@router.example/v1?token=abc"}}), JsonNode(), noDefaultFile);
	std::string text;
	for(const auto & line : config.describe())
		text += line + "\n";
	text += config.toJson().toCompactString();
	EXPECT_EQ(text.find(routerKey), std::string::npos);
	EXPECT_EQ(text.find(openAiKey), std::string::npos);
	EXPECT_EQ(text.find("pass"), std::string::npos);
	EXPECT_EQ(text.find("token=abc"), std::string::npos);
	EXPECT_NE(text.find("set"), std::string::npos);
	EXPECT_NE(text.find("missing"), std::string::npos);
	EXPECT_NE(text.find("https://router.example/v1"), std::string::npos);
}

TEST(AiConfigTest, opponentIdsParse)
{
	auto chat = OpponentId::parse("litellm:anthropic/claude-opus-5-5");
	ASSERT_TRUE(chat.has_value());
	EXPECT_EQ(chat->router, "litellm");
	EXPECT_EQ(chat->model, "anthropic/claude-opus-5-5");
	EXPECT_EQ(chat->kind(), ModelKind::CHAT);
	EXPECT_TRUE(chat->isModel());

	auto jev = OpponentId::parse("openrouter-decisions:typesafe/jev-1.14");
	ASSERT_TRUE(jev.has_value());
	EXPECT_EQ(jev->kind(), ModelKind::DECISION);

	auto external = OpponentId::parse("external:7777");
	ASSERT_TRUE(external.has_value());
	EXPECT_TRUE(external->isExternal());

	EXPECT_TRUE(OpponentId::parse("builtin:Nullkiller2")->isBuiltin());
	EXPECT_FALSE(OpponentId::parse("external:abc").has_value());
	EXPECT_FALSE(OpponentId::parse("external:70000").has_value());
	EXPECT_FALSE(OpponentId::parse("nosuchrouter:x").has_value());
	EXPECT_FALSE(OpponentId::parse("litellm:").has_value());
	EXPECT_FALSE(OpponentId::parse("Nullkiller2").has_value());
}
