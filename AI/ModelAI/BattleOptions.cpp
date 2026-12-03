/*
 * BattleOptions.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "BattleOptions.h"

#include "../../lib/battle/BattleHex.h"

namespace
{
std::string shortKey(const std::string & key)
{
	auto pos = key.rfind(':');
	return pos == std::string::npos ? key : key.substr(pos + 1);
}

std::string unitName(const JsonNode & unit)
{
	return shortKey(unit["creature"].String()) + " x" + std::to_string(unit["count"].Integer());
}

int distance(int a, int b)
{
	return BattleHex::getDistance(BattleHex(static_cast<si16>(a)), BattleHex(static_cast<si16>(b)));
}
}

std::vector<BattleChoice> pruneBattleOptions(const JsonNode & battle, size_t maxChoices)
{
	std::map<int64_t, const JsonNode *> units;
	const JsonNode * active = nullptr;
	std::vector<const JsonNode *> enemies;
	for(const auto & unit : battle["units"].Vector())
	{
		units[unit["id"].Integer()] = &unit;
		if(unit["id"].Integer() == battle["active"].Integer())
			active = &unit;
		if(!unit["mine"].Bool() && !unit["turret"].Bool())
			enemies.push_back(&unit);
	}
	const int myPos = active ? static_cast<int>((*active)["pos"].Integer()) : -1;
	auto label = [&](int64_t unitID)
	{
		auto it = units.find(unitID);
		return it == units.end() ? "unit " + std::to_string(unitID) : unitName(*it->second) + " (#" + std::to_string(unitID) + ")";
	};
	auto nearestEnemy = [&](int hex)
	{
		int best = 1000;
		for(const auto * enemy : enemies)
			best = std::min(best, distance(hex, static_cast<int>((*enemy)["pos"].Integer())));
		return best;
	};

	std::vector<BattleChoice> shots;
	for(const auto & target : battle["ranged"].Vector())
	{
		BattleChoice choice;
		choice.id = "shoot:" + std::to_string(target.Integer());
		choice.description = "shoot " + label(target.Integer());
		choice.reply["type"].String() = "shoot";
		choice.reply["target"].Integer() = target.Integer();
		shots.push_back(choice);
	}

	// Melee: per target, the unit's own hex if it can attack from there, and the two nearest other hexes
	std::vector<BattleChoice> melee;
	std::map<int64_t, std::vector<int>> meleeFrom;
	for(const auto & entry : battle["melee"].Vector())
		meleeFrom[entry["target"].Integer()].push_back(static_cast<int>(entry["from"].Integer()));
	for(auto & [target, hexes] : meleeFrom)
	{
		std::sort(hexes.begin(), hexes.end(), [&](int a, int b)
		{
			if((a == myPos) != (b == myPos))
				return a == myPos;
			return distance(myPos, a) < distance(myPos, b) || (distance(myPos, a) == distance(myPos, b) && a < b);
		});
		const size_t keep = hexes.front() == myPos ? 3 : 2;
		for(size_t i = 0; i < hexes.size() && i < keep; ++i)
		{
			BattleChoice choice;
			choice.id = "melee:" + std::to_string(target) + ":" + std::to_string(hexes[i]);
			choice.description = "attack " + label(target) + (hexes[i] == myPos ? " without moving" : " from hex " + std::to_string(hexes[i]));
			choice.reply["type"].String() = "melee";
			choice.reply["target"].Integer() = target;
			choice.reply["from"].Integer() = hexes[i];
			melee.push_back(choice);
		}
	}

	// Spells: up to four targets each, alternating enemy and own units
	std::vector<BattleChoice> spells;
	for(const auto & spell : battle["spells"].Vector())
	{
		std::vector<const JsonNode *> enemyTargets;
		std::vector<const JsonNode *> ownTargets;
		for(const auto & target : spell["targets"].Vector())
		{
			auto it = units.find(target["unit"].Integer());
			(it != units.end() && (*it->second)["mine"].Bool() ? ownTargets : enemyTargets).push_back(&target);
		}
		std::vector<const JsonNode *> targets;
		for(size_t i = 0; targets.size() < 4 && (i < enemyTargets.size() || i < ownTargets.size()); ++i)
		{
			if(i < enemyTargets.size())
				targets.push_back(enemyTargets[i]);
			if(i < ownTargets.size() && targets.size() < 4)
				targets.push_back(ownTargets[i]);
		}
		for(const auto * target : targets)
		{
			BattleChoice choice;
			const int64_t hex = (*target)["hex"].Integer();
			choice.id = "cast:" + std::to_string(spell["id"].Integer()) + ":" + std::to_string(hex);
			choice.description = "hero casts " + shortKey(spell["name"].String()) + " (" + std::to_string(spell["cost"].Integer()) + " mana) on " + label((*target)["unit"].Integer());
			choice.reply["type"].String() = "cast";
			choice.reply["spell"].Integer() = spell["id"].Integer();
			choice.reply["target_hex"].Integer() = hex;
			spells.push_back(choice);
		}
	}

	std::vector<BattleChoice> others;
	if(battle["can_wait"].Bool())
	{
		BattleChoice choice;
		choice.id = "wait";
		choice.description = "wait (act later this round)";
		choice.reply["type"].String() = "wait";
		others.push_back(choice);
	}
	{
		BattleChoice choice;
		choice.id = "defend";
		choice.description = "defend (stay, +defense this round)";
		choice.reply["type"].String() = "defend";
		others.push_back(choice);
	}
	if(battle["can_retreat"].Bool())
	{
		BattleChoice choice;
		choice.id = "retreat";
		choice.description = "retreat (the hero flees and loses this army)";
		choice.reply["type"].String() = "retreat";
		others.push_back(choice);
	}

	// Moves: six hexes spread evenly from the nearest to the furthest from the enemy
	std::vector<int> moves;
	for(const auto & hex : battle["moves"].Vector())
		moves.push_back(static_cast<int>(hex.Integer()));
	std::sort(moves.begin(), moves.end(), [&](int a, int b){ return nearestEnemy(a) < nearestEnemy(b) || (nearestEnemy(a) == nearestEnemy(b) && a < b); });
	const size_t movesWanted = 6;
	std::vector<int> movesKept;
	if(moves.size() <= movesWanted)
		movesKept = moves;
	else
		for(size_t i = 0; i < movesWanted; ++i)
			movesKept.push_back(moves[i * (moves.size() - 1) / (movesWanted - 1)]);
	std::vector<BattleChoice> moveChoices;
	for(int hex : movesKept)
	{
		BattleChoice choice;
		choice.id = "move:" + std::to_string(hex);
		choice.description = "move to hex " + std::to_string(hex) + " (" + std::to_string(nearestEnemy(hex)) + " hexes from the nearest enemy)";
		choice.reply["type"].String() = "move";
		choice.reply["hex"].Integer() = hex;
		moveChoices.push_back(choice);
	}

	// When they do not fit, the kinds take turns; the result is listed kind by kind
	const std::array<std::vector<BattleChoice> *, 5> kinds = {&shots, &melee, &spells, &others, &moveChoices};
	std::array<size_t, 5> taken = {0, 0, 0, 0, 0};
	const size_t room = std::max<size_t>(maxChoices, 1);
	size_t total = 0;
	for(bool any = true; any && total < room;)
	{
		any = false;
		for(size_t k = 0; k < kinds.size() && total < room; ++k)
		{
			if(taken[k] < kinds[k]->size())
			{
				++taken[k];
				++total;
				any = true;
			}
		}
	}
	std::vector<BattleChoice> result;
	for(size_t k = 0; k < kinds.size(); ++k)
		for(size_t i = 0; i < taken[k]; ++i)
			result.push_back(std::move((*kinds[k])[i]));
	return result;
}

std::string describeBattleUnits(const JsonNode & battle)
{
	std::string text;
	for(const auto & unit : battle["units"].Vector())
	{
		text += (unit["mine"].Bool() ? "mine  #" : "enemy #") + std::to_string(unit["id"].Integer()) + " " + unitName(unit)
			+ ", health " + std::to_string(unit["total_health"].Integer())
			+ ", hex " + std::to_string(unit["pos"].Integer())
			+ ", " + std::to_string(unit["attack"].Integer()) + "/" + std::to_string(unit["defense"].Integer())
			+ ", damage " + std::to_string(unit["min_damage"].Integer()) + "-" + std::to_string(unit["max_damage"].Integer())
			+ ", speed " + std::to_string(unit["speed"].Integer())
			+ (unit["shooter"].Bool() ? ", shooter" : "") + (unit["waited"].Bool() ? ", waited" : "") + "\n";
	}
	return text;
}

std::string describeBattleAbilities(const JsonNode & battle)
{
	std::string text;
	for(const auto & [creature, abilities] : battle["abilities"].Struct())
	{
		if(abilities.Vector().empty())
			continue;
		text += shortKey(creature) + ":\n";
		for(const auto & ability : abilities.Vector())
			text += "- " + ability.String() + "\n";
	}
	return text.empty() ? "none\n" : text;
}

std::string describeActiveUnit(const JsonNode & battle)
{
	for(const auto & unit : battle["units"].Vector())
		if(unit["id"].Integer() == battle["active"].Integer())
			return "#" + std::to_string(unit["id"].Integer()) + " " + unitName(unit) + " at hex " + std::to_string(unit["pos"].Integer());
	return "unit #" + std::to_string(battle["active"].Integer());
}
