/*
 * AiConfig.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../json/JsonNode.h"
#include "AiTypes.h"

namespace AiRouter
{
/// Where a setting's value came from. Precedence: flag > env > env file > settings > default.
enum class SettingSource
{
	FLAG,
	ENV,
	ENV_FILE,
	SETTINGS,
	DEFAULT,
	UNSET
};

DLL_LINKAGE std::string toString(SettingSource source);

struct DLL_LINKAGE SettingDefinition
{
	std::string env; ///< env var and env file key, e.g. "VCMI_AI_ROUTER_URL"
	std::string flag; ///< vcmiclient flag without dashes, e.g. "ai-router-url"; empty if none
	std::string keyEnvFlag; ///< for secrets: flag naming another env var to read the value from, e.g. "ai-router-key-env"
	std::string settingsKey; ///< key in settings["ai"]["modelOpponents"]; empty for secrets
	std::string defaultValue;
	bool secret = false; ///< never printed, logged or saved: only "set" or "missing"
	std::string description;
};

/// Configuration of AI model opponents, resolved from the command line, process env vars, an env
/// file (KEY=VALUE lines), settings.json (ai/modelOpponents, never secrets) and defaults.
/// See docs/ai/PLAN-ai-opponents.md section 9 and AI/.env.example.
class DLL_LINKAGE AiConfig
{
public:
	/// Values given on the command line
	struct CommandLine
	{
		std::map<std::string, std::string> values; ///< keyed by env var name, e.g. "VCMI_AI_BATTLES" -> "auto"
		std::map<std::string, std::string> keyEnvNames; ///< secret env var -> env var to read it from (--ai-router-key-env NAME)
	};

	/// Looks an env var up; empty optional if unset
	using EnvLookup = std::function<std::optional<std::string>(const std::string &)>;

	struct Setting
	{
		const SettingDefinition * definition = nullptr;
		std::string value;
		SettingSource source = SettingSource::UNSET;
		std::string detail; ///< e.g. "--ai-router-url", "via MY_KEY_VAR"
	};

	static const std::vector<SettingDefinition> & definitions();

	/// Command line of this process, set once by the client's entry point
	static void setCommandLine(const CommandLine & commandLine);
	static CommandLine getCommandLine();

	/// Parses KEY=VALUE lines: '#' comments, blank lines, optional "export ", optional quotes
	static std::map<std::string, std::string> parseEnvFile(const std::string & text);

	/// Default env file: ai.env in the user config folder
	static boost::filesystem::path defaultEnvFile();

	/// Resolves every setting. settingsNode: settings["ai"]["modelOpponents"] (may be null)
	static AiConfig resolve(const CommandLine & commandLine, const EnvLookup & env, const JsonNode & settingsNode, const boost::filesystem::path & defaultEnvFilePath);
	/// Resolves with this process's command line, env vars and settings
	static AiConfig load();

	const Setting & setting(const std::string & env) const;
	const std::string & get(const std::string & env) const;
	bool isSet(const std::string & env) const;
	double getNumber(const std::string & env) const;

	std::string routerUrl() const { return get("VCMI_AI_ROUTER_URL"); }
	std::string routerKey() const { return get("VCMI_AI_ROUTER_KEY"); }
	std::string anthropicKey() const { return get("ANTHROPIC_API_KEY"); }
	std::string openAiKey() const { return get("OPENAI_API_KEY"); }
	std::string openRouterKey() const { return get("OPENROUTER_API_KEY"); }
	/// "auto", "model", or empty for the per-kind default
	std::string battles() const { return get("VCMI_AI_BATTLES"); }
	/// "model" or "default"
	std::string dialogs() const { return get("VCMI_AI_DIALOGS"); }
	double maxCostUsd() const { return getNumber("VCMI_AI_MAX_COST_USD"); }
	/// 0 = no cap per turn
	double maxTurnCostUsd() const { return getNumber("VCMI_AI_MAX_TURN_COST_USD"); }
	/// Calls per game for players on a subscription CLI (W12), all together; 0 = no cap
	int64_t maxSubscriptionCalls() const { return static_cast<int64_t>(getNumber("VCMI_AI_MAX_SUBSCRIPTION_CALLS")); }
	std::chrono::milliseconds callTimeout() const;
	std::chrono::milliseconds turnTimeout() const;
	/// One of REASONING_EFFORTS, low by default; empty for "default", so each model thinks at its own default
	std::string reasoningEffort() const
	{
		const std::string effort = get("VCMI_AI_REASONING_EFFORT");
		return effort == "default" ? "" : effort;
	}
	/// How long a player that ran out of credits waits before it calls again
	std::chrono::milliseconds creditRetry() const;
	std::string transcriptsDir() const { return get("VCMI_AI_TRANSCRIPTS_DIR"); }
	/// VCMI_AI_TRANSCRIPTS_DIR, else the folder of this process's log file
	boost::filesystem::path transcriptsFolder() const;
	/// Folder of the log file (vcmiclient --logLocation), set once by the client's entry point
	static void setLogFolder(const boost::filesystem::path & folder);

	const boost::filesystem::path & envFile() const { return envFilePath; }
	bool envFileLoaded() const { return envFileFound; }
	const std::vector<std::string> & warnings() const { return problems; }

	/// One line per setting, "NAME = value  [source]"; secrets show only "set" or "missing"
	std::vector<std::string> describe() const;
	/// Same, as JSON for results files; secrets as "set"/"missing"
	JsonNode toJson() const;

private:
	std::map<std::string, Setting> settings;
	boost::filesystem::path envFilePath;
	bool envFileFound = false;
	std::vector<std::string> problems;
};

/// URL without user name, password, query or fragment, safe to print
DLL_LINKAGE std::string redactUrl(const std::string & url);
}
