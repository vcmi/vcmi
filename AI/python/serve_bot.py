"""Serve the greedy bot on one port for a vcmiclient started separately.

Example (two shells):
  python3 serve_bot.py --port 7777
  vcmiclient --headless --testmap Maps/bench/s2p_seed1 --opponent red=external:7777 --max-days 60 --results out.json
Prints the bot's match summary as JSON when the game closes the connection.
"""
from __future__ import annotations

import argparse
import dataclasses
import json
import sys

from vcmi_bridge.controller import Controller
from vcmi_bridge.greedy import GreedyBot


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--port", type=int, default=7777)
    p.add_argument("--accept-timeout", type=float, default=120, help="seconds to wait for the game to connect")
    p.add_argument("--auto-battles", action="store_true", help="let VCMI's BattleAI fight for the bot")
    p.add_argument("--auto-dialogs", action="store_true", help="let VCMI answer dialogs for the bot")
    args = p.parse_args()
    controller = Controller(GreedyBot(battles=not args.auto_battles, dialogs=not args.auto_dialogs), port=args.port)
    print(f"listening on 127.0.0.1:{args.port}", flush=True)
    log = controller.serve(accept_timeout=args.accept_timeout)
    summary = dataclasses.asdict(log)
    summary.pop("first_state", None)
    summary.pop("hello", None)
    print(json.dumps(summary, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
