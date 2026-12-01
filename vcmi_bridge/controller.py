"""Socket server that VCMI's ExternalAI connects to.

Protocol: one JSON object per line in each direction.
  VCMI -> us: hello, state (we must answer with one action), game_over
  us -> VCMI: {"type": "move"|"build"|"recruit"|"recruit_hero"|"end_turn", ...}
"""
from __future__ import annotations

import json
import socket
from dataclasses import dataclass, field
from typing import Any, Callable, Protocol


class Bot(Protocol):
    def act(self, state: dict[str, Any]) -> dict[str, Any]: ...


@dataclass
class MatchLog:
    hello: dict[str, Any] | None = None
    states: int = 0
    actions: dict[str, int] = field(default_factory=dict)
    failed_actions: int = 0
    last_day: int = 0
    game_over: list[dict[str, Any]] = field(default_factory=list)
    first_state: dict[str, Any] | None = None


class Controller:
    def __init__(self, bot: Bot, port: int = 7777, on_state: Callable[[dict], None] | None = None):
        self.bot = bot
        self.port = port
        self.on_state = on_state
        self.log = MatchLog()
        self._server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self._server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self._server.bind(("127.0.0.1", port))
        self._server.listen(1)

    def serve(self, accept_timeout: float = 60.0) -> MatchLog:
        self._server.settimeout(accept_timeout)
        conn, _ = self._server.accept()
        conn.settimeout(None)
        with conn, conn.makefile("rwb") as stream:
            for raw in stream:
                if not raw.strip():
                    continue
                msg = json.loads(raw)
                kind = msg.get("type")
                if kind == "hello":
                    self.log.hello = msg
                elif kind == "game_over":
                    self.log.game_over.append(msg)
                elif kind == "state":
                    self._handle_state(msg, stream)
        self._server.close()
        return self.log

    def _handle_state(self, state: dict[str, Any], stream) -> None:
        log = self.log
        log.states += 1
        log.last_day = state.get("day", log.last_day)
        if log.first_state is None:
            log.first_state = state
        last = state.get("last_result")
        if last is not None and not last.get("ok"):
            log.failed_actions += 1
        if self.on_state:
            self.on_state(state)

        action = self.bot.act(state)
        log.actions[action["type"]] = log.actions.get(action["type"], 0) + 1
        stream.write((json.dumps(action) + "\n").encode())
        stream.flush()
