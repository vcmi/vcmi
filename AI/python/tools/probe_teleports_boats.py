# Usage: python3 tools/probe_teleports_boats.py Maps/bench/<map> <port> <max_days> <run_name>
"""Probe bot: actively uses teleports, shipyards and boats, and reports what happened."""
import json, os, subprocess, sys, threading, collections
sys.path.insert(0, os.path.expanduser("~/Documents/vcmi-work/vcmi-bridge"))
from vcmi_bridge.controller import Controller
from vcmi_bridge.greedy import GreedyBot

TELEPORTS = {"monolithTwoWay", "monolithOneWayEntrance", "subterraneanGate"}
events = []
counts = collections.Counter()


class ProbeBot(GreedyBot):
    def __init__(self):
        super().__init__()
        self.tried_teleports = set()
        self.return_trip = {}    # hero id -> tile to walk back to through the teleport
        self.returned = set()
        self.last_pos = {}
        self.pending = None

    def answer(self, q):
        counts["question:" + q["kind"]] += 1
        return super().answer(q)

    def act(self, s):
        lr = s.get("last_result")
        if self.pending and lr:
            kind, hid, before, extra = self.pending
            hero = next((h for h in s["heroes"] if h["id"] == hid), None)
            after = hero["pos"] if hero else None
            events.append((s["day"], kind, before, after, {k: lr.get(k) for k in ("ok", "steps", "arrived", "error")}, extra))
            if kind == "enter_teleport" and hero and after and before and \
                    abs(after[0] - before[0]) + abs(after[1] - before[1]) + abs(after[2] - before[2]) > 2:
                self.return_trip[hid] = extra["from"]
            if kind in ("build_boat", "embark") :
                counts[kind + (":ok" if lr.get("ok") else ":fail")] += 1
        self.pending = None
        for h in s["heroes"]:
            if h["in_boat"]:
                counts["state_in_boat"] += 1
                prev = self.last_pos.get(h["id"])
                if prev and prev != h["pos"]:
                    counts["sailed"] += 1
            self.last_pos[h["id"]] = h["pos"]

        # 1. walk back through a teleport we came out of (path planned through it)
        for h in s["heroes"]:
            back = self.return_trip.get(h["id"])
            if back and h["id"] not in self.returned and h["movement"] > 0:
                self.returned.add(h["id"])
                self.pending = ("planned_return", h["id"], h["pos"], {"to": back})
                return {"type": "move", "hero": h["id"], "to": back}

        # 2. step onto an unvisited teleport (exit picked in the dialog)
        for h in s["heroes"]:
            if h["movement"] <= 0:
                continue
            for o in s["objects"]:
                r = o["reach"].get(str(h["id"]))
                if o["type"] in TELEPORTS and o["id"] not in self.tried_teleports and r and r["turns"] == 0:
                    self.tried_teleports.add(o["id"])
                    # remember a tile next to the entrance to come back to
                    self.pending = ("enter_teleport", h["id"], h["pos"], {"from": h["pos"], "teleport": o["type"]})
                    return {"type": "move", "hero": h["id"], "to": o["pos"]}

        # 3. boats: build a shipyard, then a boat, then board it
        for t in s["towns"]:
            if not t["has_shipyard"] and not t["built_today"]:
                for b in t["can_build"]:
                    if b["name"].split(":")[-1] == "shipyard" and all(s["resources"].get(k, 0) >= v for k, v in b["cost"].items()):
                        a = self._once({"type": "build", "town": t["id"], "building": b["id"]})
                        if a:
                            counts["build_shipyard"] += 1
                            return a
            if t["has_shipyard"] and not any(o["type"] == "boat" for o in s["objects"]):
                a = self._once({"type": "build_boat", "object": t["id"]}, key=f"boat:{s['day']}:{t['id']}")
                if a:
                    self.pending = ("build_boat", None, None, {})
                    return a
        for h in s["heroes"]:
            if h["in_boat"] or h["movement"] <= 0:
                continue
            for o in s["objects"]:
                r = o["reach"].get(str(h["id"]))
                if o["type"] == "boat" and r and r["turns"] == 0:
                    a = self._once({"type": "move", "hero": h["id"], "to": o["pos"]}, key=f"embark:{h['id']}:{o['id']}")
                    if a:
                        self.pending = ("embark", h["id"], h["pos"], {"boat": o["pos"]})
                        return a
        return super().act(s)


mapname, port, days, run = sys.argv[1], int(sys.argv[2]), sys.argv[3], sys.argv[4]
c = Controller(ProbeBot(), port=port)
t = threading.Thread(target=c.serve, daemon=True); t.start()
rd = os.path.expanduser(f"~/Documents/vcmi-work/runs/{run}"); os.makedirs(rd, exist_ok=True)
env = dict(os.environ, VCMI_EXTERNAL_AI_PLAYERS="red", VCMI_EXTERNAL_AI_PORT=str(port), VCMI_MAX_DAYS=days,
           VCMI_RESULTS_FILE=os.path.join(rd, "results.json"))
p = subprocess.run(["./vcmiclient", "--headless", "--testmap", mapname, "--logLocation", rd],
                   cwd=os.path.expanduser("~/Documents/vcmi-work/vcmi/build/bin"), env=env,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=900)
t.join(5)
res = json.load(open(os.path.join(rd, "results.json"))) if os.path.exists(os.path.join(rd, "results.json")) else None
print(mapname, "exit", p.returncode, "end", res and res["end_reason"], "day", res and res["day"])
print("counts", dict(counts))
for e in events[:12]:
    print("  ", e)
print("failed actions", c.log.failed_actions, "failed battle", c.log.failed_battle_actions, "bot errors", c.log.errors)
