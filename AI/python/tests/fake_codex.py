#!/usr/bin/env python3
"""A stand-in for the Codex CLI ("codex"), for testing VCMI's subscription players (W12) at no cost.

Point VCMI at it with VCMI_AI_CODEX_CLI=<path>. It reads its settings from <path>.json, because VCMI gives
the CLI only a few environment variables:
  {"mode": "ok" | "quota" | "slow" | "unknown_config",
   "slow_seconds": 30, "credits_until": <unix time; out of credits until then>,
   "version": "0.173.0", "login": "Logged in using ChatGPT", "missing_flag": "--ephemeral", "missing_feature": "shell_tool"}
Each "exec" call is logged to <path>.calls.jsonl: arguments, working folder contents, environment variable names,
and the schema and system prompt files it was given.

Answers like "codex exec --json": JSONL events, the reply as the last agent_message, usage in turn.completed.
The reply calls the last tool the schema offers, with null for each optional argument, as strict mode makes models do.
"""
import json
import os
import subprocess
import sys
import time

FLAGS = ["--json", "--color", "--output-schema", "--ignore-user-config", "--ignore-rules", "--ephemeral",
         "--skip-git-repo-check", "--sandbox", "read-only", "--disable", "--config", "--model"]
FEATURES = ["apps", "plugins", "remote_plugin", "plugin_sharing", "shell_tool", "unified_exec", "code_mode_host",
            "image_generation", "view_image", "browser_use", "browser_use_external", "in_app_browser", "computer_use",
            "multi_agent", "multi_agent_v2", "runtime_agent_instances", "goals", "skill_search", "skill_mcp_dependency_install",
            "sleep_tool", "hooks", "tool_suggest", "incremental_tools", "mentions_v2", "send_message_to_user_async", "memories",
            "request_permissions_tool"]


def settings() -> dict:
    try:
        with open(sys.argv[0] + ".json") as f:
            return json.load(f)
    except OSError:
        return {}


def option(args: list, name: str, default=None):
    return args[args.index(name) + 1] if name in args and args.index(name) + 1 < len(args) else default


def config_value(args: list, key: str):
    for i, arg in enumerate(args[:-1]):
        if arg == "-c" and args[i + 1].startswith(key + "="):
            return args[i + 1][len(key) + 1:]
    return None


def emit(event: dict) -> None:
    print(json.dumps(event))


def main() -> int:
    args = sys.argv[1:]
    cfg = settings()
    if args[:1] == ["--version"]:
        print(f"codex-cli {cfg.get('version', '0.173.0')}")
        return 0
    if args[:2] == ["exec", "--help"]:
        print("Run Codex non-interactively")
        for flag in FLAGS:
            if flag != cfg.get("missing_flag"):
                print(f"  {flag}")
        return 0
    if args[:2] == ["features", "list"]:
        for feature in FEATURES + ["fast_mode"]:
            if feature != cfg.get("missing_feature"):
                print(f"{feature:<40} stable             true")
        return 0
    if args[:2] == ["login", "status"]:
        login = cfg.get("login", "Logged in using ChatGPT")
        print(login, file=sys.stderr)
        return 0 if login.startswith("Logged in") else 1
    if args[:1] != ["exec"]:
        return 2

    prompt = sys.stdin.read()
    schema_file = option(args, "--output-schema")
    system_file = (config_value(args, "model_instructions_file") or '""')[1:-1]
    with open(schema_file) as f:
        schema = json.load(f)
    with open(system_file) as f:
        system = f.read()
    with open(sys.argv[0] + ".calls.jsonl", "a") as log:
        log.write(json.dumps({"args": args, "cwd_files": os.listdir("."), "env": sorted(os.environ),
                              "prompt_chars": len(prompt), "schema": schema, "system": system}) + "\n")

    mode = cfg.get("mode", "ok")
    emit({"type": "thread.started", "thread_id": "fake"})
    emit({"type": "turn.started"})
    if mode == "slow":
        child = subprocess.Popen([sys.executable, "-c", f"import time; time.sleep({cfg.get('slow_seconds', 30)})"])
        with open(sys.argv[0] + ".child.pid", "w") as f:
            f.write(str(child.pid))
        time.sleep(cfg.get("slow_seconds", 30))
    if mode == "unknown_config":
        emit({"type": "item.completed", "item": {"id": "item_0", "type": "error", "message":
              "Codex is ignoring 1 unrecognized configuration settings.\n  session-flags: `skills.include_instructions` is ignored."}})
    if mode == "quota" or time.time() < cfg.get("credits_until", 0):
        message = "Your workspace is out of credits. Add credits to continue." if mode != "quota" else "You've hit your usage limit. Try again later."
        emit({"type": "error", "message": message})
        emit({"type": "turn.failed", "error": {"message": message}})
        return 1

    variants = schema.get("properties", {}).get("calls", {}).get("items", {}).get("anyOf", [])
    if variants:
        last = variants[-1]["properties"]
        arguments = {name: None for name in last["arguments"].get("properties", {})}
        reply = {"calls": [{"tool": last["tool"]["enum"][0], "arguments": arguments}]}
    else:
        reply = {"text": "fake reply"}
    emit({"type": "item.completed", "item": {"id": "item_1", "type": "agent_message", "text": json.dumps(reply)}})
    emit({"type": "turn.completed", "usage": {"input_tokens": 8000 + len(prompt) // 4, "cached_input_tokens": 4000,
                                              "output_tokens": 120, "reasoning_output_tokens": 0}})
    return 0


if __name__ == "__main__":
    sys.exit(main())
