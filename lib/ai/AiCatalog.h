/*
 * AiCatalog.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "AiTypes.h"

class HttpClient;

namespace AiRouter
{
class AiConfig;
class LiteLlmClient;
class IChatClient;

/// A parsed opponent id, "<router>:<model>":
///   builtin:Nullkiller2, external:7777, litellm:anthropic/claude-opus-5-5,
///   litellm-decisions:openai/gpt-6-luna, openai-decisions:gpt-6-luna, openrouter-decisions:typesafe/jev-1.14,
///   anthropic:claude-haiku-5-5, openai:gpt-4o-mini, openrouter:anthropic/claude-haiku-5-5 (W13: no proxy),
///   cli-claude:haiku, cli-codex:<model> (W12: through the player's own signed-in CLI),
///   composite:<chat model id>+<decision model id> (D6: the chat model plays the turns and dialogs,
///   the decision model the battles), e.g. composite:litellm:claude-haiku-5-5+litellm-decisions:openrouter/jev
struct DLL_LINKAGE OpponentId
{
	std::string router;
	std::string model;

	/// Empty optional if the id has no known router prefix
	static std::optional<OpponentId> parse(const std::string & id);
	std::string toString() const;

	bool isBuiltin() const { return router == "builtin"; }
	bool isExternal() const { return router == "external"; }
	/// Served by a router (ModelAI)
	bool isModel() const { return !isBuiltin() && !isExternal(); }
	bool isComposite() const { return router == "composite"; }
	/// Plays through the player's own signed-in CLI and subscription (W12): cli-claude:<model>, cli-codex:<model>
	bool isSubscription() const { return router == "cli-claude" || router == "cli-codex"; }
	/// "claude" or "codex" for subscription ids, else empty
	std::string cli() const { return isSubscription() ? router.substr(4) : ""; }
	ModelKind kind() const;
	/// For a composite id: the chat model (strategy) and the decision model (battles)
	std::optional<std::pair<OpponentId, OpponentId>> compositeParts() const;
};

/// Whether an opponent plays through the player's own CLI subscription: a cli-* id, or a composite
/// whose chat model is one. Such opponents are never preselected or remembered for new games (W12).
DLL_LINKAGE bool usesSubscription(const std::string & opponentId);

/// Timeout per model call: VCMI_AI_CALL_TIMEOUT_S, or 120 s when that is left at its default and the model
/// plans through Codex, whose calls now and then take longer than 60 s
DLL_LINKAGE std::chrono::milliseconds callTimeoutFor(const AiConfig & config, const OpponentId & id);

/// A short name for people: "litellm:global.anthropic.claude-opus-5-5" -> "Claude Opus 5.5",
/// "openai-decisions:gpt-6-luna" -> "GPT 6 Luna", "builtin:Nullkiller2" -> "Nullkiller2",
/// "external:7777" -> "External bot (port 7777)"; empty -> "Default AI"
DLL_LINKAGE std::string displayName(const std::string & opponentId);

#ifdef ENABLE_LIBCURL

/// What the configured routers offer
struct DLL_LINKAGE Catalog
{
	bool routerConfigured = false;
	bool routerOk = false;
	std::string routerError;
	std::chrono::milliseconds routerLatency{0};
	std::vector<ModelInfo> models;
	std::map<std::string, std::string> providerErrors; ///< direct providers (W13) whose model list failed, and why

	/// Lists the LiteLLM router's models (one models call and one model-info call), the chat models
	/// of Anthropic, OpenAI and OpenRouter when their keys are set (one models call each), the
	/// decision models reachable directly with OPENAI_API_KEY / OPENROUTER_API_KEY (no call made)
	/// and the models of the player's own Claude Code and Codex CLIs (no model call; greyed when
	/// a CLI is missing, signed out or can't be locked down)
	static Catalog build(const AiConfig & config, const HttpClient & http);

	const ModelInfo * find(const std::string & opponentId) const;
};

/// The clients a model opponent calls; exactly one of chat / decision is set
struct DLL_LINKAGE ModelClients
{
	std::unique_ptr<IChatClient> chat;
	std::unique_ptr<IDecisionClient> decision;
	bool subscription = false; ///< the chat client is the player's own CLI (W12)
	std::string model; ///< model name as the router expects it

	ModelClients();
	~ModelClients();
	ModelClients(ModelClients &&) noexcept;
	ModelClients & operator=(ModelClients &&) noexcept;

	/// Returns false and sets error if the id's router isn't configured (no URL or key)
	static bool create(const OpponentId & id, const AiConfig & config, const HttpClient & http, ModelClients & result, std::string & error);
};

#endif
}

namespace AiRouter
{
/// vcmiclient --ai-check: prints every setting with its source (keys only as set or missing),
/// checks the router, prints the catalog. Returns the process exit code: 1 if a configured router
/// failed, else 0.
DLL_LINKAGE int runAiCheck(std::ostream & out);
}
