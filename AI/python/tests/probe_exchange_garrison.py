# Usage: python3 tests/probe_exchange_garrison.py Maps/bench/<map> <port> <max_days> <run_name>
"""Probe bot: uses the exchange, swap_garrison and leave_army options whenever they are offered,
checks in the next state that troops really moved, and reports what happened.

Expected: every offered action succeeds (0 failed), and each kind is used at least once on s2p_seed1
within 30 days (the greedy bot hires a second hero, which meets the first).
"""
import collections
import json
import os
import subprocess
import sys
import threading
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from vcmi_bridge.controller import Controller  # noqa: E402
from vcmi_bridge.greedy import GreedyBot  # noqa: E402
from run_match import VCMI_BIN, RUNS  # noqa: E402

KINDS = ("exchange", "swap_garrison", "leave_army")
counts = collections.Counter()
events = []


def creatures(army):
    return sum(stack["count"] for stack in army)


class ExchangeProbe(GreedyBot):
    def __init__(self):
        super().__init__()
        self.pending = None
        self.used = set()
        self.uses = []

    def _check(self, s):
        kind, option, before = self.pending
        lr = s.get("last_result") or {}
        counts[kind + (":ok" if lr.get("ok") else ":fail")] += 1
        heroes = {h["id"]: h for h in s["heroes"]}
        towns = {t["id"]: t for t in s["towns"]}
        detail = {"result": {k: lr.get(k) for k in ("ok", "error", "stacks_moved", "artifacts_moved")}, "where": before.get("where")}
        if kind == "exchange" and lr.get("ok"):
            giver, taker = heroes.get(option["hero"]), heroes.get(option["other"])
            if giver and taker:
                detail["giver_creatures"] = (before["giver"], creatures(giver["army"]))
                detail["taker_creatures"] = (before["taker"], creatures(taker["army"]))
                moved = creatures(taker["army"]) > before["taker"] and creatures(giver["army"]) < before["giver"]
                if before["giver"] <= 1:
                    counts["exchange:one_creature_kept"] += 1  # a hero keeps one creature; only artifacts can move
                else:
                    counts["exchange:troops_moved" if moved else "exchange:troops_not_moved"] += 1
        if kind == "leave_army" and lr.get("ok"):
            town = towns.get(option["town"])
            if town:
                detail["garrison_creatures"] = (before["garrison"], creatures(town["garrison"]))
                counts["leave_army:troops_moved" if creatures(town["garrison"]) > before["garrison"] else "leave_army:troops_not_moved"] += 1
        if kind == "swap_garrison" and lr.get("ok"):
            town = towns.get(option["town"])
            if town:
                detail["heroes"] = (before["heroes"], (town["visiting_hero"], town["garrison_hero"]))
                counts["swap_garrison:changed" if (town["visiting_hero"], town["garrison_hero"]) != before["heroes"] else "swap_garrison:unchanged"] += 1
        events.append((s["day"], kind, option["id"], detail))
        self.pending = None

    def act(self, s):
        if self.pending:
            self._check(s)
        heroes = {h["id"]: h for h in s["heroes"]}
        towns = {t["id"]: t for t in s["towns"]}
        for option in s["options"]:
            if option["type"] not in KINDS or option["id"] in self.used:
                continue
            # leave_army once; swap_garrison twice (into the garrison and out again), so heroes still walk around
            uses = sum(1 for u in self.uses if u == option["type"])
            if (option["type"] == "leave_army" and uses >= 1) or (option["type"] == "swap_garrison" and uses >= 2):
                continue
            # a hero parked in a garrison can't meet the others, so garrison swaps come after two exchanges
            if option["type"] == "swap_garrison" and s["day"] < 20 and counts["exchange:ok"] < 2:
                continue
            if option["type"] != "swap_garrison":
                self.used.add(option["id"])
            self.uses.append(option["type"])
            before = {}
            if option["type"] == "exchange":
                before = {"giver": creatures(heroes[option["hero"]]["army"]), "taker": creatures(heroes[option["other"]]["army"]),
                          "where": [(h["id"], h["pos"], h["in_town"], h["movement"]) for h in (heroes[option["hero"]], heroes[option["other"]])]}
            elif option["type"] == "leave_army":
                before = {"garrison": creatures(towns[option["town"]]["garrison"])}
            else:
                town = towns[option["town"]]
                before = {"heroes": (town["visiting_hero"], town["garrison_hero"])}
            counts[option["type"] + ":offered"] += 1
            self.pending = (option["type"], option, before)
            return {k: v for k, v in option.items() if k not in ("id", "desc")}
        return super().act(s)


def main():
    mapname, port, days, run = sys.argv[1], int(sys.argv[2]), sys.argv[3], sys.argv[4]
    c = Controller(ExchangeProbe(), port=port)
    t = threading.Thread(target=c.serve, daemon=True)
    t.start()
    rd = RUNS / run
    rd.mkdir(parents=True, exist_ok=True)
    p = subprocess.run(["./vcmiclient", "--headless", "--testmap", mapname, "--logLocation", str(rd), "--game-seed", "1",
                        "--opponent", f"red=external:{port}", "--max-days", days, "--results", str(rd / "results.json")],
                       cwd=VCMI_BIN, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=900)
    t.join(5)
    res = json.loads((rd / "results.json").read_text()) if (rd / "results.json").exists() else None
    print(mapname, "exit", p.returncode, "end", res and res["end_reason"], "day", res and res["day"])
    print("counts", dict(counts))
    for e in events[:15]:
        print("  ", e)
    failed = sum(v for k, v in counts.items() if k.endswith(":fail") or k.endswith("not_moved") or k.endswith("unchanged"))
    print("failed actions", failed, "failed battle", c.log.failed_battle_actions, "bot errors", c.log.errors)


if __name__ == "__main__":
    main()
