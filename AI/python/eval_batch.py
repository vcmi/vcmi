"""Evaluation batches (W9): headless games of one opponent against another, with a report.

  python3 eval_batch.py --model litellm:mock/chat-large --versus builtin:Nullkiller2 \\
      --maps Maps/bench/s2p_seed1 --seeds 1,2,3,4 --max-days 60 --both-colours \\
      --vcmi-arg=--ai-env-file=/path/empty.env --vcmi-arg=--ai-router-url=http://127.0.0.1:4000

Every (map, seed, colour) game is played with the same --game-seed for every opponent, so the start
(random towns, heroes, monsters and treasure) is the same; later turns differ with the players' choices.
On 2-player maps the model plays red and the other opponent blue (and the reverse with --both-colours);
on larger maps the other colours get --versus too.

Prints a table and writes <runs>/<name>/eval.json and eval.md with, per opponent: games, wins, losses,
draws, win rate, days survived, the final strength numbers against the other side (army strength,
income, towns, score), and per game cost, calls and fallbacks.
"""
from __future__ import annotations

import argparse
import json
import os
import re
import statistics
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from run_match import RUNS, VCMI_BIN

COLOURS = ["red", "blue", "tan", "green", "orange", "purple", "teal", "pink"]
STRENGTH = ["army_strength", "income", "towns", "heroes", "score", "map_explored"]
CHECKPOINTS = ["7", "14", "28"]  # days compared; the results file has them for every player alive then
RATIOS = ["army_strength", "income", "map_explored"]


def players_on(mapname: str) -> int:
    """Player count from the bench map name ("l4p_seed2" -> 4); 2 when the name doesn't say."""
    match = re.match(r"^[a-z](\d)p_", Path(mapname).name)
    return int(match.group(1)) if match else 2


def play(job: dict, args) -> dict:
    run_dir = RUNS / args.name / job["key"]
    run_dir.mkdir(parents=True, exist_ok=True)
    results_file = run_dir / "results.json"
    results_file.unlink(missing_ok=True)
    command = ["./vcmiclient", "--headless", "--testmap", job["map"], "--logLocation", str(run_dir),
               "--results", str(results_file), "--max-days", str(args.max_days), "--game-seed", str(job["seed"])]
    for colour, opponent in job["opponents"].items():
        command += ["--opponent", f"{colour}={opponent}"]
    command += args.vcmi_arg
    env = {k: v for k, v in os.environ.items() if k not in ("VCMI_EXTERNAL_AI_PLAYERS", "VCMI_MAX_DAYS", "VCMI_RESULTS_FILE")}
    started = time.time()
    with open(run_dir / "stdout.txt", "wb") as out:
        proc = subprocess.Popen(command, cwd=VCMI_BIN, env=env, stdout=out, stderr=subprocess.STDOUT)
        try:
            proc.wait(timeout=args.max_seconds)
            process = f"exited({proc.returncode})"
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
            process = "timeout"
    game = {**job, "process": process, "wall_seconds": round(time.time() - started, 1), "run_dir": str(run_dir)}
    if not results_file.exists():
        game["error"] = "no results file"
        return game
    results = json.loads(results_file.read_text())
    game["end_reason"] = results.get("end_reason")
    game["day"] = results.get("day")
    budget = results.get("ai_budget") or {}
    game["players"] = {}
    for p in results.get("players", []):
        ai = p.get("ai") or {}
        spend = (budget.get("players") or {}).get(p["color"], {})
        game["players"][p["color"]] = {
            "opponent": p.get("opponent") or "", "outcome": p.get("outcome"), "ended_day": p.get("ended_day"),
            "stats": {k: (p.get("stats") or {}).get(k) for k in STRENGTH},
            "strength_by_day": p.get("strength_by_day") or {},
            "cost_usd": spend.get("cost_usd", 0.0), "calls": spend.get("calls", 0),
            "subscription": spend.get("subscription", False),
            "input_tokens": spend.get("input_tokens", 0), "output_tokens": spend.get("output_tokens", 0),
            "fallback_turns": ai.get("fallback_turns", 0), "failed_calls": ai.get("failed_calls", 0),
            "failed_model_actions": ai.get("failed_model_actions", 0),
            "model_share": ai.get("model_share"), "battle_model_share": ai.get("battle_model_share"),
        }
    return game


def jobs_for(args) -> list[dict]:
    jobs = []
    for mapname in args.maps:
        count = players_on(mapname)
        for seed in args.seeds:
            assignments = [0] + ([1] if args.both_colours else [])
            for model_slot in assignments:
                opponents = {}
                for i, colour in enumerate(COLOURS[:count]):
                    opponents[colour] = args.model if i == model_slot else args.versus
                key = f"{Path(mapname).name}-s{seed}-{COLOURS[model_slot]}"
                jobs.append({"key": key, "map": mapname, "seed": seed, "model_colour": COLOURS[model_slot], "opponents": opponents})
    return jobs


def mean(values):
    values = [v for v in values if v is not None]
    return round(statistics.mean(values), 3) if values else None


