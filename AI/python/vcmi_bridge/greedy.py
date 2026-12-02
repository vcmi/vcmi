"""A deliberately simple scripted bot, to prove the bridge works end to end.

Each state it picks the first thing worth doing: build, recruit, hire a hero,
walk a hero to the nearest worthwhile object, otherwise end the turn.
"""
from __future__ import annotations

from typing import Any

from .controller import BaseBot

# Object types worth walking to (VCMI object type names)
WANTED_ONCE = {"resource", "treasureChest", "artifact", "campfire", "scholar",
               "seaChest", "flotsam", "shipwreckSurvivor", "pandoraBox"}
WANTED_TO_FLAG = {"mine", "creatureGeneratorCommon", "creatureGenerator1", "creatureGenerator4",
                  "town", "lighthouse", "shipyard"}
WANTED_WEEKLY = {"windmill", "waterWheel", "mysticalGarden"}
ENEMY_TARGETS = {"hero"}

BUILD_PRIORITY = ["townHall", "fort", "dwellingLvl1", "dwellingLvl2", "dwellingLvl3",
                  "cityHall", "citadel", "dwellingLvl4", "marketplace", "mageGuild1",
                  "dwellingLvl5", "tavern", "castle", "dwellingLvl6", "capitol", "dwellingLvl7"]


def _affordable(cost: dict[str, int], have: dict[str, int]) -> bool:
    return all(have.get(res, 0) >= amount for res, amount in cost.items())


BATTLE_WIDTH = 17

SKILL_PRIORITY = ["offence", "armorer", "logistics", "archery", "leadership", "wisdom",
                  "earthMagic", "airMagic", "tactics", "pathfinding", "luck", "resistance"]
DAMAGE_SPELLS = ["implosion", "chainLightning", "lightningBolt", "iceBolt", "fireball",
                 "frostRing", "inferno", "meteorShower", "magicArrow"]


def hex_distance(a: int, b: int) -> int:
    """VCMI's BattleHex::getDistance."""
    y1, y2 = a // BATTLE_WIDTH, b // BATTLE_WIDTH
    x1, x2 = a % BATTLE_WIDTH + y1 // 2, b % BATTLE_WIDTH + y2 // 2
    dx, dy = x2 - x1, y2 - y1
    if (dx >= 0 and dy >= 0) or (dx < 0 and dy < 0):
        return max(abs(dx), abs(dy))
    return abs(dx) + abs(dy)


def _name(key: str) -> str:
    return key.split(":")[-1]


