/*
 * CliChatClient.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "CliChatClient.h"

#ifdef VCMI_AI_CLI

#include "AiConfig.h"
#include "AiHttp.h"
#include "../network/HttpClient.h"

#include <regex>

#include <boost/version.hpp>
#if BOOST_VERSION >= 108600
#include <boost/process/v1/args.hpp>
#include <boost/process/v1/child.hpp>
#include <boost/process/v1/env.hpp>
#include <boost/process/v1/exe.hpp>
#include <boost/process/v1/group.hpp>
#include <boost/process/v1/io.hpp>
#include <boost/process/v1/search_path.hpp>
#include <boost/process/v1/start_dir.hpp>
namespace bp = boost::process::v1;
#else
#include <boost/process/args.hpp>
#include <boost/process/child.hpp>
#include <boost/process/env.hpp>
#include <boost/process/exe.hpp>
#include <boost/process/group.hpp>
#include <boost/process/io.hpp>
#include <boost/process/search_path.hpp>
#include <boost/process/start_dir.hpp>
namespace bp = boost::process;
#endif

#endif

namespace AiRouter
{
namespace
{
/// Codex features that give the model tools, skills or other context; all are turned off for a call.
/// Checked with Codex 0.173.0 (docs/ai/PLAN-ai-opponents.md, W12)
const std::vector<std::string> CODEX_DISABLED_FEATURES = {
	"apps", "plugins", "remote_plugin", "plugin_sharing", "shell_tool", "unified_exec", "code_mode_host", "image_generation", "view_image",
	"browser_use", "browser_use_external", "in_app_browser", "computer_use", "multi_agent", "multi_agent_v2", "runtime_agent_instances",
	"goals", "skill_search", "skill_mcp_dependency_install", "sleep_tool", "hooks", "tool_suggest", "incremental_tools", "mentions_v2",
	"send_message_to_user_async", "memories", "request_permissions_tool"
};

/// A TOML basic string, for "-c key=value" overrides
std::string tomlString(const std::string & text)
{
	std::string result = "\"";
	for(char c : text)
	{
		if(c == '\\' || c == '"')
			result += '\\';
		result += c;
	}
	return result + "\"";
}
}

std::vector<std::string> cliModels(const std::string & cli)
{
	if(cli == "claude")
		return {"haiku", "sonnet", "opus"};
#ifdef VCMI_AI_CLI
	// the models the player's account offers, as Codex last fetched them; empty when it never did
	boost::filesystem::path home;
	if(const char * codexHome = std::getenv("CODEX_HOME"))
		home = codexHome;
	else if(const char * userHome = std::getenv("HOME"))
		home = boost::filesystem::path(userHome) / ".codex";
	std::ifstream file((home / "models_cache.json").string(), std::ios::binary);
	const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	JsonNode cache;
	std::string parseError;
	std::vector<std::string> models;
	if(!text.empty() && parseJson(text, cache, parseError))
		for(const auto & model : cache["models"].Vector())
			if(model["visibility"].String() == "list" && !model["slug"].String().empty())
				models.push_back(model["slug"].String());
	return models;
#else
	return {};
#endif
}

std::vector<std::string> claudeArguments(const std::string & model, const std::string & effort, const std::string & schema, const std::string & system)
{
	// Checked with Claude Code 2.1.309 (docs/ai/PLAN-ai-opponents.md, W12): the model sees only the
	// structured-output tool, no MCP server, no setting file, no CLAUDE.md, skills or hooks
	std::vector<std::string> args = {
		"-p",
		"--output-format", "json",
		"--json-schema", schema,
		"--model", model,
		"--tools", "",
		"--strict-mcp-config", "--mcp-config", "{\"mcpServers\":{}}",
		"--safe-mode",
		"--restricted",
		"--setting-sources", "",
		"--no-session-persistence",
		"--permission-mode", "dontAsk",
		"--permission-prompts", "none",
		"--disable-slash-commands",
		"--no-chrome",
		"--system-prompt", system,
	};
	if(!effort.empty())
	{
		args.emplace_back("--effort");
		args.push_back(effort);
	}
	return args;
}

std::vector<std::string> codexArguments(const std::string & model, const std::string & effort, const std::string & schemaFile, const std::string & systemFile)
{
	// Checked with Codex 0.173.0 (docs/ai/PLAN-ai-opponents.md, W12): no user config, rules, AGENTS.md, skills or
	// session files; every tool feature off, code mode fails closed and sub-agents cannot start; read-only sandbox
	std::vector<std::string> args = {
		"exec",
		"--json",
		"--color", "never",
		"--output-schema", schemaFile,
		"--ignore-user-config",
		"--ignore-rules",
		"--ephemeral",
		"--skip-git-repo-check",
		"--sandbox", "read-only",
	};
	for(const auto & feature : CODEX_DISABLED_FEATURES)
	{
		args.emplace_back("--disable");
		args.push_back(feature);
	}
	for(const std::string setting : {
		"web_search=\"disabled\"", "project_doc_max_bytes=0", "skills.include_instructions=false",
		"tools.experimental_request_user_input.enabled=false", "tools.update_plan.enabled=false",
		"agents.max_concurrent_threads_per_session=1", "include_permissions_instructions=false", "include_apps_instructions=false",
		"include_collaboration_mode_instructions=false", "include_environment_context=false", "check_for_update_on_startup=false"})
	{
		args.emplace_back("-c");
		args.push_back(setting);
	}
	args.emplace_back("-c");
	args.push_back("model_instructions_file=" + tomlString(systemFile));
	if(!effort.empty())
	{
		args.emplace_back("-c");
		args.push_back("model_reasoning_effort=" + tomlString(effort));
	}
	if(model != "default")
	{
		args.emplace_back("--model");
		args.push_back(model);
	}
	args.emplace_back("-");
	return args;
}

#ifdef VCMI_AI_CLI

namespace
{
/// A CLI's error says the subscription's usage window or the workspace's credits are used up
bool isUsageLimit(const std::string & text)
{
	const std::string lower = boost::algorithm::to_lower_copy(text);
	return lower.find("limit") != std::string::npos || lower.find("rate") != std::string::npos || lower.find("quota") != std::string::npos
		|| lower.find("credit") != std::string::npos || lower.find("429") != std::string::npos || lower.find("too many requests") != std::string::npos;
}

/// The oldest Claude Code checked; newer 2.x versions are accepted when --help still lists every flag
constexpr std::array<int, 3> MIN_CLAUDE_VERSION = {2, 1, 309};
constexpr int MAX_CLAUDE_MAJOR = 2;
/// What --help must list for the lock-down to work
const std::vector<std::string> REQUIRED_CLAUDE_FLAGS = {
	"--print", "--output-format", "--json-schema", "--model", "--tools", "--strict-mcp-config", "--mcp-config", "--safe-mode",
	"--restricted", "--setting-sources", "--no-session-persistence", "--permission-mode", "dontAsk", "--permission-prompts",
	"--disable-slash-commands", "--no-chrome", "--system-prompt"
};
/// The oldest Codex checked; newer 0.x versions are accepted when they still offer every flag and feature
constexpr std::array<int, 3> MIN_CODEX_VERSION = {0, 173, 0};
constexpr int MAX_CODEX_MAJOR = 0;
/// What "codex exec --help" must list for the lock-down to work
const std::vector<std::string> REQUIRED_CODEX_FLAGS = {
	"--json", "--color", "--output-schema", "--ignore-user-config", "--ignore-rules", "--ephemeral", "--skip-git-repo-check",
	"--sandbox", "read-only", "--disable", "--config", "--model"
};
constexpr auto STATUS_TTL = std::chrono::seconds(60);
constexpr size_t MAX_ERROR_CHARS = 300;

struct ProcessResult
{
	bool started = false;
	int exitCode = -1;
	bool timedOut = false;
	bool cancelled = false;
	std::string out;
	std::string err;
	std::string error; ///< why the process did not start
};

std::string readFile(const boost::filesystem::path & path)
{
	std::ifstream file(path.string(), std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

/// The environment the CLI gets: what it needs to run and to find the player's own sign-in, nothing
/// else (no API keys, no router settings)
bp::environment cliEnvironment(const boost::filesystem::path & executable)
{
	static const std::vector<std::string> passed = {
		"HOME", "USER", "LOGNAME", "LANG", "LC_ALL", "TMPDIR", "TEMP", "TMP", "SHELL", "XDG_CONFIG_HOME", "XDG_DATA_HOME",
		"XDG_RUNTIME_DIR", "CLAUDE_CONFIG_DIR", "CODEX_HOME", "USERPROFILE", "APPDATA", "LOCALAPPDATA", "SystemRoot", "SYSTEMROOT",
		"windir", "ComSpec", "PATHEXT", "HOMEDRIVE", "HOMEPATH"
	};
	bp::environment env;
	for(const auto & name : passed)
		if(const char * value = std::getenv(name.c_str()))
			env[name] = value;
#ifdef VCMI_WINDOWS
	const std::string separator = ";";
#else
	const std::string separator = ":";
#endif
	// a game started from the desktop has a short PATH; npm installs need node next to the CLI
	std::string path = executable.parent_path().string();
	if(const char * value = std::getenv("PATH"))
		path += separator + value;
#ifndef VCMI_WINDOWS
	path += separator + "/opt/homebrew/bin" + separator + "/usr/local/bin" + separator + "/usr/bin" + separator + "/bin";
#endif
	env["PATH"] = path;
	env["DISABLE_AUTOUPDATER"] = "1";
	env["CLAUDE_CODE_DISABLE_NONESSENTIAL_TRAFFIC"] = "1";
	return env;
}

/// Runs the executable without a shell, in an empty temporary folder, with stdin from a file;
/// on timeout or cancellation the whole process group (job object on Windows) is killed.
/// files are written next to the stdin file, outside the working folder; makeArgs gets that folder.
ProcessResult runProcess(const boost::filesystem::path & executable, const std::function<std::vector<std::string>(const boost::filesystem::path &)> & makeArgs,
	const std::string & input, const std::map<std::string, std::string> & files, std::chrono::milliseconds timeout,
	const std::shared_ptr<HttpCancellation> & cancellation)
{
	ProcessResult result;
	boost::system::error_code fsError;
	const auto base = boost::filesystem::temp_directory_path(fsError) / boost::filesystem::unique_path("vcmi-ai-cli-%%%%%%%%");
	const auto work = base / "work";
	const auto io = base / "io";
	boost::filesystem::create_directories(work, fsError);
	boost::filesystem::create_directories(io, fsError);
	if(fsError)
	{
		result.error = "cannot create a temporary folder: " + fsError.message();
		return result;
	}
	{
		std::ofstream file((io / "in.txt").string(), std::ios::binary);
		file << input;
	}
	for(const auto & [name, content] : files)
	{
		std::ofstream file((io / name).string(), std::ios::binary);
		file << content;
	}
	const std::vector<std::string> args = makeArgs(io);

	try
	{
		std::error_code ec;
		bp::group group;
		bp::child child(bp::exe = executable.string(), bp::args = args, bp::start_dir = work.string(), cliEnvironment(executable),
			bp::std_in < (io / "in.txt").string(), bp::std_out > (io / "out.txt").string(), bp::std_err > (io / "err.txt").string(), group, ec);
		if(ec)
			result.error = "cannot start " + executable.filename().string() + ": " + ec.message();
		else
		{
			result.started = true;
			const auto started = std::chrono::steady_clock::now();
			while(child.running(ec))
			{
				if(std::chrono::steady_clock::now() - started > timeout)
				{
					result.timedOut = true;
					break;
				}
				if(cancellation && cancellation->isCancelled())
				{
					result.cancelled = true;
					break;
				}
				std::this_thread::sleep_for(std::chrono::milliseconds(20));
			}
			if(result.timedOut || result.cancelled)
				group.terminate(ec);
			child.wait(ec);
			result.exitCode = child.exit_code();
		}
	}
	catch(const std::exception & e)
	{
		result.error = std::string("cannot run the CLI: ") + e.what();
	}

	result.out = readFile(io / "out.txt");
	result.err = readFile(io / "err.txt");
	boost::filesystem::remove_all(base, fsError);
	return result;
}

ProcessResult runProcess(const boost::filesystem::path & executable, const std::vector<std::string> & args, const std::string & input,
	std::chrono::milliseconds timeout, const std::shared_ptr<HttpCancellation> & cancellation)
{
	return runProcess(executable, [&args](const boost::filesystem::path &){ return args; }, input, {}, timeout, cancellation);
}

bool forbiddenLauncher(const boost::filesystem::path & path)
{
	// .cmd and .bat files need a shell (cmd.exe) to run
	auto extension = boost::algorithm::to_lower_copy(path.extension().string());
	return extension == ".cmd" || extension == ".bat" || extension == ".ps1";
}

boost::filesystem::path findExecutable(const std::string & cli)
{
	// test hook and escape hatch for unusual installs: VCMI_AI_CLAUDE_CLI / VCMI_AI_CODEX_CLI
	const std::string configured = AiConfig::load().get("VCMI_AI_" + boost::algorithm::to_upper_copy(cli) + "_CLI");
	if(!configured.empty())
		return boost::filesystem::path(configured);

	std::vector<boost::filesystem::path> candidates;
	try
	{
		auto found = bp::search_path(cli);
		if(!found.empty())
			candidates.emplace_back(found.string());
	}
	catch(const std::exception &)
	{
		// PATH could not be read; the usual install folders follow
	}
	const char * home = std::getenv("HOME");
	if(!home)
		home = std::getenv("USERPROFILE");
	const std::string homeDir = home ? home : "";
#ifdef VCMI_WINDOWS
	const std::string name = cli + ".exe";
#else
	const std::string name = cli;
#endif
	if(!homeDir.empty())
	{
		candidates.push_back(boost::filesystem::path(homeDir) / ".local" / "bin" / name);
		candidates.push_back(boost::filesystem::path(homeDir) / ".claude" / "local" / name);
		candidates.push_back(boost::filesystem::path(homeDir) / ".npm-global" / "bin" / name);
	}
#ifndef VCMI_WINDOWS
	candidates.emplace_back("/opt/homebrew/bin/" + name);
	candidates.emplace_back("/usr/local/bin/" + name);
#endif
	boost::system::error_code ec;
	for(const auto & candidate : candidates)
		if(boost::filesystem::is_regular_file(candidate, ec) && !forbiddenLauncher(candidate))
			return candidate;
	return {};
}

std::optional<std::array<int, 3>> parseVersion(const std::string & text)
{
	static const std::regex pattern(R"((\d+)\.(\d+)\.(\d+))");
	std::smatch match;
	if(!std::regex_search(text, match, pattern))
		return std::nullopt;
	return std::array<int, 3>{std::stoi(match[1]), std::stoi(match[2]), std::stoi(match[3])};
}

CliStatus detectClaude(const boost::filesystem::path & executable)
{
	CliStatus status;
	status.cli = "claude";
	status.installed = true;
	status.path = executable.string();
	const auto timeout = std::chrono::seconds(15);

	ProcessResult version = runProcess(executable, {"--version"}, "", timeout, nullptr);
	auto parsed = parseVersion(version.out);
	if(!version.started || version.exitCode != 0 || !parsed)
	{
		status.unavailableReason = "the Claude Code CLI did not report its version";
		return status;
	}
	status.version = std::to_string((*parsed)[0]) + "." + std::to_string((*parsed)[1]) + "." + std::to_string((*parsed)[2]);
	if(*parsed < MIN_CLAUDE_VERSION || (*parsed)[0] > MAX_CLAUDE_MAJOR)
	{
		status.unavailableReason = "Claude Code " + status.version + " is not a checked version (2.1.309 or a later 2.x is needed)";
		return status;
	}

	ProcessResult help = runProcess(executable, {"--help"}, "", timeout, nullptr);
	for(const auto & flag : REQUIRED_CLAUDE_FLAGS)
	{
		if(help.out.find(flag) == std::string::npos)
		{
			status.unavailableReason = "Claude Code " + status.version + " cannot be locked down (no " + flag + ")";
			return status;
		}
	}
	status.lockedDown = true;

	// Only "loggedIn" is read; the rest (account details) is dropped unread
	ProcessResult auth = runProcess(executable, {"auth", "status", "--json"}, "", timeout, nullptr);
	JsonNode authJson;
	std::string parseError;
	if(auth.started && parseJson(auth.out, authJson, parseError) && authJson["loggedIn"].isBool())
		status.signedIn = authJson["loggedIn"].Bool();
	if(!status.signedIn)
		status.unavailableReason = "not signed in to Claude Code (run \"claude\" once and sign in)";
	return status;
}

CliStatus detectCodex(const boost::filesystem::path & executable)
{
	CliStatus status;
	status.cli = "codex";
	status.installed = true;
	status.path = executable.string();
	const auto timeout = std::chrono::seconds(15);

	ProcessResult version = runProcess(executable, {"--version"}, "", timeout, nullptr);
	auto parsed = parseVersion(version.out);
	if(!version.started || version.exitCode != 0 || !parsed)
	{
		status.unavailableReason = "the Codex CLI did not report its version";
		return status;
	}
	status.version = std::to_string((*parsed)[0]) + "." + std::to_string((*parsed)[1]) + "." + std::to_string((*parsed)[2]);
	if(*parsed < MIN_CODEX_VERSION || (*parsed)[0] > MAX_CODEX_MAJOR)
	{
		status.unavailableReason = "Codex " + status.version + " is not a checked version (0.173.0 or a later 0.x is needed)";
		return status;
	}

	ProcessResult help = runProcess(executable, {"exec", "--help"}, "", timeout, nullptr);
	for(const auto & flag : REQUIRED_CODEX_FLAGS)
	{
		if(help.out.find(flag) == std::string::npos)
		{
			status.unavailableReason = "Codex " + status.version + " cannot be locked down (no " + flag + ")";
			return status;
		}
	}
	// "--disable" accepts unknown names, so a renamed feature would stay on unnoticed
	ProcessResult features = runProcess(executable, {"features", "list"}, "", timeout, nullptr);
	std::set<std::string> known;
	std::istringstream lines(features.out);
	for(std::string line; std::getline(lines, line);)
	{
		std::istringstream words(line);
		std::string name;
		if(words >> name)
			known.insert(name);
	}
	for(const auto & feature : CODEX_DISABLED_FEATURES)
	{
		if(!known.count(feature))
		{
			status.unavailableReason = "Codex " + status.version + " cannot be locked down (no feature " + feature + ")";
			return status;
		}
	}
	status.lockedDown = true;

	// Only the sign-in method is read; an API key would bill the player's API account instead of the subscription
	ProcessResult login = runProcess(executable, {"login", "status"}, "", timeout, nullptr);
	const std::string text = login.out + login.err;
	if(!login.started || login.exitCode != 0 || text.find("Logged in") == std::string::npos)
		status.unavailableReason = "not signed in to Codex (run \"codex login\" once)";
	else if(text.find("ChatGPT") == std::string::npos)
		status.unavailableReason = "Codex is signed in with an API key, not a ChatGPT subscription";
	else
		status.signedIn = true;
	return status;
}

CliStatus detectUncached(const std::string & cli)
{
	CliStatus status;
	status.cli = cli;
	const auto executable = findExecutable(cli);
	if(executable.empty())
	{
		status.unavailableReason = "not installed";
		return status;
	}
	if(cli == "claude")
		return detectClaude(executable);
	return detectCodex(executable);
}
}

CliStatus detectCli(const std::string & cli, bool force)
{
	static std::mutex mx;
	static std::map<std::string, std::pair<CliStatus, std::chrono::steady_clock::time_point>> cache;
	{
		std::lock_guard lock(mx);
		auto it = cache.find(cli);
		if(!force && it != cache.end() && std::chrono::steady_clock::now() - it->second.second < STATUS_TTL)
			return it->second.first;
	}
	CliStatus status = detectUncached(cli);
	std::lock_guard lock(mx);
	cache[cli] = {status, std::chrono::steady_clock::now()};
	return status;
}

ClaudeCliClient::ClaudeCliClient(const std::string & executable)
	: executable(executable)
{
}

JsonNode ClaudeCliClient::schemaForTools(const JsonNode & tools)
{
	JsonNode schema;
	schema["type"].String() = "object";
	schema["additionalProperties"].Bool() = false;
	if(tools.Vector().empty())
	{
		schema["properties"]["text"]["type"].String() = "string";
		schema["required"].Vector().emplace_back("text");
		return schema;
	}
	JsonNode & calls = schema["properties"]["calls"];
	calls["type"].String() = "array";
	calls["description"].String() = "The tool calls, in order";
	JsonNode & variants = calls["items"]["anyOf"];
	variants.Vector();
	for(const auto & tool : tools.Vector())
	{
		const JsonNode & function = tool["function"];
		JsonNode variant;
		variant["type"].String() = "object";
		variant["additionalProperties"].Bool() = false;
		if(!function["description"].String().empty())
			variant["description"].String() = function["description"].String();
		variant["properties"]["tool"]["type"].String() = "string";
		variant["properties"]["tool"]["enum"].Vector().emplace_back(function["name"].String());
		variant["properties"]["arguments"] = function["parameters"].isNull() ? JsonNode() : function["parameters"];
		if(variant["properties"]["arguments"].isNull())
			variant["properties"]["arguments"]["type"].String() = "object";
		variant["required"].Vector().emplace_back("tool");
		variant["required"].Vector().emplace_back("arguments");
		variants.Vector().push_back(variant);
	}
	schema["required"].Vector().emplace_back("calls");
	return schema;
}

std::string ClaudeCliClient::promptFor(const JsonNode & messages)
{
	std::string prompt;
	for(const auto & message : messages.Vector())
	{
		const std::string & role = message["role"].String();
		if(role == "system")
			continue;
		std::string text = message["content"].isString() ? message["content"].String() : message["content"].toCompactString();
		if(role == "assistant")
			text = "Your earlier answer:\n" + text;
		else if(role == "tool")
			text = "Result of your call:\n" + text;
		prompt += (prompt.empty() ? "" : "\n\n") + text;
	}
	return prompt;
}

ChatResponse ClaudeCliClient::parseOutput(const std::string & output, int exitCode)
{
	ChatResponse response;
	JsonNode json;
	std::string parseError;
	if(!parseJson(output, json, parseError) || !json.isStruct())
	{
		response.error = "the Claude Code CLI gave no JSON result (exit code " + std::to_string(exitCode) + ")";
		return response;
	}

	const JsonNode & usage = json["usage"];
	const auto cacheRead = static_cast<int64_t>(numberOf(usage["cache_read_input_tokens"]));
	response.usage.inputTokens = static_cast<int64_t>(numberOf(usage["input_tokens"]) + numberOf(usage["cache_creation_input_tokens"])) + cacheRead;
	response.usage.cachedInputTokens = cacheRead;
	response.usage.outputTokens = static_cast<int64_t>(numberOf(usage["output_tokens"]));
	// what the call would cost on the API; the game's budget does not count it for subscriptions
	response.usage.costUsd = numberOf(json["total_cost_usd"]);
	response.usage.costReported = json["total_cost_usd"].isNumber();
	response.finishReason = json["stop_reason"].isString() ? json["stop_reason"].String() : "";

	if(json["is_error"].Bool() || exitCode != 0)
	{
		std::string text = json["result"].isString() ? json["result"].String() : json["subtype"].String();
		if(text.size() > MAX_ERROR_CHARS)
			text = text.substr(0, MAX_ERROR_CHARS) + "...";
		const std::string lower = boost::algorithm::to_lower_copy(text);
		response.outOfCredits = numberOf(json["api_error_status"]) == 429 || isUsageLimit(text);
		response.error = "Claude Code: " + (text.empty() ? "error, exit code " + std::to_string(exitCode) : text);
		return response;
	}

	const JsonNode & structured = json["structured_output"];
	if(!structured.isStruct())
	{
		response.error = "the Claude Code CLI returned no structured output";
		return response;
	}
	response.ok = true;
	response.message["role"].String() = "assistant";
	response.message["content"].String() = structured.toCompactString();
	if(structured["text"].isString())
		response.content = structured["text"].String();
	int index = 0;
	for(const auto & call : structured["calls"].Vector())
	{
		ToolCall toolCall;
		toolCall.id = "cli_call_" + std::to_string(++index);
		toolCall.name = call["tool"].String();
		toolCall.arguments = call["arguments"];
		toolCall.rawArguments = call["arguments"].toCompactString();
		response.toolCalls.push_back(toolCall);
	}
	return response;
}

namespace
{
std::string systemPromptOf(const ChatRequest & request)
{
	std::string system;
	for(const auto & message : request.messages.Vector())
		if(message["role"].String() == "system")
			system += (system.empty() ? "" : "\n\n") + message["content"].String();
	return system;
}

/// The prompt on stdin; the game's prompts are written for tool calling, so it says how tool calls are written here
std::string promptWithTools(const ChatRequest & request)
{
	std::string prompt = ClaudeCliClient::promptFor(request.messages);
	if(!request.tools.Vector().empty())
	{
		prompt += "\n\nAnswer with the JSON object only. Write each tool call as an entry of \"calls\", in the order to run them: "
			"{\"tool\": <tool name>, \"arguments\": {...}}. The tools:";
		for(const auto & tool : request.tools.Vector())
			prompt += "\n- " + tool["function"]["name"].String() + ": " + tool["function"]["description"].String();
	}
	return prompt;
}

ChatResponse responseOf(const ProcessResult & process, const ChatRequest & request, const std::string & cliName,
	const std::function<ChatResponse(const std::string &, int)> & parse)
{
	ChatResponse response;
	if(!process.started)
		response.error = process.error;
	else if(process.cancelled)
		response.error = "cancelled";
	else if(process.timedOut)
		response.error = "the " + cliName + " CLI did not answer within " + std::to_string(request.timeout.count() / 1000) + " s";
	else
		response = parse(process.out, process.exitCode);
	return response;
}

std::string shortened(std::string text)
{
	if(text.size() > MAX_ERROR_CHARS)
		text = text.substr(0, MAX_ERROR_CHARS) + "...";
	return text;
}

/// Closes every object and makes every property required; optional ones also accept null
void makeStrict(JsonNode & schema)
{
	if(!schema.isStruct())
		return;
	auto & fields = schema.Struct();
	if(fields.count("anyOf"))
		for(auto & variant : fields.at("anyOf").Vector())
			makeStrict(variant);
	if(fields.count("items"))
		makeStrict(fields.at("items"));
	if(!fields.count("type") || !fields.at("type").isString() || fields.at("type").String() != "object")
		return;

	std::set<std::string> required;
	if(fields.count("required"))
		for(const auto & name : fields.at("required").Vector())
			required.insert(name.String());
	JsonNode & properties = schema["properties"];
	properties.Struct();
	JsonNode & allRequired = schema["required"];
	allRequired.Vector().clear();
	for(auto & [name, property] : properties.Struct())
	{
		makeStrict(property);
		if(!required.count(name) && property.isStruct() && property.Struct().count("type") && property["type"].isString())
		{
			JsonNode types;
			types.Vector().push_back(property["type"]);
			types.Vector().emplace_back("null");
			property["type"] = types;
			if(property.Struct().count("enum"))
				property["enum"].Vector().emplace_back();
		}
		allRequired.Vector().emplace_back(name);
	}
	schema["additionalProperties"].Bool() = false;
}
}

ChatResponse ClaudeCliClient::chat(const ChatRequest & request) const
{
	const auto started = std::chrono::steady_clock::now();
	const std::string schema = schemaForTools(request.tools).toCompactString();
	ProcessResult process = runProcess(executable, claudeArguments(request.model, request.effort, schema, systemPromptOf(request)), promptWithTools(request),
		request.timeout, request.cancellation);
	ChatResponse response = responseOf(process, request, "Claude Code", &ClaudeCliClient::parseOutput);
	response.latency = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
	return response;
}

CodexCliClient::CodexCliClient(const std::string & executable)
	: executable(executable)
{
}

JsonNode CodexCliClient::strictSchemaForTools(const JsonNode & tools)
{
	JsonNode schema = ClaudeCliClient::schemaForTools(tools);
	makeStrict(schema);
	return schema;
}

ChatResponse CodexCliClient::parseOutput(const std::string & output, int exitCode)
{
	ChatResponse response;
	std::string reply;
	std::string failure;
	bool completed = false;
	std::istringstream lines(output);
	for(std::string line; std::getline(lines, line);)
	{
		JsonNode event;
		std::string parseError;
		if(line.empty() || !parseJson(line, event, parseError) || !event.isStruct())
			continue;
		const std::string & type = event["type"].String();
		const JsonNode & item = event["item"];
		if(type == "item.completed" && item["type"].String() == "agent_message")
			reply = item["text"].String();
		else if(type == "item.completed" && item["type"].String() == "error")
		{
			// Codex reports settings it does not know as a warning and goes on without them
			if(item["message"].String().find("unrecognized configuration") != std::string::npos)
				failure = "Codex cannot be locked down: " + item["message"].String();
		}
		else if(type == "turn.completed")
		{
			completed = true;
			const JsonNode & usage = event["usage"];
			response.usage.inputTokens = static_cast<int64_t>(numberOf(usage["input_tokens"]));
			response.usage.cachedInputTokens = static_cast<int64_t>(numberOf(usage["cached_input_tokens"]));
			response.usage.outputTokens = static_cast<int64_t>(numberOf(usage["output_tokens"]));
		}
		else if(type == "turn.failed" && failure.empty())
			failure = event["error"]["message"].String();
		else if(type == "error" && failure.empty())
			failure = event["message"].String();
	}

	if(!failure.empty() || !completed || exitCode != 0)
	{
		if(failure.empty())
			failure = "error, exit code " + std::to_string(exitCode);
		response.outOfCredits = isUsageLimit(failure);
		response.error = "Codex: " + shortened(failure);
		return response;
	}

	JsonNode structured;
	std::string parseError;
	if(!parseJson(reply, structured, parseError) || !structured.isStruct())
	{
		response.error = "the Codex CLI returned no JSON reply";
		return response;
	}
	response.ok = true;
	response.message["role"].String() = "assistant";
	response.message["content"].String() = structured.toCompactString();
	if(structured["text"].isString())
		response.content = structured["text"].String();
	int index = 0;
	for(const auto & call : structured["calls"].Vector())
	{
		ToolCall toolCall;
		toolCall.id = "cli_call_" + std::to_string(++index);
		toolCall.name = call["tool"].String();
		// optional arguments the model left out come back as null
		toolCall.arguments.Struct();
		for(const auto & [name, value] : call["arguments"].Struct())
			if(!value.isNull())
				toolCall.arguments[name] = value;
		toolCall.rawArguments = toolCall.arguments.toCompactString();
		response.toolCalls.push_back(toolCall);
	}
	return response;
}

ChatResponse CodexCliClient::chat(const ChatRequest & request) const
{
	const auto started = std::chrono::steady_clock::now();
	const std::map<std::string, std::string> files = {
		{"schema.json", strictSchemaForTools(request.tools).toCompactString()},
		{"system.txt", systemPromptOf(request)}
	};
	auto makeArgs = [&request](const boost::filesystem::path & io)
	{
		return codexArguments(request.model, request.effort, (io / "schema.json").string(), (io / "system.txt").string());
	};
	ProcessResult process = runProcess(executable, makeArgs, promptWithTools(request), files, request.timeout, request.cancellation);
	ChatResponse response = responseOf(process, request, "Codex", &CodexCliClient::parseOutput);
	response.latency = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
	return response;
}

#endif
}
