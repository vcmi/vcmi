"""Socket server that VCMI's ExternalAI connects to.

Protocol v2: one JSON object per line in each direction. Messages from VCMI that
need a reply, and what the bot method returns:
  hello    -> bot.config()          {"type": "config", "battles": "external"|"auto", "dialogs": ...}
  state    -> bot.act(state)        an adventure-map action
  question -> bot.answer(question)  {"value": <one of question["choices"]>}
  battle   -> bot.battle(battle)    a battle action, or {"type": "auto"} for VCMI's BattleAI
Notifications (no reply): game_over, battle_end.
"""
from __future__ import annotations

import json
import socket
from dataclasses import dataclass, field
from typing import Any, Callable


class BaseBot:
    """Defaults: VCMI handles battles and dialogs. Override what you want to control."""

    def config(self) -> dict[str, Any]:
        return {"type": "config", "battles": "auto", "dialogs": "auto"}

    def act(self, state: dict[str, Any]) -> dict[str, Any]:
        return {"type": "end_turn"}

    def answer(self, question: dict[str, Any]) -> dict[str, Any]:
        return {"value": question["default"]}

    def battle(self, battle: dict[str, Any]) -> dict[str, Any]:
        return {"type": "auto"}

    def notify(self, message: dict[str, Any]) -> None:
        pass


@dataclass
class MatchLog:
    hello: dict[str, Any] | None = None
    states: int = 0
    actions: dict[str, int] = field(default_factory=dict)
    failed_actions: int = 0
    questions: dict[str, int] = field(default_factory=dict)
    battle_turns: int = 0
    battle_actions: dict[str, int] = field(default_factory=dict)
    failed_battle_actions: int = 0
    server_rejected_battle_actions: int = 0  # refused by the server after our checks passed (should stay 0)
    battles_won: int = 0
    battles_lost: int = 0
    last_day: int = 0
    game_over: list[dict[str, Any]] = field(default_factory=list)
    first_state: dict[str, Any] | None = None
    errors: list[str] = field(default_factory=list)


def _count(counter: dict[str, int], key: str) -> None:
    counter[key] = counter.get(key, 0) + 1


class Controller:
    def __init__(self, bot: BaseBot, port: int = 7777, on_message: Callable[[dict], None] | None = None):
        self.bot = bot
        self.port = port
        self.on_message = on_message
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
                if self.on_message:
                    self.on_message(msg)
                reply = self._handle(msg)
                if reply is not None:
                    stream.write((json.dumps(reply) + "\n").encode())
                    stream.flush()
        self._server.close()
        return self.log

    def _handle(self, msg: dict[str, Any]) -> dict[str, Any] | None:
        log = self.log
        kind = msg.get("type")
        if kind == "hello":
            log.hello = msg
            return self.bot.config()
        if kind == "state":
            log.states += 1
            log.last_day = msg.get("day", log.last_day)
            if log.first_state is None:
                log.first_state = msg
            last = msg.get("last_result")
            if last is not None and not last.get("ok"):
                log.failed_actions += 1
            action = self._safely(self.bot.act, msg, {"type": "end_turn"})
            _count(log.actions, action["type"])
            return action
        if kind == "question":
            _count(log.questions, msg.get("kind", "?"))
            return self._safely(self.bot.answer, msg, {"value": msg["default"]})
        if kind == "battle":
            log.battle_turns += 1
            last = msg.get("last_result")
            if last is not None and not last.get("ok"):
                log.failed_battle_actions += 1
            action = self._safely(self.bot.battle, msg, {"type": "auto"})
            _count(log.battle_actions, action.get("type", "?"))
            return action
        if kind == "battle_end":
            log.server_rejected_battle_actions = max(log.server_rejected_battle_actions,
                                                     msg.get("server_rejected_actions", 0))
            if msg.get("won"):
                log.battles_won += 1
            else:
                log.battles_lost += 1
        if kind == "game_over":
            log.game_over.append(msg)
        self.bot.notify(msg)
        return None

    def _safely(self, fn, msg, fallback):
        """A bot exception must not stall the game: log it and send the fallback."""
        try:
            return fn(msg)
        except Exception as e:  # noqa: BLE001
            if len(self.log.errors) < 20:
                self.log.errors.append(f"{fn.__name__}: {e!r}")
            return fallback
