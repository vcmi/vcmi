"""Run one headless VCMI game with some players driven by a Python bot.

Example:
  python3 run_match.py --map Maps/bench/s2p_seed1 --external red --max-days 60
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import threading
import time
from collections import Counter
from pathlib import Path

from vcmi_bridge.controller import Controller
from vcmi_bridge.greedy import GreedyBot

REPO = Path(__file__).resolve().parents[2]
# vcmiclient folder (default: the fork's own build) and where run folders go
VCMI_BIN = Path(os.environ.get("VCMI_BIN", REPO / "build" / "bin"))
RUNS = Path(os.environ.get("VCMI_RUNS_DIR", REPO / "build" / "ai-runs"))


def main() -> int:
    p = argparse.ArgumentParser()
    p.add_argument("--map", default="Maps/bench/s2p_seed1")
    p.add_argument("--external", default="red", help="colour driven by the Python bot; empty for none")
    p.add_argument("--port", type=int, default=7777)
    p.add_argument("--max-days", type=int, default=0, help="end the game with no winner after this many days (0 = no cap)")
    p.add_argument("--max-seconds", type=float, default=600, help="safety net: kill the client after this long")
    p.add_argument("--run-name", default=time.strftime("bridge-%Y%m%d-%H%M%S"))
    p.add_argument("--auto-battles", action="store_true", help="let VCMI's BattleAI fight for the bot")
    p.add_argument("--auto-dialogs", action="store_true", help="let VCMI answer dialogs for the bot")
    p.add_argument("--dump-first-state", action="store_true")
    p.add_argument("--opponent", action="append", default=[],
                   help="extra vcmiclient --opponent <color>=<id>, e.g. blue=litellm:mock/chat-large; repeatable")
    p.add_argument("--vcmi-arg", action="append", default=[],
                   help="extra vcmiclient argument, e.g. --vcmi-arg=--ai-router-url=http://127.0.0.1:4000; repeatable")
    args = p.parse_args()

    run_dir = RUNS / args.run_name
    run_dir.mkdir(parents=True, exist_ok=True)

    controller = Controller(GreedyBot(battles=not args.auto_battles, dialogs=not args.auto_dialogs), port=args.port)
    result: dict = {}

    def serve():
        try:
            result["log"] = controller.serve()
        except Exception as e:  # surfaced in the summary
            result["error"] = repr(e)

    thread = threading.Thread(target=serve, daemon=True)
    if args.external:
        thread.start()

    results_file = run_dir / "results.json"
    results_file.unlink(missing_ok=True)
    command = ["./vcmiclient", "--headless", "--testmap", args.map, "--logLocation", str(run_dir),
               "--results", str(results_file)]
    # The bot serves one connection, so it drives the first colour listed
    for colour in [c for c in args.external.split(",") if c][:1]:
        command += ["--opponent", f"{colour}=external:{args.port}"]
    for opponent in args.opponent:
        command += ["--opponent", opponent]
    if args.max_days > 0:
        command += ["--max-days", str(args.max_days)]
    command += args.vcmi_arg
    env = {k: v for k, v in os.environ.items() if k not in ("VCMI_EXTERNAL_AI_PLAYERS", "VCMI_MAX_DAYS", "VCMI_RESULTS_FILE")}
    started = time.time()
    with open(run_dir / "stdout.txt", "wb") as out:
        proc = subprocess.Popen(command, cwd=VCMI_BIN, env=env, stdout=out, stderr=subprocess.STDOUT)
        try:
            proc.wait(timeout=args.max_seconds)
            outcome = f"exited({proc.returncode})"
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
            outcome = "timeout"
    elapsed = time.time() - started
    if args.external:
        thread.join(timeout=5)

    log = result.get("log") or controller.log
    vcmi_results = json.loads(results_file.read_text()) if results_file.exists() else None
    summary = {
        "map": args.map,
        "external": args.external,
        "process": outcome,
        "end_reason": vcmi_results["end_reason"] if vcmi_results else "no_results_file",
        "results": vcmi_results,
        "wall_seconds": round(elapsed, 1),
        "last_day_seen_by_bot": log.last_day,
        "states": log.states,
        "actions": log.actions,
        "failed_actions": log.failed_actions,
        "questions": log.questions,
        "battle_turns": log.battle_turns,
        "battle_actions": log.battle_actions,
        "failed_battle_actions": log.failed_battle_actions,
        "server_rejected_battle_actions": log.server_rejected_battle_actions,
        "battles_won": log.battles_won,
        "battles_lost": log.battles_lost,
        "bot_errors": log.errors,
        "game_over_events": log.game_over,
        "error": result.get("error"),
        "run_dir": str(run_dir),
    }
    if args.dump_first_state and log.first_state:
        (run_dir / "first_state.json").write_text(json.dumps(log.first_state, indent=1))
    (run_dir / "summary.json").write_text(json.dumps(summary, indent=1))
    print(json.dumps(summary, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
