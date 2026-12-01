# Usage: python3 tests/random_options_bot.py Maps/bench/<map> <port> <max_days> <run_name> [seed]
"""Plays only actions taken from the state's "options" list, at random, and reports how many were rejected.

Every option is meant to be an action the server accepts right now, so the expected count is 0.
Battles and dialogs use the greedy bot's rules.
"""
import collections
import json
import os
import random
import subprocess
import sys
import threading
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
from vcmi_bridge.controller import Controller  # noqa: E402
from vcmi_bridge.greedy import GreedyBot  # noqa: E402
from run_match import VCMI_BIN, RUNS  # noqa: E402

counts = collections.Counter()
failures = []


class RandomOptionsBot(GreedyBot):
    def __init__(self, seed):
        super().__init__()
        self.rng = random.Random(seed)
        self.pending = None
        self.actions_this_turn = 0
        self.day = -1

    def act(self, s):
        lr = s.get("last_result")
        if self.pending and lr is not None:
            counts[self.pending + (":ok" if lr.get("ok") else ":fail")] += 1
            if not lr.get("ok") and len(failures) < 20:
                failures.append(lr)
        self.pending = None
        if s["day"] != self.day:
            self.day, self.actions_this_turn = s["day"], 0
        options = s["options"]
        counts["options_seen"] += len(options)
        if self.actions_this_turn >= 15 or len(options) <= 1:
            return {"type": "end_turn"}
        self.actions_this_turn += 1
        option = self.rng.choice([o for o in options if o["type"] != "end_turn"])
        self.pending = option["type"]
        return option


def main():
    mapname, port, days, run = sys.argv[1], int(sys.argv[2]), sys.argv[3], sys.argv[4]
    seed = int(sys.argv[5]) if len(sys.argv) > 5 else 1
    c = Controller(RandomOptionsBot(seed), port=port)
    t = threading.Thread(target=c.serve, daemon=True)
    t.start()
    rd = RUNS / run
    rd.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, VCMI_EXTERNAL_AI_PLAYERS="red", VCMI_EXTERNAL_AI_PORT=str(port), VCMI_MAX_DAYS=days,
               VCMI_RESULTS_FILE=str(rd / "results.json"))
    p = subprocess.run(["./vcmiclient", "--headless", "--testmap", mapname, "--logLocation", str(rd)],
                       cwd=VCMI_BIN, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=900)
    t.join(5)
    res = json.loads((rd / "results.json").read_text()) if (rd / "results.json").exists() else None
    print(mapname, "exit", p.returncode, "end", res and res["end_reason"], "day", res and res["day"])
    print("counts", dict(counts))
    print("rejected options", sum(v for k, v in counts.items() if k.endswith(":fail")))
    for f in failures:
        print("  ", json.dumps(f)[:300])
    print("failed battle", c.log.failed_battle_actions, "bot errors", c.log.errors)


if __name__ == "__main__":
    main()
