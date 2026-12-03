/*
 * CliChatClient.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "AiTypes.h"

/// Chat models through the player's own signed-in CLI (W12 in docs/ai/PLAN-ai-opponents.md).
/// The unmodified CLI runs as a subprocess, without a shell, with every tool, MCP server and setting
/// file turned off, in an empty temporary folder. The program never reads, stores or forwards the
/// CLI's credentials: the sign-in check keeps only whether the player is signed in.
#if defined(ENABLE_LIBCURL) && !defined(VCMI_MOBILE)
#define VCMI_AI_CLI 1 ///< the player's own CLI can be used: desktop builds with model opponents
#endif

namespace AiRouter
{
/// What the lobby and a model player need to know about one CLI
struct DLL_LINKAGE CliStatus
{
	std::string cli; ///< "claude" or "codex"
	bool installed = false;
	std::string path; ///< the executable found
	std::string version; ///< e.g. "2.1.309"
	bool lockedDown = false; ///< this version offers every flag the lock-down needs
	bool signedIn = false;
	std::string unavailableReason; ///< empty when the CLI can be used

	bool usable() const { return unavailableReason.empty(); }
};

/// Models a CLI offers: Claude Code's aliases, or the models the player's Codex lists in its model cache
DLL_LINKAGE std::vector<std::string> cliModels(const std::string & cli);

/// The CLI's arguments for one locked-down planning call (without the executable).
/// schema: the JSON schema the reply must follow; system: the system prompt.
DLL_LINKAGE std::vector<std::string> claudeArguments(const std::string & model, const std::string & effort, const std::string & schema, const std::string & system);

/// Codex's arguments for one locked-down planning call: "codex exec" with every tool feature, skill, rule
/// and user setting turned off. schemaFile and systemFile: paths of the reply's JSON schema and the system prompt.
DLL_LINKAGE std::vector<std::string> codexArguments(const std::string & model, const std::string & effort, const std::string & schemaFile, const std::string & systemFile);

#ifdef VCMI_AI_CLI

/// Finds and checks a CLI ("claude" or "codex"): installed, version, lock-down flags, signed in.
/// Runs "--version", "--help" and the sign-in status command; never a model call.
/// Results are kept for a minute; force asks again.
DLL_LINKAGE CliStatus detectCli(const std::string & cli, bool force = false);

/// Chat client that answers through the Claude Code CLI ("claude -p"). Tools become a JSON schema
/// ({"calls": [{"tool": <name>, "arguments": {...}}]}), and the structured reply becomes tool calls again,
/// so callers validate them as they validate tool calls from a router.
class DLL_LINKAGE ClaudeCliClient : public IChatClient
{
	std::string executable;

public:
	explicit ClaudeCliClient(const std::string & executable);

	ChatResponse chat(const ChatRequest & request) const override;

	/// The JSON schema for a request's tools
	static JsonNode schemaForTools(const JsonNode & tools);
	/// The prompt sent on stdin: the conversation without the system message
	static std::string promptFor(const JsonNode & messages);
	/// Parses the CLI's JSON output (--output-format json) into a response
	static ChatResponse parseOutput(const std::string & output, int exitCode);
};

/// Chat client that answers through the Codex CLI ("codex exec"), with the same {"calls": [...]} reply
/// as ClaudeCliClient. Codex enforces the schema in OpenAI's strict mode, so optional arguments become
/// nullable and nulls are dropped from the reply.
class DLL_LINKAGE CodexCliClient : public IChatClient
{
	std::string executable;

public:
	explicit CodexCliClient(const std::string & executable);

	ChatResponse chat(const ChatRequest & request) const override;

	/// The schema for a request's tools in strict mode: every object closed, every property required
	static JsonNode strictSchemaForTools(const JsonNode & tools);
	/// Parses the CLI's JSONL events (--json) into a response
	static ChatResponse parseOutput(const std::string & output, int exitCode);
};

#endif
}
