"""Headless battle-lab batches (W14): run battle setups across seeds and both sides, with a report.

  python3 battle_batch.py --model litellm:mock/chat-large --versus builtin:BattleAI \\
      --setups bench/battles/skirmish_field.json bench/battles/siege_citadel.json bench/battles/magic_plains_duel.json \\
      --seeds 1,2,3,4 --both-sides \\
      --vcmi-arg=--ai-env-file=/path/empty.env --vcmi-arg=--ai-router-url=http://127.0.0.1:4000

Reuses eval_batch.py's runner conventions: prints a Markdown summary and writes
<runs>/<name>/battle_eval.json and battle_eval.md with per-opponent win rate, loss ratio,
rounds, cost, calls, fallbacks and a per-setup table.
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from eval_batch import mean
from run_match import RUNS, VCMI_BIN

HERE = Path(__file__).resolve().parent
DEFAULT_SETUPS = [
    str(HERE / "bench" / "battles" / "skirmish_field.json"),
    str(HERE / "bench" / "battles" / "siege_citadel.json"),
    str(HERE / "bench" / "battles" / "magic_plains_duel.json"),
]


def resolve_setup(path_str: str) -> Path:
    p = Path(path_str)
    if p.exists():
        return p.resolve()
    rel = HERE / path_str
    if rel.exists():
        return rel.resolve()
    return p.resolve()


def play_battle(job: dict, args) -> dict:
    run_dir = RUNS / args.name / job["key"]
    run_dir.mkdir(parents=True, exist_ok=True)
    results_file = run_dir / "results.json"
    results_file.unlink(missing_ok=True)

    command = [
        "./vcmiclient", "--headless",
        "--battle", str(job["setup"]),
        "--battle-seed", str(job["seed"]),
        "--logLocation", str(run_dir),
        "--results", str(results_file),
    ]
    for colour, opponent in job["opponents"].items():
        command += ["--opponent", f"{colour}={opponent}"]
    command += args.vcmi_arg

    env = {
        k: v for k, v in os.environ.items()
        if k not in ("VCMI_EXTERNAL_AI_PLAYERS", "VCMI_MAX_DAYS", "VCMI_RESULTS_FILE", "VCMI_GAME_SEED")
    }
    started = time.time()
    with open(run_dir / "stdout.txt", "wb") as out:
        proc = subprocess.Popen(command, cwd=VCMI_BIN, env=env, stdout=out, stderr=subprocess.STDOUT)
        try:
            proc.wait(timeout=args.max_seconds)
            returncode = proc.returncode
            process = f"exited({returncode})"
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
            returncode = -1
            process = "timeout"

    record = {
        **job,
        "setup": str(job["setup"]),
        "returncode": returncode,
        "process": process,
        "wall_seconds": round(time.time() - started, 1),
        "run_dir": str(run_dir),
    }
    if returncode != 0 or not results_file.exists():
        record["error"] = "non-zero exit" if returncode != 0 else "no results file"
        return record

    results = json.loads(results_file.read_text())
    battle = results.get("battle")
    if not battle:
        record["error"] = "no battle block in results"
        return record

    record["battle"] = battle
    budget = results.get("ai_budget") or {}
    record["players"] = {}
    for p in results.get("players", []):
        ai = p.get("ai") or {}
        spend = (budget.get("players") or {}).get(p["color"], {})
        record["players"][p["color"]] = {
            "opponent": p.get("opponent") or "",
            "controller": p.get("controller") or "",
            "outcome": p.get("outcome"),
            "cost_usd": spend.get("cost_usd", 0.0),
            "calls": spend.get("calls", 0),
            "input_tokens": spend.get("input_tokens", 0),
            "output_tokens": spend.get("output_tokens", 0),
            "battle_decisions": ai.get("battle_decisions", 0),
            "battle_fallbacks": ai.get("battle_fallbacks", 0),
            "failed_calls": ai.get("failed_calls", 0),
        }
    return record


def jobs_for(args) -> list[dict]:
    jobs = []
    for setup_str in args.setups:
        setup_path = resolve_setup(setup_str)
        setup_name = setup_path.stem
        for seed in args.seeds:
            sides = ["red", "blue"] if args.both_sides else ["red"]
            for model_colour in sides:
                other_colour = "blue" if model_colour == "red" else "red"
                side_label = "att" if model_colour == "red" else "def"
                jobs.append({
                    "key": f"{setup_name}-s{seed}-{side_label}",
                    "setup_name": setup_name,
                    "setup": setup_path,
                    "seed": seed,
                    "model_colour": model_colour,
                    "model_side": "attacker" if model_colour == "red" else "defender",
                    "opponents": {
                        model_colour: args.model,
                        other_colour: args.versus,
                    },
                })
    return jobs


def summarise_group(records: list[dict]) -> dict:
    rows = []
    for g in records:
        if "battle" not in g:
            continue
        battle = g["battle"]
        my_side = g["model_side"]
        other_side = "defender" if my_side == "attacker" else "attacker"
        me = g["players"].get(g["model_colour"], {})
        my_loss = battle[my_side].get("loss_ratio", 0.0)
        their_loss = battle[other_side].get("loss_ratio", 0.0)
        if battle["winner"] == "draw":
            outcome = "draw"
        elif battle["winner"] == my_side:
            outcome = "won"
        else:
            outcome = "lost"
        rows.append({
            "key": g["key"],
            "setup_name": g["setup_name"],
            "seed": g["seed"],
            "side": my_side,
            "outcome": outcome,
            "rounds": battle.get("rounds", 0),
            "my_loss_ratio": round(my_loss, 3),
            "enemy_loss_ratio": round(their_loss, 3),
            "cost_usd": me.get("cost_usd", 0.0),
            "calls": me.get("calls", 0),
            "battle_fallbacks": me.get("battle_fallbacks", 0),
            "failed_calls": me.get("failed_calls", 0),
        })
    wins = sum(r["outcome"] == "won" for r in rows)
    losses = sum(r["outcome"] == "lost" for r in rows)
    draws = len(rows) - wins - losses
    return {
        "battles": len(rows),
        "failed_battles": len(records) - len(rows),
        "wins": wins,
        "losses": losses,
        "draws": draws,
        "win_rate": round(wins / len(rows), 3) if rows else None,
        "mean_loss_ratio": mean([r["my_loss_ratio"] for r in rows]),
        "mean_enemy_loss_ratio": mean([r["enemy_loss_ratio"] for r in rows]),
        "mean_rounds": mean([r["rounds"] for r in rows]),
        "mean_cost_usd": mean([r["cost_usd"] for r in rows]),
        "mean_calls": mean([r["calls"] for r in rows]),
        "mean_fallbacks": mean([r["battle_fallbacks"] for r in rows]),
        "per_battle": rows,
    }


def summarise(records: list[dict], model: str, versus: str) -> dict:
    overall = summarise_group(records)
    by_setup = {}
    setup_names = list(dict.fromkeys(r["setup_name"] for r in records))
    for name in setup_names:
        by_setup[name] = summarise_group([r for r in records if r["setup_name"] == name])
    return {
        "model": model,
        "versus": versus,
        **overall,
        "by_setup": by_setup,
    }


def markdown(summary: dict) -> str:
    s = summary
    lines = [
        f"**{s['model']}** vs **{s['versus']}**: {s['battles']} battles ({s['failed_battles']} failed)",
        "",
        "| Metric | Value |",
        "|---|---|",
        f"| Wins / losses / draws | {s['wins']} / {s['losses']} / {s['draws']} (win rate {s['win_rate']}) |",
        f"| Mean AI value lost ratio (ours / enemy) | {s['mean_loss_ratio']} / {s['mean_enemy_loss_ratio']} |",
        f"| Mean rounds | {s['mean_rounds']} |",
        f"| Mean cost per battle (USD) | {s['mean_cost_usd']} |",
        f"| Mean calls / fallbacks per battle | {s['mean_calls']} / {s['mean_fallbacks']} |",
        "",
        "| Setup | Battles | Wins | Win rate | Loss ratio (ours / enemy) | Rounds | Cost | Calls |",
        "|---|---|---|---|---|---|---|---|",
    ]
    for name, st in s["by_setup"].items():
        cost_str = f"{st['mean_cost_usd']:.4f}" if st["mean_cost_usd"] is not None else "-"
        lines.append(
            f"| {name} | {st['battles']} | {st['wins']} | {st['win_rate']} | "
            f"{st['mean_loss_ratio']} / {st['mean_enemy_loss_ratio']} | {st['mean_rounds']} | "
            f"{cost_str} | {st['mean_calls']} |"
        )
    lines += [
        "",
        "| Battle | Side | Outcome | Rounds | Loss ratio | Cost | Calls | Fallbacks |",
        "|---|---|---|---|---|---|---|---|",
    ]
    for r in s["per_battle"]:
        lines.append(
            f"| {r['key']} | {r['side']} | {r['outcome']} | {r['rounds']} | "
            f"{r['my_loss_ratio']} / {r['enemy_loss_ratio']} | {r['cost_usd']:.4f} | {r['calls']} | {r['battle_fallbacks']} |"
        )
    return "\n".join(lines) + "\n"


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--model", required=True, help="opponent id under test, e.g. litellm:mock/chat-large")
    p.add_argument("--versus", default="builtin:BattleAI", help="other side's opponent id")
    p.add_argument("--setups", nargs="+", default=DEFAULT_SETUPS, help="battle setup JSON files")
    p.add_argument("--seeds", default="1,2,3,4", help="comma-separated battle seeds")
    p.add_argument("--both-sides", action="store_true", help="play both attacker (red) and defender (blue)")
    p.add_argument("--max-seconds", type=float, default=180)
    p.add_argument("--parallel", type=int, default=4)
    p.add_argument("--name", default=time.strftime("battle-eval-%Y%m%d-%H%M%S"))
    p.add_argument("--vcmi-arg", action="append", default=[])
    args = p.parse_args()
    args.seeds = [int(s) for s in args.seeds.split(",") if s]

    jobs = jobs_for(args)
    with ThreadPoolExecutor(args.parallel) as pool:
        records = list(pool.map(lambda job: play_battle(job, args), jobs))

    summary = summarise(records, args.model, args.versus)
    out = RUNS / args.name
    out.mkdir(parents=True, exist_ok=True)
    (out / "battle_eval.json").write_text(json.dumps({"summary": summary, "battles": records}, indent=1))
    (out / "battle_eval.md").write_text(markdown(summary))
    print(markdown(summary))
    print(f"details: {out / 'battle_eval.json'}")
    return 0 if summary["failed_battles"] == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
