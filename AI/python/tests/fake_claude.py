#!/usr/bin/env python3
"""A stand-in for the Claude Code CLI ("claude"), for testing VCMI's subscription players (W12) at no cost.

Point VCMI at it with VCMI_AI_CLAUDE_CLI=<path>. It reads its settings from <path>.json, because VCMI gives
the CLI only a few environment variables:
  {"router": "http://127.0.0.1:<port>",   mock_router.py to ask for ModelAI-shaped replies (optional)
   "mode": "ok" | "quota" | "slow" | "badjson" | "error",
   "slow_seconds": 30,                     how long "slow" sleeps, in a child process (process-tree test)
   "version": "2.1.309", "signed_in": true, "missing_flag": "--safe-mode"}
Each call is logged to <path>.calls.jsonl: arguments, working folder contents and environment variable names.

Answers like the real CLI with --output-format json: {"type": "result", "is_error": ..., "structured_output": ...,
"usage": ..., "total_cost_usd": ...}. The structured output turns the mock router's tool calls into
{"calls": [{"tool": name, "arguments": {...}}]}, the shape VCMI's JSON schema asks for.
"""
import json
import os
import subprocess
import sys
import time
import urllib.request

FLAGS = ["--print", "--output-format", "--json-schema", "--model", "--tools", "--strict-mcp-config", "--mcp-config",
         "--safe-mode", "--restricted", "--setting-sources", "--no-session-persistence", "--permission-mode", "dontAsk",
         "--permission-prompts", "--disable-slash-commands", "--no-chrome", "--system-prompt"]


def settings() -> dict:
    try:
        with open(sys.argv[0] + ".json") as f:
            return json.load(f)
    except OSError:
        return {}


def option(args: list, name: str, default=None):
    return args[args.index(name) + 1] if name in args and args.index(name) + 1 < len(args) else default


def tools_from_schema(schema: dict) -> list:
    """The OpenAI-style tools a schema of {"calls": [{"tool", "arguments"}]} was made from."""
    variants = schema.get("properties", {}).get("calls", {}).get("items", {}).get("anyOf", [])
    return [{"type": "function", "function": {"name": v["properties"]["tool"]["enum"][0], "description": v.get("description", ""),
                                              "parameters": v["properties"]["arguments"]}} for v in variants]


def ask_router(url: str, model: str, system: str, prompt: str, tools: list) -> list:
    body = {"model": "mock/chat-large", "messages": [{"role": "system", "content": system}, {"role": "user", "content": prompt}],
            "tools": tools, "tool_choice": "required"}
    request = urllib.request.Request(url.rstrip("/") + "/v1/chat/completions", data=json.dumps(body).encode(),
                                     headers={"Content-Type": "application/json"})
    with urllib.request.urlopen(request, timeout=30) as reply:
        message = json.load(reply)["choices"][0]["message"]
    return [{"tool": c["function"]["name"], "arguments": json.loads(c["function"]["arguments"] or "{}")}
            for c in message.get("tool_calls") or []]


def main() -> int:
    args = sys.argv[1:]
    cfg = settings()
    if args[:1] == ["--version"]:
        print(f"{cfg.get('version', '2.1.309')} (Claude Code)")
        return 0
    if args[:1] == ["--help"]:
        print("Usage: claude [options] [command] [prompt]")
        for flag in FLAGS:
            if flag != cfg.get("missing_flag"):
                print(f"  {flag}")
        return 0
    if args[:2] == ["auth", "status"]:
        print(json.dumps({"loggedIn": cfg.get("signed_in", True), "authMethod": "claude.ai",
                          "email": "player@example.invalid", "orgName": "not for VCMI"}))
        return 0

    prompt = sys.stdin.read()
    with open(sys.argv[0] + ".calls.jsonl", "a") as log:
        log.write(json.dumps({"args": args, "cwd_files": os.listdir("."), "env": sorted(os.environ),
                              "prompt_chars": len(prompt)}) + "\n")

    mode = cfg.get("mode", "ok")
    if mode == "slow":
        # a child that outlives this process unless the whole process group is killed
        child = subprocess.Popen([sys.executable, "-c", f"import time; time.sleep({cfg.get('slow_seconds', 30)})"])
        with open(sys.argv[0] + ".child.pid", "w") as f:
            f.write(str(child.pid))
        time.sleep(cfg.get("slow_seconds", 30))
    if mode == "badjson":
        print("this is not json")
        return 0
    usage = {"input_tokens": 3, "cache_creation_input_tokens": len(prompt) // 4, "cache_read_input_tokens": 0, "output_tokens": 200}
    if mode in ("quota", "error"):
        text = "Claude AI usage limit reached|1767225600" if mode == "quota" else "API Error: 500 internal error"
        print(json.dumps({"type": "result", "subtype": "success", "is_error": True, "result": text, "usage": usage,
                          "total_cost_usd": 0, "num_turns": 1}))
        return 1

    schema = json.loads(option(args, "--json-schema", "{}"))
    tools = tools_from_schema(schema)
    if tools and cfg.get("router"):
        calls = ask_router(cfg["router"], option(args, "--model", "haiku"), option(args, "--system-prompt", ""), prompt, tools)
    elif tools:
        calls = [{"tool": tools[-1]["function"]["name"], "arguments": {}}]
    else:
        calls = None
    structured = {"calls": calls} if calls is not None else {"text": "fake reply"}
    print(json.dumps({"type": "result", "subtype": "success", "is_error": False, "num_turns": 2, "result": json.dumps(structured),
                      "structured_output": structured, "usage": usage, "total_cost_usd": 0.001, "stop_reason": "tool_use",
                      "modelUsage": {"claude-" + option(args, "--model", "haiku"): {}}}))
    return 0


if __name__ == "__main__":
    sys.exit(main())
