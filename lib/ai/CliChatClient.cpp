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
std::vector<std::string> cliModels(const std::string & cli)
{
	if(cli == "claude")
		return {"haiku", "sonnet", "opus"};
	return {};
}

std::vector<std::string> claudeArguments(const std::string & model, const std::string & schema, const std::string & system)
{
	// Checked with Claude Code 2.1.309 (docs/ai/PLAN-ai-opponents.md, W12): the model sees only the
	// structured-output tool, no MCP server, no setting file, no CLAUDE.md, skills or hooks
	return {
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
}

#ifdef VCMI_AI_CLI

namespace
{
/// The oldest Claude Code checked; newer 2.x versions are accepted when --help still lists every flag
constexpr std::array<int, 3> MIN_CLAUDE_VERSION = {2, 1, 309};
constexpr int MAX_CLAUDE_MAJOR = 2;
/// What --help must list for the lock-down to work
const std::vector<std::string> REQUIRED_CLAUDE_FLAGS = {
	"--print", "--output-format", "--json-schema", "--model", "--tools", "--strict-mcp-config", "--mcp-config", "--safe-mode",
	"--restricted", "--setting-sources", "--no-session-persistence", "--permission-mode", "dontAsk", "--permission-prompts",
	"--disable-slash-commands", "--no-chrome", "--system-prompt"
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
/// on timeout or cancellation the whole process group (job object on Windows) is killed
ProcessResult runProcess(const boost::filesystem::path & executable, const std::vector<std::string> & args, const std::string & input,
	std::chrono::milliseconds timeout, const std::shared_ptr<HttpCancellation> & cancellation)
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

	status.installed = true;
	status.path = executable.string();
	ProcessResult version = runProcess(executable, {"--version"}, "", std::chrono::seconds(15), nullptr);
	if(auto parsed = parseVersion(version.out))
		status.version = std::to_string((*parsed)[0]) + "." + std::to_string((*parsed)[1]) + "." + std::to_string((*parsed)[2]);
	status.unavailableReason = "version " + status.version + " not checked yet";
	return status;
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
		response.rateLimited = numberOf(json["api_error_status"]) == 429 || lower.find("limit") != std::string::npos
			|| lower.find("rate") != std::string::npos || lower.find("quota") != std::string::npos;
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

ChatResponse ClaudeCliClient::chat(const ChatRequest & request) const
{
	const auto started = std::chrono::steady_clock::now();
	std::string system;
	for(const auto & message : request.messages.Vector())
		if(message["role"].String() == "system")
			system += (system.empty() ? "" : "\n\n") + message["content"].String();

	std::string prompt = promptFor(request.messages);
	if(!request.tools.Vector().empty())
	{
		// the prompts are written for tool calling; say how tool calls are written here
		prompt += "\n\nAnswer with the JSON object only. Write each tool call as an entry of \"calls\", in the order to run them: "
			"{\"tool\": <tool name>, \"arguments\": {...}}. The tools:";
		for(const auto & tool : request.tools.Vector())
			prompt += "\n- " + tool["function"]["name"].String() + ": " + tool["function"]["description"].String();
	}

	const std::string schema = schemaForTools(request.tools).toCompactString();
	ProcessResult process = runProcess(executable, claudeArguments(request.model, schema, system), prompt, request.timeout, request.cancellation);

	ChatResponse response;
	if(!process.started)
		response.error = process.error;
	else if(process.cancelled)
		response.error = "cancelled";
	else if(process.timedOut)
		response.error = "the Claude Code CLI did not answer within " + std::to_string(request.timeout.count() / 1000) + " s";
	else
		response = parseOutput(process.out, process.exitCode);
	response.latency = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
	return response;
}

#endif
}
