"""Mock AI router: a small HTTP server that speaks the endpoints VCMI's model opponents use, at no cost.

Endpoints (the shapes follow the real APIs as documented on 2026-12-01):
  GET  /v1/models, /models                 LiteLLM / OpenAI model list
  GET  /model_group/info                   LiteLLM capabilities and prices (flat fields)
  GET  /model/info                         LiteLLM, older shape (fields under "model_info")
  POST /v1/chat/completions                OpenAI-compatible chat; with tools it calls the first tool.
                                           Cost in the x-litellm-response-cost header, like LiteLLM
  POST /v1/decisions                       OpenAI Decisions API (also LiteLLM's native route)
  POST /api/alpha/decisions, /alpha/decisions   Jev on OpenRouter (cost in usage.cost)
Direct providers (W13), under a path prefix so one server stands in for each of them:
  GET  /anthropic/v1/models, POST /anthropic/v1/messages   Anthropic Messages API (x-api-key, anthropic-version);
                                           tool_use blocks; usage with cache_creation/cache_read_input_tokens
                                           (a call whose tools and system match the previous one reads the cache)
  GET  /openai/v1/models, POST /openai/v1/chat/completions, /openai/v1/decisions   OpenAI
  GET  /api/v1/models, POST /api/v1/chat/completions      OpenRouter (prices, supported_parameters, usage.cost)
  Model names steer these too (error/, slow/); "ratelimit/" answers HTTP 429, "nocredits/" HTTP 402.
Test helpers:
  GET  /_mock/requests                     every request received so far (Authorization removed)
  POST /_mock/reset                        forget them

Model names steer the behaviour, so one server covers success and failure paths:
  error/...    HTTP 500 with an OpenAI-style error body
  slow/...     waits --slow-seconds before answering (timeout and cancellation tests)
  refuse/...   decision APIs answer with a refusal
  nocost/...   no x-litellm-response-cost header (cost must be estimated)
  badjson/...  a 200 response that is not JSON
Decisions pick the first option, or the option whose value contains "end_turn" if --prefer-end-turn;
--decision-mode play varies the picks (and answers with low confidence now and then) so whole games run.

Chat calls whose tools look like ModelAI's (a "note" tool for turn plans, "answer" for dialogs,
"battle_action" for battles) get plausible replies, so full games run at no cost: a day's first reply
is a note and a lookup; then a note and one call of every other offered tool with values taken in
turn from the enums, twice, with end_turn the second time.
--replay FILE.jsonl plays back the replies recorded in a ModelAI transcript instead (call lines with
"ok": true, in order, separately for plans, dialogs and battles); when a queue runs out, the replies
are generated again. --chat-mode first restores the old behaviour (one call of the first tool).

Usage:
  python3 tests/mock_router.py --port 0 [--key test-key] [--port-file path]
It prints "MOCK_ROUTER_URL=http://127.0.0.1:<port>" once it listens.
"""
from __future__ import annotations

import argparse
import json
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