class GreedyBot(BaseBot):
    """Controls the adventure map, battles and dialogs with simple rules."""

    def __init__(self, battles: bool = True, dialogs: bool = True) -> None:
        self.external_battles = battles
        self.external_dialogs = dialogs
        self.day = -1
        self.tried: set[str] = set()      # actions already attempted this turn
        self.done_objects: set[int] = set()  # one-time objects we already took

    def config(self) -> dict[str, Any]:
        return {"type": "config",
                "battles": "external" if self.external_battles else "auto",
                "dialogs": "external" if self.external_dialogs else "auto"}

    # --- dialogs ---------------------------------------------------------

    def answer(self, q: dict[str, Any]) -> dict[str, Any]:
        choices = q["choices"]
        values = [c["value"] for c in choices]
        kind = q["kind"]
        if kind == "level_up":
            for wanted in SKILL_PRIORITY:
                for c in choices:
                    if _name(c["label"]) == wanted:
                        return {"value": c["value"]}
        elif kind == "choose":
            # treasure-style choices: experience beats gold
            for c in choices:
                if c["label"].startswith("experience"):
                    return {"value": c["value"]}
        elif kind == "yes_no":
            return {"value": 1}
        elif kind == "recruit":
            orders = [{"creature": o["creature_id"], "amount": o["available"]}
                      for o in sorted(q["offers"], key=lambda o: -o["cost"].get("gold", 0))
                      if o["available"] > 0]
            return {"value": 0, "recruit": orders}
        return {"value": q["default"] if q["default"] in values else values[0]}

    # --- battles ---------------------------------------------------------

    def battle(self, b: dict[str, Any]) -> dict[str, Any]:
        units = {u["id"]: u for u in b["units"]}
        me = units[b["active"]]
        enemies = [u for u in b["units"] if not u["mine"] and not u["turret"]]
        if not enemies:
            return {"type": "defend"}

        def threat(u):
            return u["count"] * (u["min_damage"] + u["max_damage"])

        # Hero spell first: strongest damage spell on the most threatening enemy it can hit
        spells = {_name(s["name"]): s for s in b["spells"]}
        for wanted in DAMAGE_SPELLS:
            spell = spells.get(wanted)
            if not spell:
                continue
            targets = [t for t in spell["targets"] if t["unit"] in units and not units[t["unit"]]["mine"]]
            if targets:
                best = max(targets, key=lambda t: threat(units[t["unit"]]))
                return {"type": "cast", "spell": spell["id"], "target_hex": best["hex"]}

        if b["ranged"]:
            target = max(b["ranged"], key=lambda uid: threat(units[uid]))
            return {"type": "shoot", "target": target}

        if b["melee"]:
            best = max(b["melee"], key=lambda m: (threat(units[m["target"]]), m["from"] == me["pos"]))
            return {"type": "melee", "target": best["target"], "from": best["from"]}

        if me["shooter"]:
            return {"type": "defend"}

        if b["moves"]:
            def closeness(hex_):
                return min(hex_distance(hex_, e["pos"]) for e in enemies)
            return {"type": "move", "hex": min(b["moves"], key=closeness)}

        return {"type": "defend"}

    # --- adventure map ---------------------------------------------------

    def act(self, state: dict[str, Any]) -> dict[str, Any]:
        if state["day"] != self.day:
            self.day = state["day"]
            self.tried.clear()

        me = state["player"]
        res = state["resources"]

        for town in state["towns"]:
            if not town["built_today"]:
                options = {b["name"].split(":")[-1]: b for b in town["can_build"] if _affordable(b["cost"], res)}
                for name in BUILD_PRIORITY:
                    if name in options:
                        a = self._once({"type": "build", "town": town["id"], "building": options[name]["id"]})
                        if a:
                            return a

            for offer in sorted(town["recruit"], key=lambda o: -o["level"]):
                if offer["available"] > 0 and _affordable(offer["cost"], res):
                    a = self._once({"type": "recruit", "town": town["id"],
                                    "creature": offer["creature_id"], "amount": offer["available"]})
                    if a:
                        return a

        if state["towns"] and len(state["heroes"]) < 3 and res.get("gold", 0) >= 4000 \
                and state["towns"][0]["visiting_hero"] == -1 \
                and any(_name(b) == "tavern" for b in state["towns"][0]["built"]):
            a = self._once({"type": "recruit_hero", "town": state["towns"][0]["id"]})
            if a:
                return a

        towns_by_id = {t["id"]: t for t in state["towns"]}
        for hero in state["heroes"]:
            town = towns_by_id.get(hero["in_town"])
            if town and town["garrison"]:
                a = self._once({"type": "transfer_army", "town": town["id"], "hero": hero["id"]})
                if a:
                    return a

        for hero in sorted(state["heroes"], key=lambda h: -h["movement"]):
            if hero["movement"] <= 0:
                continue
            # Go home to collect troops waiting in the garrison
            garrison = sum(s["count"] for t in state["towns"] for s in t["garrison"])
            army = sum(s["count"] for s in hero["army"])
            if garrison >= max(10, army // 2):
                for town in state["towns"]:
                    reach = next((o["reach"].get(str(hero["id"])) for o in state["objects"]
                                  if o["id"] == town["id"]), None)
                    if reach and reach["turns"] == 0 and town["garrison"]:
                        a = self._once({"type": "move", "hero": hero["id"], "to": town["pos"]},
                                       key=f"home:{hero['id']}:{town['id']}")
                        if a:
                            return a
            target = self._pick_target(hero, state["objects"], me)
            if target is not None:
                a = self._once({"type": "move", "hero": hero["id"], "to": target["pos"],
                                "target": target["id"]}, key=f"move:{hero['id']}:{target['id']}")
                if a:
                    if target["type"] in WANTED_ONCE:
                        self.done_objects.add(target["id"])
                    return a
            for spot in hero.get("frontier", []):
                a = self._once({"type": "move", "hero": hero["id"], "to": spot["pos"]},
                               key=f"explore:{hero['id']}:{spot['pos']}")
                if a:
                    return a
            # Nothing left on this landmass: take a visible boat
            if not hero["in_boat"]:
                boats = [o for o in state["objects"] if o["type"] == "boat"
                         and str(hero["id"]) in o["reach"] and o["reach"][str(hero["id"])]["turns"] == 0]
                if boats:
                    boat = min(boats, key=lambda o: o["reach"][str(hero["id"])]["cost"])
                    a = self._once({"type": "move", "hero": hero["id"], "to": boat["pos"]},
                                   key=f"boat:{hero['id']}:{boat['id']}")
                    if a:
                        return a

        return {"type": "end_turn"}

    def _pick_target(self, hero, objects, me):
        best, best_cost = None, None
        hid = str(hero["id"])
        army = sum(s["count"] for s in hero["army"])
        for obj in objects:
            reach = obj["reach"].get(hid)
            if reach is None or reach["turns"] > 1:
                continue
            kind = obj["type"]
            if obj["id"] in self.done_objects:
                continue
            if kind in WANTED_ONCE or kind in WANTED_WEEKLY:
                pass
            elif kind in WANTED_TO_FLAG and obj["owner"] != me:
                pass
            elif kind in ENEMY_TARGETS and obj["owner"] not in (me, "neutral") and army > 60:
                pass
            elif kind == "monster" and army > 40:
                pass
            else:
                continue
            if best is None or reach["cost"] < best_cost:
                best, best_cost = obj, reach["cost"]
        return best

    def _once(self, action, key: str | None = None):
        key = key or repr(sorted((k, str(v)) for k, v in action.items()))
        if key in self.tried:
            return None
        self.tried.add(key)
        return action
