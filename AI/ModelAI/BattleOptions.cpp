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
	int64_t myHealth = 0;
	int64_t enemyHealth = 0;
	for(const auto & unit : battle["units"].Vector())
	{
		units[unit["id"].Integer()] = &unit;
		if(unit["id"].Integer() == battle["active"].Integer())
			active = &unit;
		if(unit["mine"].Bool())
			myHealth += unit["total_health"].Integer();
		else
		{
			enemyHealth += unit["total_health"].Integer();
			if(!unit["turret"].Bool())
				enemies.push_back(&unit);
		}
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

	std::vector<BattleChoice> attacks;
	std::vector<BattleChoice> others;

	for(const auto & target : battle["ranged"].Vector())
	{
		BattleChoice choice;
		choice.id = "shoot:" + std::to_string(target.Integer());
		choice.description = "shoot " + label(target.Integer());
		choice.reply["type"].String() = "shoot";
		choice.reply["target"].Integer() = target.Integer();
		attacks.push_back(choice);
	}

	// Melee: per target, the unit's own hex if it can attack from there, else the closest hexes
	std::map<int64_t, std::vector<int>> meleeFrom;
	for(const auto & entry : battle["melee"].Vector())
		meleeFrom[entry["target"].Integer()].push_back(static_cast<int>(entry["from"].Integer()));
	for(auto & [target, hexes] : meleeFrom)
	{
		std::sort(hexes.begin(), hexes.end(), [&](int a, int b)
		{
			if((a == myPos) != (b == myPos))
				return a == myPos;
			return distance(myPos, a) < distance(myPos, b);
		});
		const size_t keep = hexes.front() == myPos ? 1 : 2;
		for(size_t i = 0; i < hexes.size() && i < keep; ++i)
		{
			BattleChoice choice;
			choice.id = "melee:" + std::to_string(target) + ":" + std::to_string(hexes[i]);
			choice.description = "attack " + label(target) + (hexes[i] == myPos ? " without moving" : " from hex " + std::to_string(hexes[i]));
			choice.reply["type"].String() = "melee";
			choice.reply["target"].Integer() = target;
			choice.reply["from"].Integer() = hexes[i];
			attacks.push_back(choice);
		}
	}

	// Spells: up to three targets each, enemies first
	for(const auto & spell : battle["spells"].Vector())
	{
		std::vector<const JsonNode *> targets;
		for(const auto & target : spell["targets"].Vector())
			targets.push_back(&target);
		std::stable_sort(targets.begin(), targets.end(), [&](const JsonNode * a, const JsonNode * b)
		{
			auto mine = [&](const JsonNode * t){ auto it = units.find((*t)["unit"].Integer()); return it != units.end() && (*it->second)["mine"].Bool(); };
			return !mine(a) && mine(b);
		});
		for(size_t i = 0; i < targets.size() && i < 3; ++i)
		{
			BattleChoice choice;
			const int64_t hex = (*targets[i])["hex"].Integer();
			choice.id = "cast:" + std::to_string(spell["id"].Integer()) + ":" + std::to_string(hex);
			choice.description = "hero casts " + shortKey(spell["name"].String()) + " (" + std::to_string(spell["cost"].Integer()) + " mana) on " + label((*targets[i])["unit"].Integer());
			choice.reply["type"].String() = "cast";
			choice.reply["spell"].Integer() = spell["id"].Integer();
			choice.reply["target_hex"].Integer() = hex;
			others.push_back(choice);
		}
	}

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
	if(battle["can_retreat"].Bool() && myHealth * 4 < enemyHealth)
	{
		BattleChoice choice;
		choice.id = "retreat";
		choice.description = "retreat (the hero flees and loses this army)";
		choice.reply["type"].String() = "retreat";
		others.push_back(choice);
	}

	// Moves: the hexes closest to the enemy, plus a few that keep the most distance (for shooters)
	std::vector<int> moves;
	for(const auto & hex : battle["moves"].Vector())
		moves.push_back(static_cast<int>(hex.Integer()));
	std::sort(moves.begin(), moves.end(), [&](int a, int b){ return nearestEnemy(a) < nearestEnemy(b) || (nearestEnemy(a) == nearestEnemy(b) && a < b); });
	std::vector<int> movesKept;
	const size_t movesWanted = 6;
	for(size_t i = 0; i < moves.size() && movesKept.size() < movesWanted - 2; ++i)
		movesKept.push_back(moves[i]);
	for(auto it = moves.rbegin(); it != moves.rend() && movesKept.size() < movesWanted; ++it)
		if(!vstd::contains(movesKept, *it))
			movesKept.push_back(*it);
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

	// Attacks first; then the rest while there is room, keeping at least defend
	std::vector<BattleChoice> result;
	const size_t room = std::max<size_t>(maxChoices, 2);
	for(auto & choice : attacks)
		if(result.size() + 1 < room)
			result.push_back(std::move(choice));
	for(auto & choice : others)
		if(result.size() < room)
			result.push_back(std::move(choice));
	for(auto & choice : moveChoices)
		if(result.size() < room)
			result.push_back(std::move(choice));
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

std::string describeActiveUnit(const JsonNode & battle)
{
	for(const auto & unit : battle["units"].Vector())
		if(unit["id"].Integer() == battle["active"].Integer())
			return "#" + std::to_string(unit["id"].Integer()) + " " + unitName(unit) + " at hex " + std::to_string(unit["pos"].Integer());
	return "unit #" + std::to_string(battle["active"].Integer());
}