MODELS = [
    # LiteLLM model groups: name, mode, tools, context window, USD per input token, per output token, provider
    ("mock/chat-large", "chat", True, 200000, 3e-06, 1.5e-05, "anthropic"),
    ("mock/chat-small", "chat", True, 8000, 1e-07, 4e-07, "openai"),
    ("mock/no-tools", "chat", False, 128000, 1e-07, 4e-07, "openai"),
    ("nocost/chat", "chat", True, 128000, 1e-06, 2e-06, "openai"),
    # Listed, so a model opponent starts, but every call fails (HTTP 500) or is slow (timeouts)
    ("error/chat", "chat", True, 128000, 1e-06, 2e-06, "openai"),
    ("slow/chat", "chat", True, 128000, 1e-06, 2e-06, "openai"),
    ("mock/embedding", "embedding", False, 8000, 1e-08, 0.0, "openai"),
    ("openai/gpt-6-luna", "decisions", False, 262144, 1e-07, 0.0, "openai"),
    ("openrouter/typesafe/jev-1.14", "decisions", False, 262144, 2e-07, 1e-06, "openrouter"),
    # Models LiteLLM has no data on: mode and context window empty, supports_function_calling false
    # by default; only supported_openai_params tells whether tools work (seen on a real proxy)
    ("mock/unknown-info", None, False, None, 1e-06, 2e-06, "azure"),
    ("mock/auto-router", None, False, None, 0.0, 0.0, "auto_router"),
]
# Direct providers (W13): id, context window, USD per input token, per output token
ANTHROPIC_MODELS = [("claude-haiku-5-5", 1000000), ("claude-sonnet-5-5", 1000000), ("ratelimit/claude", 1000000)]
OPENAI_MODELS = ["gpt-4o-mini", "gpt-4o", "text-embedding-3-small", "whisper-1", "gpt-4o-mini-tts"]
OPENROUTER_MODELS = [("anthropic/claude-haiku-5-5", 1000000, 1e-07, 5e-07, True),
                     ("openai/gpt-4o-mini", 128000, 1.5e-07, 6e-07, True),
                     ("meta-llama/llama-tiny", 8000, 1e-08, 1e-08, False)]
NO_TOOL_PARAMS = {"mock/auto-router", "mock/no-tools", "mock/embedding"}


