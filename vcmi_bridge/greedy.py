"""A deliberately simple scripted bot, to prove the bridge works end to end.

Each state it picks the first thing worth doing: build, recruit, hire a hero,
walk a hero to the nearest worthwhile object, otherwise end the turn.
"""
from __future__ import annotations

from typing import Any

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


class GreedyBot:
    def __init__(self) -> None:
        self.day = -1
        self.tried: set[str] = set()      # actions already attempted this turn
        self.done_objects: set[int] = set()  # one-time objects we already took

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

        if state["towns"] and len(state["heroes"]) < 3 and res.get("gold", 0) >= 4000:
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