def summarise(games: list[dict], model: str, versus: str) -> dict:
    rows = []
    for g in games:
        if "players" not in g:
            continue
        me = g["players"].get(g["model_colour"], {})
        others = [p for c, p in g["players"].items() if c != g["model_colour"]]
        strongest = max(others, key=lambda p: (p["stats"].get("score") or 0), default={"stats": {}})
        row = {"key": g["key"], "outcome": me.get("outcome"), "day": g["day"],
               "days_survived": me.get("ended_day") or g["day"], "cost_usd": me.get("cost_usd", 0.0),
               "calls": me.get("calls", 0), "fallback_turns": me.get("fallback_turns", 0),
               "model_share": me.get("model_share"), "battle_model_share": me.get("battle_model_share")}
        # strength against the strongest other player at fixed days, while both were alive
        for day in CHECKPOINTS:
            mine = me.get("strength_by_day", {}).get(day)
            theirs = [p["strength_by_day"][day] for p in others if day in p.get("strength_by_day", {})]
            for k in RATIOS:
                best = max((t.get(k) or 0 for t in theirs), default=0)
                row[f"{k}_d{day}"] = round(mine[k] / best, 3) if mine and best else None
        rows.append(row)
    wins = sum(r["outcome"] == "won" for r in rows)
    losses = sum(r["outcome"] == "lost" for r in rows)
    return {
        "model": model, "versus": versus, "games": len(rows), "failed_games": len(games) - len(rows),
        "wins": wins, "losses": losses, "draws": len(rows) - wins - losses,
        "win_rate": round(wins / len(rows), 3) if rows else None,
        "mean_days_survived": mean([r["days_survived"] for r in rows]),
        "mean_days_survived_in_losses": mean([r["days_survived"] for r in rows if r["outcome"] == "lost"]),
        "mean_cost_usd": mean([r["cost_usd"] for r in rows]),
        "mean_calls": mean([r["calls"] for r in rows]),
        "mean_fallback_turns": mean([r["fallback_turns"] for r in rows]),
        "mean_model_share": mean([r["model_share"] for r in rows]),
        "mean_battle_model_share": mean([r["battle_model_share"] for r in rows]),
        **{f"mean_{k}_d{day}": mean([r[f"{k}_d{day}"] for r in rows]) for k in RATIOS for day in CHECKPOINTS},
        "per_game": rows,
    }


def markdown(summary: dict) -> str:
    s = summary
    lines = [f"**{s['model']}** vs **{s['versus']}**: {s['games']} games ({s['failed_games']} failed to run)", "",
             "| | |", "|---|---|",
             f"| Wins / losses / draws | {s['wins']} / {s['losses']} / {s['draws']} (win rate {s['win_rate']}) |",
             f"| Days survived (mean; in losses) | {s['mean_days_survived']}; {s['mean_days_survived_in_losses']} |",
             *[f"| Day {d}: army strength, income, map explored vs the strongest other player (mean ratio) | "
               f"{s[f'mean_army_strength_d{d}']}, {s[f'mean_income_d{d}']}, {s[f'mean_map_explored_d{d}']} |" for d in CHECKPOINTS],
             f"| Cost per game (mean, USD) | {s['mean_cost_usd']} |",
             f"| Calls per game (mean) | {s['mean_calls']} |",
             f"| Fallback turns per game (mean) | {s['mean_fallback_turns']} |",
             f"| Share of adventure steps / battle unit turns the model chose (mean; the rest VCMI played) | "
             f"{s['mean_model_share']} / {s['mean_battle_model_share']} |", "",
             "| Game | Outcome | Days | Army ratio d7 / d14 | Income ratio d7 / d14 | Cost | Calls |", "|---|---|---|---|---|---|---|"]
    for r in s["per_game"]:
        lines.append(f"| {r['key']} | {r['outcome']} | {r['days_survived']} | {r['army_strength_d7']} / {r['army_strength_d14']} | "
                     f"{r['income_d7']} / {r['income_d14']} | "
                     f"{r['cost_usd']:.4f} | {r['calls']} |")
    return "\n".join(lines) + "\n"


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--model", required=True, help="opponent id under test, e.g. litellm:mock/chat-large")
    p.add_argument("--versus", default="builtin:Nullkiller2", help="the other players' opponent id")
    p.add_argument("--maps", nargs="+", default=["Maps/bench/s2p_seed1"])
    p.add_argument("--seeds", default="1,2,3,4", help="comma-separated game seeds; the same for every opponent")
    p.add_argument("--max-days", type=int, default=60)
    p.add_argument("--max-seconds", type=float, default=900)
    p.add_argument("--both-colours", action="store_true", help="also play each game with the colours swapped")
    p.add_argument("--parallel", type=int, default=4)
    p.add_argument("--name", default=time.strftime("eval-%Y%m%d-%H%M%S"))
    p.add_argument("--vcmi-arg", action="append", default=[])
    args = p.parse_args()
    args.seeds = [int(s) for s in args.seeds.split(",") if s]

    jobs = jobs_for(args)
    with ThreadPoolExecutor(args.parallel) as pool:
        games = list(pool.map(lambda job: play(job, args), jobs))
    summary = summarise(games, args.model, args.versus)
    out = RUNS / args.name
    (out / "eval.json").write_text(json.dumps({"summary": summary, "games": games}, indent=1))
    (out / "eval.md").write_text(markdown(summary))
    print(markdown(summary))
    print(f"details: {out / 'eval.json'}")
    return 0 if summary["failed_games"] == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
