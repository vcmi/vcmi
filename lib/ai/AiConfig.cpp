/*
 * AiConfig.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "AiConfig.h"

#include "../CConfigHandler.h"
#include "../VCMIDirs.h"
#include "../texts/TextOperations.h"

namespace AiRouter
{
namespace
{
std::mutex commandLineMutex;
AiConfig::CommandLine processCommandLine;

std::optional<std::string> processEnv(const std::string & name)
{
	const char * value = std::getenv(name.c_str());
	if(!value)
		return std::nullopt;
	return std::string(value);
}

bool validNumber(const std::string & text, double & value)
{
	try
	{
		size_t used = 0;
		value = std::stod(text, &used);
		return used == text.size() && std::isfinite(value) && value >= 0;
	}
	catch(const std::exception &)
	{
		return false;
	}
}

std::string settingsValueToString(const JsonNode & node)
{
	if(node.isString())
		return node.String();
	if(node.isNumber())
	{
		std::ostringstream out;
		out << (node.getType() == JsonNode::JsonType::DATA_INTEGER ? static_cast<double>(node.Integer()) : node.Float());
		return out.str();
	}
	return {};
}
}

std::string toString(SettingSource source)
{
	switch(source)
	{
		case SettingSource::FLAG: return "flag";
		case SettingSource::ENV: return "env";
		case SettingSource::ENV_FILE: return "env file";
		case SettingSource::SETTINGS: return "settings";
		case SettingSource::DEFAULT: return "default";
		default: return "unset";
	}
}

const std::vector<SettingDefinition> & AiConfig::definitions()
{
	static const std::vector<SettingDefinition> list = {
		{"VCMI_AI_ROUTER_URL", "ai-router-url", "", "routerUrl", "", false, "LiteLLM proxy base URL"},
		{"VCMI_AI_ROUTER_KEY", "ai-router-key", "ai-router-key-env", "", "", true, "router API key"},
		{"ANTHROPIC_API_KEY", "", "anthropic-key-env", "", "", true, "Anthropic key for Claude chat models without a proxy"},
		{"OPENAI_API_KEY", "", "openai-key-env", "", "", true, "OpenAI key for chat models and the Decisions API without a proxy"},
		{"OPENROUTER_API_KEY", "", "openrouter-key-env", "", "", true, "OpenRouter key for chat models and Jev without a proxy"},
		{"VCMI_AI_BATTLES", "ai-battles", "", "battles", "", false, "auto (BattleAI) or model; empty: chat auto, decision model"},
		{"VCMI_AI_DIALOGS", "ai-dialogs", "", "dialogs", "model", false, "model, or default (rule-based answers)"},
		{"VCMI_AI_MAX_COST_USD", "ai-max-cost-usd", "", "maxCostUsd", "20", false, "spend cap per game, all model players"},
		{"VCMI_AI_MAX_TURN_COST_USD", "ai-max-turn-cost-usd", "", "maxTurnCostUsd", "0", false, "spend cap per model turn, 0 = none"},
		{"VCMI_AI_MAX_SUBSCRIPTION_CALLS", "ai-max-subscription-calls", "", "maxSubscriptionCalls", "200", false, "calls per game for players on a subscription CLI, all together; 0 = none"},
		{"VCMI_AI_CALL_TIMEOUT_S", "ai-call-timeout", "", "callTimeoutS", "60", false, "seconds per model call (one retry)"},
		{"VCMI_AI_TURN_TIMEOUT_S", "ai-turn-timeout", "", "turnTimeoutS", "300", false, "seconds per model turn"},
		{"VCMI_AI_REASONING_EFFORT", "ai-reasoning-effort", "", "reasoningEffort", "low", false, "thinking effort for every model player: low, medium, high, xhigh, max, or default (each model's own)"},
		{"VCMI_AI_CREDIT_RETRY_S", "ai-credit-retry", "", "creditRetryS", "900", false, "seconds between calls while a player waits for credits or its usage window"},
		{"VCMI_AI_TRANSCRIPTS_DIR", "ai-transcripts-dir", "", "transcriptsDir", "", false, "where transcripts go; empty = log folder"},
		{"VCMI_AI_CLAUDE_CLI", "", "", "", "", false, "Claude Code executable, if not on PATH or in its usual install folders"},
		{"VCMI_AI_CODEX_CLI", "", "", "", "", false, "Codex executable, if not on PATH or in its usual install folders"},
		{"VCMI_AI_ANTHROPIC_BASE_URL", "", "", "", "https://api.anthropic.com", false, "Anthropic API root for direct chat calls (tests point it at the mock)"},
		{"VCMI_AI_OPENAI_BASE_URL", "", "", "", "https://api.openai.com", false, "OpenAI API root for direct decision calls (tests point it at the mock)"},
		{"VCMI_AI_OPENROUTER_BASE_URL", "", "", "", "https://openrouter.ai/api", false, "OpenRouter API root for direct Jev calls"},
	};
	return list;
}

void AiConfig::setCommandLine(const CommandLine & commandLine)
{
	std::lock_guard lock(commandLineMutex);
	processCommandLine = commandLine;
}

AiConfig::CommandLine AiConfig::getCommandLine()
{
	std::lock_guard lock(commandLineMutex);
	return processCommandLine;
}

std::map<std::string, std::string> AiConfig::parseEnvFile(const std::string & text)
{
	std::map<std::string, std::string> result;
	std::istringstream stream(text);
	std::string line;
	while(std::getline(stream, line))
	{
		boost::algorithm::trim(line);
		if(line.empty() || line.front() == '#')
			continue;
		if(boost::algorithm::starts_with(line, "export "))
			line = boost::algorithm::trim_copy(line.substr(7));
		auto equals = line.find('=');
		if(equals == std::string::npos || equals == 0)
			continue;
		std::string key = boost::algorithm::trim_copy(line.substr(0, equals));
		std::string value = boost::algorithm::trim_copy(line.substr(equals + 1));
		bool validKey = !key.empty() && (std::isalpha(static_cast<unsigned char>(key[0])) || key[0] == '_');
		for(char c : key)
			validKey = validKey && (std::isalnum(static_cast<unsigned char>(c)) || c == '_');
		if(!validKey)
			continue;
		if(value.size() >= 2 && (value.front() == '"' || value.front() == '\'') && value.back() == value.front())
			value = value.substr(1, value.size() - 2);
		else
		{
			// unquoted: " #" starts a comment
			auto comment = value.find(" #");
			if(comment != std::string::npos)
				value = boost::algorithm::trim_copy(value.substr(0, comment));
		}
		result[key] = value;
	}
	return result;
}

boost::filesystem::path AiConfig::defaultEnvFile()
{
	return VCMIDirs::get().userConfigPath() / "ai.env";
}

AiConfig AiConfig::resolve(const CommandLine & commandLine, const EnvLookup & env, const JsonNode & settingsNode, const boost::filesystem::path & defaultEnvFilePath)
{
	AiConfig config;

	// The env file itself: flag > env var > settings > default location
	std::string envFileSource;
	if(commandLine.values.count("VCMI_AI_ENV_FILE"))
	{
		config.envFilePath = commandLine.values.at("VCMI_AI_ENV_FILE");
		envFileSource = "--ai-env-file";
	}
	else if(auto value = env("VCMI_AI_ENV_FILE"))
	{
		config.envFilePath = *value;
		envFileSource = "VCMI_AI_ENV_FILE";
	}
	else if(settingsNode["envFile"].isString() && !settingsNode["envFile"].String().empty())
	{
		config.envFilePath = settingsNode["envFile"].String();
		envFileSource = "settings";
	}
	else
		config.envFilePath = defaultEnvFilePath;

	std::map<std::string, std::string> fileValues;
	if(!config.envFilePath.empty() && boost::filesystem::is_regular_file(config.envFilePath))
	{
		std::ifstream file(config.envFilePath.string());
		std::stringstream buffer;
		buffer << file.rdbuf();
		fileValues = parseEnvFile(buffer.str());
		config.envFileFound = true;
	}
	else if(!envFileSource.empty())
		config.problems.push_back("env file from " + envFileSource + " not found: " + TextOperations::filesystemPathToUtf8(config.envFilePath));

	auto fromEnvOrFile = [&](const std::string & name, std::string & value, SettingSource & source) -> bool
	{
		if(auto envValue = env(name); envValue && !envValue->empty())
		{
			value = *envValue;
			source = SettingSource::ENV;
			return true;
		}
		auto it = fileValues.find(name);
		if(it != fileValues.end() && !it->second.empty())
		{
			value = it->second;
			source = SettingSource::ENV_FILE;
			return true;
		}
		return false;
	};

	for(const auto & definition : definitions())
	{
		Setting setting;
		setting.definition = &definition;

		auto keyEnv = commandLine.keyEnvNames.find(definition.env);
		if(commandLine.values.count(definition.env))
		{
			setting.value = commandLine.values.at(definition.env);
			setting.source = SettingSource::FLAG;
			setting.detail = "--" + definition.flag;
		}
		else if(keyEnv != commandLine.keyEnvNames.end())
		{
			SettingSource indirectSource;
			if(fromEnvOrFile(keyEnv->second, setting.value, indirectSource))
			{
				setting.source = SettingSource::FLAG;
				setting.detail = "--" + definition.keyEnvFlag + " " + keyEnv->second + " (" + toString(indirectSource) + ")";
			}
			else
				config.problems.push_back("--" + definition.keyEnvFlag + ": " + keyEnv->second + " is not set");
		}
		else if(fromEnvOrFile(definition.env, setting.value, setting.source))
		{
		}
		else if(!definition.settingsKey.empty())
		{
			// settings.json is filled with the schema defaults, so only a different value counts as set there
			std::string value = settingsValueToString(settingsNode[definition.settingsKey]);
			double number = 0;
			double defaultNumber = 0;
			bool sameNumber = validNumber(value, number) && validNumber(definition.defaultValue, defaultNumber) && number == defaultNumber;
			if(!value.empty() && value != definition.defaultValue && !sameNumber)
			{
				setting.value = value;
				setting.source = SettingSource::SETTINGS;
			}
		}

		if(setting.source == SettingSource::UNSET && !definition.defaultValue.empty())
		{
			setting.value = definition.defaultValue;
			setting.source = SettingSource::DEFAULT;
		}

		// Validation: a bad value is reported and replaced by the default, never fatal
		auto reject = [&](const std::string & why)
		{
			config.problems.push_back(definition.env + " from " + toString(setting.source) + ": " + why + ", using the default");
			setting.value = definition.defaultValue;
			setting.source = definition.defaultValue.empty() ? SettingSource::UNSET : SettingSource::DEFAULT;
			setting.detail.clear();
		};
		if(definition.env == "VCMI_AI_BATTLES" && !setting.value.empty() && setting.value != "auto" && setting.value != "model")
			reject("'" + setting.value + "' is not auto or model");
		if(definition.env == "VCMI_AI_DIALOGS" && setting.value != "model" && setting.value != "default")
			reject("'" + setting.value + "' is not model or default");
		if(definition.env == "VCMI_AI_REASONING_EFFORT" && setting.value != "default" && !vstd::contains(REASONING_EFFORTS, setting.value))
			reject("'" + setting.value + "' is not low, medium, high, xhigh, max or default");
		if(definition.settingsKey.size() && !definition.defaultValue.empty() && std::isdigit(static_cast<unsigned char>(definition.defaultValue[0])))
		{
			double number = 0;
			if(!validNumber(setting.value, number))
				reject("'" + setting.value + "' is not a non-negative number");
		}

		config.settings[definition.env] = setting;
	}
	return config;
}

AiConfig AiConfig::load()
{
	return resolve(getCommandLine(), processEnv, ::settings["ai"]["modelOpponents"], defaultEnvFile());
}

const AiConfig::Setting & AiConfig::setting(const std::string & env) const
{
	static const Setting unknown;
	auto it = settings.find(env);
	return it == settings.end() ? unknown : it->second;
}

const std::string & AiConfig::get(const std::string & env) const
{
	return setting(env).value;
}

bool AiConfig::isSet(const std::string & env) const
{
	return !get(env).empty();
}

double AiConfig::getNumber(const std::string & env) const
{
	double value = 0;
	return validNumber(get(env), value) ? value : 0;
}

std::chrono::milliseconds AiConfig::callTimeout() const
{
	return std::chrono::milliseconds(static_cast<int64_t>(getNumber("VCMI_AI_CALL_TIMEOUT_S") * 1000));
}

std::chrono::milliseconds AiConfig::turnTimeout() const
{
	return std::chrono::milliseconds(static_cast<int64_t>(getNumber("VCMI_AI_TURN_TIMEOUT_S") * 1000));
}

std::chrono::milliseconds AiConfig::creditRetry() const
{
	return std::chrono::milliseconds(static_cast<int64_t>(getNumber("VCMI_AI_CREDIT_RETRY_S") * 1000));
}

namespace
{
std::mutex logFolderMutex;
boost::filesystem::path logFolderPath;
}

void AiConfig::setLogFolder(const boost::filesystem::path & folder)
{
	std::lock_guard lock(logFolderMutex);
	logFolderPath = folder;
}

boost::filesystem::path AiConfig::transcriptsFolder() const
{
	if(!transcriptsDir().empty())
		return boost::filesystem::path(transcriptsDir());
	std::lock_guard lock(logFolderMutex);
	return logFolderPath.empty() ? VCMIDirs::get().userLogsPath() : logFolderPath;
}

std::vector<std::string> AiConfig::describe() const
{
	std::vector<std::string> lines;
	for(const auto & definition : definitions())
	{
		const Setting & s = setting(definition.env);
		std::string value;
		if(definition.secret)
			value = s.value.empty() ? "missing" : "set";
		else if(boost::algorithm::ends_with(definition.env, "_URL"))
			value = s.value.empty() ? "(none)" : redactUrl(s.value);
		else
			value = s.value.empty() ? "(none)" : s.value;

		std::string source = toString(s.source);
		if(!s.detail.empty())
			source += " " + s.detail;
		std::string name = definition.env;
		name.resize(std::max<size_t>(name.size(), 26), ' ');
		std::string shown = value;
		shown.resize(std::max<size_t>(shown.size(), 28), ' ');
		lines.push_back(name + " = " + shown + " [" + source + "]");
	}
	return lines;
}

JsonNode AiConfig::toJson() const
{
	JsonNode result;
	for(const auto & definition : definitions())
	{
		const Setting & s = setting(definition.env);
		JsonNode entry;
		if(definition.secret)
			entry["value"].String() = s.value.empty() ? "missing" : "set";
		else if(boost::algorithm::ends_with(definition.env, "_URL"))
			entry["value"].String() = redactUrl(s.value);
		else
			entry["value"].String() = s.value;
		entry["source"].String() = toString(s.source);
		result[definition.env] = entry;
	}
	return result;
}

std::string redactUrl(const std::string & url)
{
	std::string result = url;
	auto cut = result.find_first_of("?#");
	if(cut != std::string::npos)
		result.resize(cut);
	auto scheme = result.find("://");
	auto hostStart = scheme == std::string::npos ? 0 : scheme + 3;
	auto at = result.find('@', hostStart);
	auto slash = result.find('/', hostStart);
	if(at != std::string::npos && (slash == std::string::npos || at < slash))
		result.erase(hostStart, at - hostStart + 1);
	return result;
}
}
