"""Regression batch for the AI work: run it before each pull request and compare with the branch below.

  python3 tests/regression_batch.py [--name NAME] [--base-port 7800]

Runs, from AI/python:
  - 8 parallel Python-bot games on s2p_seed1 (80 days, 300 s each): 0 failed actions,
    0 failed battle actions and 0 server-rejected battle actions expected;
  - 4 all-Nullkiller2 games (--external "");
  - the teleport and boat probe on l4p_seed2 (40 days) and w2p_islands (90 days);
  - the random-options bot on s2p_seed1 (0 rejected options expected);
  - the exchange and garrison probe on l4p_seed2 (30 days, 0 failed actions expected).
Prints one line per game and writes everything to <runs>/<name>/batch.json.
"""
from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
PYTHON_DIR = HERE.parent
sys.path.insert(0, str(PYTHON_DIR))
from run_match import RUNS  # noqa: E402


def run(command: list[str], timeout: float) -> tuple[int, str]:
    try:
        done = subprocess.run(command, cwd=PYTHON_DIR, capture_output=True, text=True, timeout=timeout)
        return done.returncode, done.stdout + done.stderr
    except subprocess.TimeoutExpired as e:
        return -1, (e.stdout or "") if isinstance(e.stdout, str) else ""


def count(value) -> int:
    return len(value) if isinstance(value, (list, dict)) else int(value or 0)


def match(name: str, port: int, external: str, days: int, seconds: int) -> dict:
    code, out = run([sys.executable, "run_match.py", "--map", "Maps/bench/s2p_seed1", "--external", external,
                     "--port", str(port), "--max-days", str(days), "--max-seconds", str(seconds),
                     "--run-name", name], seconds + 60)
    summary_file = RUNS / name / "summary.json"
    if not summary_file.exists():
        return {"name": name, "ok": False, "error": f"no summary (exit {code})"}
    s = json.loads(summary_file.read_text())
    res = s.get("results") or {}
    row = {"name": name, "process": s["process"], "end_reason": s["end_reason"], "day": res.get("day"),
           "failed_actions": count(s["failed_actions"]),
           "failed_battle_actions": count(s["failed_battle_actions"]),
           "server_rejected_battle_actions": count(s["server_rejected_battle_actions"]),
           "bot_errors": count(s["bot_errors"])}
    winners = [p["color"] for p in (res.get("players") or []) if p.get("outcome") == "won"]
    row["winner"] = ",".join(winners) or "-"
    row["ok"] = s["process"].startswith("exited(0)") and not any(
        row[k] for k in ("failed_actions", "failed_battle_actions", "server_rejected_battle_actions"))
    return row


def script(name: str, path: str, mapname: str, port: int, days: int) -> dict:
    code, out = run([sys.executable, path, mapname, str(port), str(days), name], 960)
    row = {"name": name, "exit": code, "output": out.strip().splitlines()[-12:]}
    failed = re.search(r"failed actions (\[.*?\]|\d+)", out)
    rejected = re.search(r"rejected options (\d+)", out)
    row["failed_actions"] = failed.group(1) if failed else "?"
    if rejected:
        row["rejected_options"] = int(rejected.group(1))
    first = out.strip().splitlines()[0] if out.strip() else ""
    row["summary"] = first
    clean = int(rejected.group(1)) == 0 if rejected else row["failed_actions"] in ("[]", "0")
    row["ok"] = code == 0 and " exit 0 " in first + " " and clean
    return row


def battle_batch_check(name: str, model: str) -> dict:
    with tempfile.NamedTemporaryFile(delete=False) as pf, tempfile.NamedTemporaryFile(delete=False) as ef:
        port_file, empty_env = Path(pf.name), Path(ef.name)
    mock = subprocess.Popen(
        [sys.executable, str(HERE / "mock_router.py"), "--port", "0", "--port-file", str(port_file), "--key", "test-key"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
    )
    try:
        router_url = ""
        for _ in range(50):
            if port_file.exists() and port_file.stat().st_size > 0:
                router_url = port_file.read_text().strip()
                break
            time.sleep(0.1)
        if not router_url:
            return {"name": name, "ok": False, "error": "mock router did not start"}
        code, out = run([
            sys.executable, "battle_batch.py",
            "--model", model, "--versus", "builtin:BattleAI",
            "--seeds", "1,2", "--both-sides", "--parallel", "4",
            "--name", name,
            f"--vcmi-arg=--ai-env-file={empty_env}",
            f"--vcmi-arg=--ai-router-url={router_url}",
            "--vcmi-arg=--ai-router-key=test-key",
        ], 300)
        summary_file = RUNS / name / "battle_eval.json"
        if not summary_file.exists():
            return {"name": name, "ok": False, "error": f"no battle_eval.json (exit {code})"}
        summary = json.loads(summary_file.read_text()).get("summary", {})
        return {
            "name": name,
            "model": model,
            "battles": summary.get("battles", 0),
            "failed_battles": summary.get("failed_battles", -1),
            "mean_calls": summary.get("mean_calls"),
            "mean_fallbacks": summary.get("mean_fallbacks"),
            "ok": code == 0 and summary.get("failed_battles") == 0 and summary.get("battles", 0) > 0,
        }
    finally:
        mock.terminate()
        mock.wait(timeout=5)
        port_file.unlink(missing_ok=True)
        empty_env.unlink(missing_ok=True)


def main() -> int:
    p = argparse.ArgumentParser()
    p.add_argument("--name", default=time.strftime("regression-%Y%m%d-%H%M%S"))
    p.add_argument("--base-port", type=int, default=7800)
    args = p.parse_args()
    out_dir = RUNS / args.name
    out_dir.mkdir(parents=True, exist_ok=True)
    base = args.base_port
    rows: list[dict] = []

    with ThreadPoolExecutor(8) as pool:
        rows += list(pool.map(lambda i: match(f"{args.name}/bot{i}", base + i, "red", 80, 300), range(8)))
    with ThreadPoolExecutor(8) as pool:
        jobs = [pool.submit(match, f"{args.name}/nk2_{i}", base + 10 + i, "", 80, 300) for i in range(4)]
        jobs.append(pool.submit(script, f"{args.name}/probe_l4p", "tests/probe_teleports_boats.py", "Maps/bench/l4p_seed2", base + 20, 40))
        jobs.append(pool.submit(script, f"{args.name}/probe_islands", "tests/probe_teleports_boats.py", "Maps/bench/w2p_islands", base + 21, 90))
        jobs.append(pool.submit(script, f"{args.name}/random_options", "tests/random_options_bot.py", "Maps/bench/s2p_seed1", base + 22, 60))
        jobs.append(pool.submit(script, f"{args.name}/probe_exchange", "tests/probe_exchange_garrison.py", "Maps/bench/l4p_seed2", base + 23, 30))
        jobs.append(pool.submit(battle_batch_check, f"{args.name}/battle_chat", "litellm:mock/chat-large"))
        jobs.append(pool.submit(battle_batch_check, f"{args.name}/battle_decision", "litellm-decisions:mock/decision-model"))
        rows += [job.result() for job in jobs]

    for row in rows:
        shown = {k: v for k, v in row.items() if k not in ("output",)}
        print(("OK   " if row.get("ok") else "FAIL ") + json.dumps(shown))
    (out_dir / "batch.json").write_text(json.dumps(rows, indent=1))
    failed = [r for r in rows if not r.get("ok")]
    print(f"{len(rows) - len(failed)}/{len(rows)} ok; details in {out_dir / 'batch.json'}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