def tokens_of(value) -> int:
    """Rough token count: 4 characters per token."""
    return max(1, len(json.dumps(value)) // 4)


def sample_for(schema: dict):
    """A value that satisfies a JSON schema well enough for tests."""
    if not isinstance(schema, dict):
        return None
    if "enum" in schema and schema["enum"]:
        return schema["enum"][0]
    kind = schema.get("type")
    if kind == "object":
        props = schema.get("properties", {})
        required = schema.get("required", list(props))
        return {name: sample_for(props.get(name, {})) for name in required}
    if kind == "array":
        return [sample_for(schema.get("items", {}))] if schema.get("minItems", 0) > 0 else []
    if kind == "integer":
        return int(schema.get("minimum", 0))
    if kind == "number":
        return float(schema.get("minimum", 0))
    if kind == "boolean":
        return True
    return "mock"


class Handler(BaseHTTPRequestHandler):
    server_version = "MockRouter/1"
    protocol_version = "HTTP/1.1"

    # --- plumbing ---------------------------------------------------------

    def log_message(self, fmt, *args):  # quiet unless --verbose
        if self.server.args.verbose:
            sys.stderr.write("mock_router: " + fmt % args + "\n")

    def _send(self, status: int, payload, headers: dict | None = None, raw: bytes | None = None):
        body = raw if raw is not None else json.dumps(payload).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        for name, value in (headers or {}).items():
            self.send_header(name, value)
        self.end_headers()
        self.wfile.write(body)

    def _error(self, status: int, message: str, kind: str = "invalid_request_error"):
        self._send(status, {"error": {"message": message, "type": kind, "param": None, "code": status}})

    def _record(self, body):
        with self.server.lock:
            self.server.requests.append({
                "method": self.command, "path": self.path, "body": body,
                "has_auth": bool(self.headers.get("Authorization")),
                "content_type": self.headers.get("Content-Type"),
            })

    def _authorised(self) -> bool:
        key = self.server.args.key
        if not key:
            return True
        if self.headers.get("Authorization") == f"Bearer {key}" or self.headers.get("x-api-key") == key:
            return True
        self._error(401, "Authentication Error, invalid key", "auth_error")
        return False

    def _read_json(self):
        length = int(self.headers.get("Content-Length") or 0)
        raw = self.rfile.read(length) if length else b""
        try:
            return json.loads(raw or b"{}")
        except json.JSONDecodeError:
            return None

    # --- routes -----------------------------------------------------------

    def do_GET(self):  # noqa: N802
        self._record(None)
        path = self.path.split("?")[0]
        if path == "/_mock/requests":
            with self.server.lock:
                return self._send(200, {"requests": list(self.server.requests)})
        if not self._authorised():
            return
        if path == "/anthropic/v1/models":
            if not self.headers.get("anthropic-version"):
                return self._error(400, "anthropic-version header is required")
            return self._send(200, {"data": [{"type": "model", "id": name, "display_name": name, "created_at": "2026-11-01T00:00:00Z",
                                              "max_input_tokens": ctx, "max_tokens": 128000} for name, ctx in ANTHROPIC_MODELS],
                                    "has_more": False, "first_id": ANTHROPIC_MODELS[0][0], "last_id": ANTHROPIC_MODELS[-1][0]})
        if path == "/openai/v1/models":
            return self._send(200, {"object": "list", "data": [
                {"id": name, "object": "model", "created": 1700000000, "owned_by": "openai"} for name in OPENAI_MODELS]})
        if path == "/api/v1/models":
            return self._send(200, {"data": [{
                "id": name, "name": name, "context_length": ctx,
                "pricing": {"prompt": repr(cin), "completion": repr(cout)},
                "supported_parameters": ["max_tokens", "temperature"] + (["tools", "tool_choice"] if tools else []),
            } for name, ctx, cin, cout, tools in OPENROUTER_MODELS]})
        if path in ("/v1/models", "/models"):
            return self._send(200, {"object": "list", "data": [
                {"id": name, "object": "model", "created": 1700000000, "owned_by": "openai"} for name, *_ in MODELS]})
        if path == "/model_group/info":
            if self.server.args.no_model_group_info:
                return self._error(404, "Not Found")
            return self._send(200, {"data": [{
                "model_group": name, "providers": [provider], "max_input_tokens": float(ctx) if ctx else None,
                "max_output_tokens": 8192.0, "input_cost_per_token": cin, "output_cost_per_token": cout,
                "mode": mode, "tpm": None, "rpm": None, "supports_function_calling": tools,
                "supports_parallel_function_calling": tools, "supports_vision": False,
                "supported_openai_params": ["temperature", "max_tokens", "stream"]
                + ([] if name in NO_TOOL_PARAMS else ["tools", "tool_choice"]),
            } for name, mode, tools, ctx, cin, cout, provider in MODELS]})
        if path in ("/model/info", "/v1/model/info"):
            return self._send(200, {"data": [{
                "model_name": name, "litellm_params": {"model": f"{provider}/{name}"},
                "model_info": {"id": str(i), "max_tokens": 8192, "max_input_tokens": ctx,
                               "input_cost_per_token": cin, "output_cost_per_token": cout,
                               "litellm_provider": provider, "mode": mode,
                               "supports_function_calling": tools},
            } for i, (name, mode, tools, ctx, cin, cout, provider) in enumerate(MODELS)]})
        self._error(404, f"no route {path}")

    def do_POST(self):  # noqa: N802
        path = self.path.split("?")[0]
        body = self._read_json()
        self._record(body)
        if path == "/_mock/reset":
            with self.server.lock:
                self.server.requests.clear()
            return self._send(200, {"ok": True})
        if not self._authorised():
            return
        if body is None:
            return self._error(400, "request body is not JSON")
        model = str(body.get("model", ""))
        if model.startswith("error/"):
            return self._error(500, "mock upstream failure", "internal_server_error")
        if model.startswith("slow/"):
            time.sleep(self.server.args.slow_seconds)
        if model.startswith("badjson/"):
            return self._send(200, None, raw=b"<html>not json</html>")
        if model.startswith("ratelimit/"):
            return self._error(429, "mock: rate limit", "rate_limit_error")
        if model.startswith("nocredits/"):
            return self._error(402, "mock: insufficient credits", "insufficient_credits")
        if path in ("/v1/chat/completions", "/openai/v1/chat/completions"):
            return self._chat(body, model)
        if path == "/api/v1/chat/completions":
            return self._chat(body, model, openrouter=True)
        if path == "/anthropic/v1/messages":
            return self._anthropic(body, model)
        if path == "/openai/v1/decisions":
            return self._openai_decision(body, model)
        if path == "/v1/decisions":
            return self._openai_decision(body, model)
        if path in ("/api/alpha/decisions", "/alpha/decisions", "/openrouter/alpha/decisions"):
            return self._openrouter_decision(body, model)
        self._error(404, f"no route {path}")

    # --- behaviours ---------------------------------------------------------

    def _cost_headers(self, model: str, cost: float) -> dict:
        return {} if model.startswith("nocost/") else {"x-litellm-response-cost": repr(cost)}

    def _rotate(self, values: list):
        """The next value of a list, taking turns across calls (deterministic)."""
        with self.server.lock:
            self.server.counter += 1
            return values[self.server.counter % len(values)]

    def _value_for(self, name: str, schema: dict):
        if isinstance(schema, dict) and schema.get("enum"):
            return self._rotate(schema["enum"])
        if name == "amount":
            return 1000
        if name == "accept_battle":
            return self._rotate([True, False])
        return sample_for(schema)

    def _play_calls(self, tools: list, messages: list) -> list:
        """ModelAI-shaped replies: a whole plan, or one dialog answer or battle action."""
        by_name = {t["function"]["name"]: t["function"] for t in tools}
        calls = []

        def call(name: str, args: dict):
            calls.append({"id": f"call_mock_{len(calls) + 1}", "type": "function",
                          "function": {"name": name, "arguments": json.dumps(args)}})

        def args_for(fn: dict) -> dict:
            params = fn.get("parameters", {})
            props = params.get("properties", {})
            names = list(dict.fromkeys(params.get("required", []) + [n for n in props if n == "accept_battle"]))
            return {n: self._value_for(n, props.get(n, {})) for n in names}

        if "note" not in by_name:
            fn = tools[0]["function"]
            if fn["name"] in ("answer", "battle_action"):
                call(fn["name"], args_for(fn))
            else:  # any other tool: as before, the first one with sample values
                call(fn["name"], sample_for(fn.get("parameters", {"type": "object", "properties": {}})))
            return calls
        call("note", {"intent": "Mock plan: build, recruit and move every hero.", "notes": "mock notes"})
        # A day's first reply only looks something up, so ModelAI answers it and asks again without a new summary
        has_results = any(m.get("role") == "tool" for m in messages)
        lookups = "lookup" in by_name
        if lookups and not has_results:
            call("lookup", {"kind": "creature", "name": "pikeman"})
            return calls
        for name, fn in by_name.items():
            if name in ("note", "end_turn", "lookup"):
                continue
            if name == "move":
                heroes = fn["parameters"]["properties"]["hero"].get("enum") or []
                for hero in heroes:
                    args = args_for(fn)
                    args["hero"] = hero
                    call("move", args)
            else:
                call(name, args_for(fn))
        # A day's first acting reply leaves end_turn out, so ModelAI sends the results back and asks again
        # (after a lookup-only reply the conversation holds one reply; direct-provider requests carry no replies)
        replies = sum(1 for m in messages if m.get("role") == "assistant")
        if "end_turn" in by_name and has_results and not (lookups and replies == 1):
            call("end_turn", {})
        return calls

    def _replayed(self, tools: list):
        names = {t["function"]["name"] for t in tools}
        kind = "plan" if "note" in names else "dialog" if "answer" in names else "battle" if "battle_action" in names else None
        with self.server.lock:
            queue = self.server.replay.get(kind) or []
            return queue.pop(0) if queue else None

    def _chat(self, body: dict, model: str, openrouter: bool = False):
        messages = body.get("messages") or []
        if not isinstance(messages, list) or not messages:
            return self._error(400, "messages must be a non-empty list")
        # As strict as OpenAI: every tool call of an assistant message is answered by a tool message right after it
        for i, m in enumerate(messages):
            ids = [c.get("id") for c in m.get("tool_calls") or []] if m.get("role") == "assistant" else []
            answered = []
            for following in messages[i + 1:]:
                if following.get("role") != "tool":
                    break
                answered.append(following.get("tool_call_id"))
            if ids and i + 1 < len(messages) and sorted(answered) != sorted(ids):
                return self._error(400, f"tool calls {ids} must each be answered by a tool message (got {answered})")
        prompt_tokens = tokens_of(messages) + tokens_of(body.get("tools") or [])
        message = {"role": "assistant", "content": None}
        tools = body.get("tools") or []
        finish = "stop"
        if self.server.args.fail_plans and any(t["function"]["name"] == "note" for t in tools):
            return self._error(500, "mock: plan calls fail (--fail-plans)", "internal_server_error")
        if tools and body.get("tool_choice") != "none":
            replayed = self._replayed(tools) if self.server.replay else None
            if replayed and replayed.get("tool_calls"):
                message = {"role": "assistant", "content": replayed.get("content"), "tool_calls": replayed["tool_calls"]}
            elif self.server.args.chat_mode == "play":
                message["tool_calls"] = self._play_calls(tools, messages)
            else:
                fn = tools[0]["function"]
                args = sample_for(fn.get("parameters", {"type": "object", "properties": {}}))
                message["tool_calls"] = [{"id": "call_mock_1", "type": "function",
                                          "function": {"name": fn["name"], "arguments": json.dumps(args)}}]
            finish = "tool_calls"
        else:
            message["content"] = "mock reply"
        completion_tokens = tokens_of(message)
        cin, cout = next(((c_in, c_out) for name, _, _, _, c_in, c_out, _ in MODELS if name == model), (1e-06, 2e-06))
        cost = prompt_tokens * cin + completion_tokens * cout
        reply = {
            "id": "chatcmpl-mock", "object": "chat.completion", "created": int(time.time()), "model": model,
            "choices": [{"index": 0, "message": message, "finish_reason": finish}],
            "usage": {"prompt_tokens": prompt_tokens, "completion_tokens": completion_tokens,
                      "total_tokens": prompt_tokens + completion_tokens,
                      "prompt_tokens_details": {"cached_tokens": 0}},
        }
        if openrouter:
            if (body.get("usage") or {}).get("include"):
                reply["usage"]["cost"] = cost
            return self._send(200, reply)
        self._send(200, reply, self._cost_headers(model, cost))

    def _anthropic(self, body: dict, model: str):
        """Anthropic Messages API: OpenAI-shaped replies converted to content blocks."""
        if not self.headers.get("anthropic-version"):
            return self._error(400, "anthropic-version header is required")
        if body.get("tool_choice", {}).get("type") in ("any", "tool"):
            return self._error(400, "tool_choice: type \"tool\" and \"any\" are not supported for this model.")
        if not isinstance(body.get("max_tokens"), int):
            return self._error(400, "max_tokens: Field required")
        tools = [{"type": "function", "function": {"name": t["name"], "description": t.get("description", ""),
                                                   "parameters": t.get("input_schema", {})}} for t in body.get("tools") or []]
        system = body.get("system") or []
        system_tokens = tokens_of(system) + tokens_of(body.get("tools") or [])
        cached = any(isinstance(b, dict) and b.get("cache_control") for b in system)
        key = json.dumps([body.get("tools"), system], sort_keys=True)
        with self.server.lock:
            hit = cached and self.server.last_anthropic_prefix == key
            self.server.last_anthropic_prefix = key
        content = []
        if tools:
            replayed = self._replayed(tools) if self.server.replay else None
            # Anthropic tool results are user messages with tool_result blocks
            has_results = any(isinstance(m.get("content"), list) and any(isinstance(b, dict) and b.get("type") == "tool_result" for b in m["content"])
                              for m in body.get("messages") or [])
            calls = replayed["tool_calls"] if replayed and replayed.get("tool_calls") else self._play_calls(tools, [{"role": "tool"}] if has_results else [])
            for call in calls:
                content.append({"type": "tool_use", "id": call["id"].replace("call_mock", "toolu_mock"),
                                "name": call["function"]["name"], "input": json.loads(call["function"]["arguments"] or "{}")})
        else:
            content.append({"type": "text", "text": "mock reply"})
        usage = {"input_tokens": tokens_of(body.get("messages") or []), "output_tokens": tokens_of(content),
                 "cache_creation_input_tokens": 0 if hit or not cached else system_tokens,
                 "cache_read_input_tokens": system_tokens if hit else 0}
        if not cached:
            usage["input_tokens"] += system_tokens
        self._send(200, {"id": "msg_mock", "type": "message", "role": "assistant", "model": model, "content": content,
                         "stop_reason": "tool_use" if tools else "end_turn", "stop_details": None, "usage": usage})

    def _pick(self, values: list):
        if self.server.args.prefer_end_turn:
            for value in values:
                if "end_turn" in str(value):
                    return value
        if self.server.args.decision_mode == "play":
            # varied picks so whole games run: end_turn every sixth call, else one of the first four
            with self.server.lock:
                self.server.counter += 1
                n = self.server.counter
            ends = [v for v in values if "end_turn" in str(v)]
            if ends and n % 6 == 0:
                return ends[0]
            others = [v for v in values if "end_turn" not in str(v)] or values
            return others[n % min(4, len(others))]
        return values[0]

    def _confidence(self) -> float:
        """0.9, or 0.1 every seventh decision in play mode (to exercise low-confidence fallbacks)."""
        if self.server.args.decision_mode == "play" and self.server.counter % 7 == 0:
            return 0.1
        return 0.9

    def _openai_decision(self, body: dict, model: str):
        # As strict as LiteLLM's /v1/decisions: a string, or user messages with input_text / input_image parts
        inputs = body.get("input")
        if not isinstance(inputs, str):
            for message in inputs if isinstance(inputs, list) else [None]:
                if not isinstance(message, dict) or message.get("role") != "user":
                    return self._error(400, "Invalid Decisions request: input messages must have role 'user'")
                content = message.get("content")
                if isinstance(content, list) and any(p.get("type") not in ("input_text", "input_image") for p in content):
                    return self._error(400, "Invalid Decisions request: content parts must be input_text or input_image")
        questions = body.get("questions")
        if not isinstance(questions, list) or not (1 <= len(questions) <= 400):
            return self._error(400, "questions must hold 1 to 400 questions")
        answers = []
        for q in questions:
            if model.startswith("refuse/"):
                answers.append({"type": "refusal", "name": q.get("name")})
                continue
            if q.get("type") != "choice":
                return self._error(400, "the mock only answers choice questions")
            choices = q.get("choices") or []
            if not (2 <= len(choices) <= 255):
                return self._error(400, "choice questions need 2 to 255 choices")
            values = [c["value"] for c in choices]
            if len(set(map(json.dumps, values))) != len(values):
                return self._error(400, "choice values must be unique")
            pick = self._pick(values)
            confidence = self._confidence()
            answers.append({"type": "choice", "name": q.get("name"), "choice": pick, "confidence": confidence,
                            "probabilities": [{"value": v, "probability": confidence if v == pick else (1 - confidence) / (len(values) - 1)}
                                              for v in values]})
        input_tokens = tokens_of(body.get("input")) + tokens_of(questions)
        reply = {"model": model, "answers": answers,
                 "usage": {"input_tokens": input_tokens,
                           "input_tokens_details": {"cached_tokens": 0, "cache_write_tokens": 0},
                           "output_tokens": 0, "output_tokens_details": {"reasoning_tokens": 0},
                           "total_tokens": input_tokens}}
        headers = self._cost_headers(model, input_tokens * 1e-07) if self.server.args.decision_cost_header else {}
        self._send(200, reply, headers)

    def _openrouter_decision(self, body: dict, model: str):
        questions = body.get("questions")
        if not isinstance(questions, dict) or not questions or "state" not in body:
            return self._error(400, "state and a questions object are required")
        answers = {}
        for name, q in questions.items():
            if model.startswith("refuse/"):
                answers[name] = {"type": "refusal"}
                continue
            if q.get("type") != "choice" or not isinstance(q.get("criteria"), dict) or len(q["criteria"]) < 2:
                return self._error(400, "the mock only answers choice questions with 2 or more criteria")
            options = list(q["criteria"])
            pick = self._pick(options)
            answers[name] = {"type": "choice", "choice": pick, "confidence": 0.8,
                             "probabilities": {o: (0.8 if o == pick else 0.2 / (len(options) - 1)) for o in options}}
        input_tokens = tokens_of(body.get("state")) + tokens_of(questions)
        reply = {"id": "gen-dec-mock", "model": model, "provider": "TypeSafe", "answers": answers,
                 "usage": {"input_tokens": input_tokens, "output_tokens": 10,
                           "cost": round(input_tokens * 2e-07 + 10 * 1e-06, 9)}}
        self._send(200, reply)


def load_replay(path: str) -> dict:
    """Recorded assistant replies of a ModelAI transcript, by kind (plan, dialog, battle), in order."""
    kinds = {"plan": "plan", "continue": "plan", "replan": "plan", "dialog": "dialog", "battle": "battle"}
    queues: dict = {"plan": [], "dialog": [], "battle": []}
    with open(path) as f:
        for line in f:
            try:
                entry = json.loads(line)
            except json.JSONDecodeError:
                continue
            if entry.get("type") == "call" and entry.get("ok") and entry.get("purpose") in kinds:
                queues[kinds[entry["purpose"]]].append(entry.get("reply") or {})
    return queues


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--host", default="127.0.0.1")
    p.add_argument("--port", type=int, default=4000, help="0 picks a free port")
    p.add_argument("--port-file", help="write the URL here once listening")
    p.add_argument("--key", default="", help="require this Bearer key (default: no auth)")
    p.add_argument("--slow-seconds", type=float, default=5.0)
    p.add_argument("--prefer-end-turn", action="store_true")
    p.add_argument("--no-model-group-info", action="store_true", help="404 on /model_group/info, like old proxies")
    p.add_argument("--decision-cost-header", action="store_true",
                   help="add x-litellm-response-cost to /v1/decisions replies (LiteLLM routing)")
    p.add_argument("--chat-mode", choices=["play", "first"], default="play",
                   help="play: ModelAI-shaped plans and answers (default); first: one call of the first tool")
    p.add_argument("--decision-mode", choices=["first", "play"], default="first",
                   help="first: decisions pick the first option (default); play: varied picks and some low confidence")
    p.add_argument("--fail-plans", action="store_true",
                   help="ModelAI turn plans fail with HTTP 500 (dialog and battle calls still work)")
    p.add_argument("--replay", help="ModelAI transcript (.jsonl) whose recorded replies are played back")
    p.add_argument("--verbose", action="store_true")
    args = p.parse_args()

    class Server(ThreadingHTTPServer):
        request_queue_size = 128  # default 5 drops bursts of parallel calls

    server = Server((args.host, args.port), Handler)
    server.daemon_threads = True
    server.args = args
    server.lock = threading.Lock()
    server.requests = []
    server.last_anthropic_prefix = None
    server.counter = 0
    server.replay = load_replay(args.replay) if args.replay else {}
    url = f"http://{args.host}:{server.server_address[1]}"
    if args.port_file:
        with open(args.port_file, "w") as f:
            f.write(url)
    print(f"MOCK_ROUTER_URL={url}", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
