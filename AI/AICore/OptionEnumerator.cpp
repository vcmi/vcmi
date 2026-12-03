/*
 * OptionEnumerator.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "OptionEnumerator.h"

#include "AICoreJson.h"
#include "ActionExecutor.h"
#include "GameReference.h"

#include "../../lib/CCreatureHandler.h"
#include "../../lib/CStack.h"
#include "../../lib/GameLibrary.h"
#include "../../lib/IGameSettings.h"
#include "../../lib/battle/CPlayerBattleCallback.h"
#include "../../lib/battle/IBattleState.h"
#include "../../lib/battle/Destination.h"
#include "../../lib/battle/actions/BattleActionType.h"
#include "../../lib/callback/CCallback.h"
#include "../../lib/constants/NumericConstants.h"
#include "../../lib/entities/hero/CHero.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapObjects/CGTownInstance.h"
#include "../../lib/mapObjects/IObjectInterface.h"
#include "../../lib/spells/CSpellHandler.h"
#include "../../lib/spells/ISpellMechanics.h"
#include "../../lib/spells/Problem.h"

namespace AICore
{
namespace
{
/// Move targets listed per hero, taken in turn from each kind of object (nearest of each kind first)
constexpr size_t MAX_MOVE_TARGETS_PER_HERO = 30;
/// Objects further than this many days of travel are not listed as move targets
constexpr int64_t MAX_MOVE_TARGET_DAYS = 3;

bool affordable(const JsonNode & cost, const JsonNode & resources)
{
	for(const auto & [resource, amount] : cost.Struct())
		if(resources[resource].Integer() < amount.Integer())
			return false;
	return true;
}

int64_t affordableCount(const JsonNode & cost, const JsonNode & resources)
{
	int64_t result = std::numeric_limits<int64_t>::max();
	for(const auto & [resource, amount] : cost.Struct())
		if(amount.Integer() > 0)
			vstd::amin(result, resources[resource].Integer() / amount.Integer());
	return result;
}

std::string shortKey(const std::string & key)
{
	auto pos = key.rfind(':');
	return pos == std::string::npos ? key : key.substr(pos + 1);
}

std::string tileText(const JsonNode & tile)
{
	const auto & v = tile.Vector();
	return std::to_string(v[0].Integer()) + "," + std::to_string(v[1].Integer()) + "," + std::to_string(v[2].Integer());
}

std::string tileId(const JsonNode & tile)
{
	const auto & v = tile.Vector();
	return std::to_string(v[0].Integer()) + "_" + std::to_string(v[1].Integer()) + "_" + std::to_string(v[2].Integer());
}
}

JsonNode enumerateAdventureOptions(CCallback & cc, const JsonNode & state)
{
	const PlayerColor playerID = *cc.getPlayerID();
	const JsonNode & resources = state["resources"];
	JsonNode options;
	options.Vector();
	auto add = [&](JsonNode option)
	{
		options.Vector().push_back(std::move(option));
	};

	for(const auto & town : state["towns"].Vector())
	{
		const int64_t townID = town["id"].Integer();
		const std::string townName = town["name"].String();
		const auto * townObject = cc.getTown(ObjectInstanceID(static_cast<int32_t>(townID)));
		if(!townObject)
			continue;

		if(!town["built_today"].Bool())
		{
			for(const auto & building : town["can_build"].Vector())
			{
				if(!affordable(building["cost"], resources))
					continue;
				JsonNode option;
				option["id"].String() = "build:t" + std::to_string(townID) + ":b" + std::to_string(building["id"].Integer());
				option["type"].String() = "build";
				option["town"].Integer() = townID;
				option["building"].Integer() = building["id"].Integer();
				option["desc"].String() = "Build " + shortKey(building["name"].String()) + " in " + townName;
				add(option);
			}
		}

		for(const auto & offer : town["recruit"].Vector())
		{
			int64_t amount = std::min(offer["available"].Integer(), affordableCount(offer["cost"], resources));
			if(amount <= 0)
				continue;
			CreatureID creature(static_cast<int32_t>(offer["creature_id"].Integer()));
			if(!townObject->getUpperArmy()->getSlotFor(creature).validSlot())
				continue;
			JsonNode option;
			option["id"].String() = "recruit:t" + std::to_string(townID) + ":c" + std::to_string(creature.getNum());
			option["type"].String() = "recruit";
			option["town"].Integer() = townID;
			option["creature"].Integer() = creature.getNum();
			option["amount"].Integer() = amount;
			option["desc"].String() = "Recruit " + std::to_string(amount) + " " + shortKey(offer["creature"].String()) + " in " + townName;
			add(option);
		}

		if(ActionExecutor::hireHeroProblem(cc, townObject).empty())
		{
			auto available = cc.getAvailableHeroes(townObject);
			for(size_t i = 0; i < available.size(); ++i)
			{
				JsonNode option;
				option["id"].String() = "recruit_hero:t" + std::to_string(townID) + ":" + std::to_string(i);
				option["type"].String() = "recruit_hero";
				option["town"].Integer() = townID;
				option["hero_index"].Integer() = static_cast<int64_t>(i);
				option["desc"].String() = "Hire hero " + available[i]->getHeroType()->getNameTranslated() + " (level " + std::to_string(available[i]->level) + ") in " + townName;
				add(option);
			}
		}

		// Garrison: a visiting hero moves into an empty garrison (taking the troops), swaps with the garrison hero,
		// or a lone garrison hero moves out so it can walk
		const auto * visiting = townObject->getVisitingHero();
		const auto * garrisonHero = townObject->getGarrisonHero();
		if(ActionExecutor::swapGarrisonProblem(cc, townObject).empty())
		{
			JsonNode option;
			option["id"].String() = "swap_garrison:t" + std::to_string(townID);
			option["type"].String() = "swap_garrison";
			option["town"].Integer() = townID;
			option["desc"].String() = visiting && garrisonHero ? "Swap the visiting and garrison heroes of " + townName
				: visiting ? "Move the visiting hero into the garrison of " + townName : "Move the garrison hero of " + townName + " out of the garrison";
			add(option);
		}
		if(visiting && !garrisonHero && visiting->stacksCount() >= 2)
		{
			JsonNode option;
			option["id"].String() = "leave_army:t" + std::to_string(townID) + ":h" + std::to_string(visiting->id.getNum());
			option["type"].String() = "leave_army";
			option["town"].Integer() = townID;
			option["hero"].Integer() = visiting->id.getNum();
			option["desc"].String() = "Leave the visiting hero's troops (all but the strongest stack) in " + townName;
			add(option);
		}

		if(town["has_shipyard"].Bool() && townObject->shipyardStatus() == IBoatGenerator::GOOD)
		{
			ResourceSet cost;
			townObject->getBoatCost(cost);
			if(cc.getResourceAmount().canAfford(cost))
			{
				JsonNode option;
				option["id"].String() = "build_boat:o" + std::to_string(townID);
				option["type"].String() = "build_boat";
				option["object"].Integer() = townID;
				option["desc"].String() = "Build a boat at " + townName;
				add(option);
			}
		}
	}

	std::map<int64_t, const JsonNode *> townsByID;
	for(const auto & town : state["towns"].Vector())
		townsByID[town["id"].Integer()] = &town;

	for(const auto & hero : state["heroes"].Vector())
	{
		const int64_t heroID = hero["id"].Integer();
		const std::string heroName = hero["name"].String();

		auto town = townsByID.find(hero["in_town"].Integer());
		if(town != townsByID.end() && !town->second->operator[]("garrison").Vector().empty()
			&& town->second->operator[]("visiting_hero").Integer() == heroID)
		{
			JsonNode option;
			option["id"].String() = "transfer_army:t" + std::to_string(town->first) + ":h" + std::to_string(heroID);
			option["type"].String() = "transfer_army";
			option["town"].Integer() = town->first;
			option["hero"].Integer() = heroID;
			option["desc"].String() = "Move the garrison of " + town->second->operator[]("name").String() + " into " + heroName + "'s army";
			add(option);
		}

		if(hero["movement"].Integer() <= 0)
			continue;

		// Exchange: a weaker hero walks to a stronger one of ours today and gives it troops and artifacts
		// A garrison hero can't walk; swap_garrison takes it out first
		if(hero["in_garrison"].Bool())
			continue;
		for(const auto & other : state["heroes"].Vector())
		{
			const int64_t otherID = other["id"].Integer();
			if(otherID == heroID || other["strength"].Integer() <= hero["strength"].Integer() || other["in_town"].Integer() >= 0 || other["in_boat"].Bool())
				continue;
			const auto * otherObject = cc.getHero(ObjectInstanceID(static_cast<int32_t>(otherID)));
			bool reachable = false;
			for(const auto & object : state["objects"].Vector())
				if(object["id"].Integer() == otherID && !object["reach"][std::to_string(heroID)].isNull())
					reachable = object["reach"][std::to_string(heroID)]["turns"].Integer() == 0;
			if(!otherObject || !reachable)
				continue;
			JsonNode option;
			option["id"].String() = "exchange:h" + std::to_string(heroID) + ":h" + std::to_string(otherID);
			option["type"].String() = "exchange";
			option["hero"].Integer() = heroID;
			option["other"].Integer() = otherID;
			option["army"].String() = "give";
			option["artifacts"].String() = "give";
			option["desc"].String() = heroName + " gives troops and artifacts to " + other["name"].String();
			add(option);
		}

		// Objects this hero can reach within MAX_MOVE_TARGET_DAYS: the nearest of each kind in turn, so
		// that many objects of one kind nearby do not hide the other kinds
		std::map<std::string, std::vector<std::pair<double, const JsonNode *>>> byKind;
		const std::string heroKey = std::to_string(heroID);
		for(const auto & object : state["objects"].Vector())
		{
			const JsonNode & reach = object["reach"][heroKey];
			if(reach.isNull() || reach["turns"].Integer() > MAX_MOVE_TARGET_DAYS)
				continue;
			if(object["type"].String() == "hero" && object["owner"].String() == playerID.toString())
				continue;
			byKind[object["type"].String()].emplace_back(reach["turns"].Integer() * 1e6 + reach["cost"].Float(), &object);
		}
		for(auto & [kind, list] : byKind)
			std::sort(list.begin(), list.end(), [](const auto & a, const auto & b){ return a.first < b.first; });
		std::vector<const JsonNode *> targets;
		for(size_t round = 0; targets.size() < MAX_MOVE_TARGETS_PER_HERO; ++round)
		{
			bool any = false;
			for(const auto & [kind, list] : byKind)
			{
				if(round >= list.size() || targets.size() >= MAX_MOVE_TARGETS_PER_HERO)
					continue;
				targets.push_back(list[round].second);
				any = true;
			}
			if(!any)
				break;
		}

		for(const auto * object : targets)
		{
			const JsonNode & obj = *object;
			const JsonNode & reach = obj["reach"][heroKey];
			const int64_t turns = reach["turns"].Integer();
			const std::string owner = obj["owner"].String();
			std::string what = obj["type"].String();
			if(owner == playerID.toString())
				what += " (ours)";
			else if(owner != "neutral")
				what += " (" + owner + ")";

			JsonNode option;
			option["id"].String() = "move:h" + heroKey + ":o" + std::to_string(obj["id"].Integer());
			option["type"].String() = "move";
			option["hero"].Integer() = heroID;
			option["to"] = obj["pos"];
			option["target"].Integer() = obj["id"].Integer();
			option["target_type"].String() = obj["type"].String();
			option["turns"].Integer() = turns;
			option["cost"].Float() = reach["cost"].Float();
			option["desc"].String() = heroName + (turns == 0 ? " goes to " : " heads for ") + what + " at " + tileText(obj["pos"])
				+ (turns == 0 ? "" : " (" + std::to_string(turns) + (turns == 1 ? " more day)" : " more days)"));
			add(option);
		}

		for(const auto & spot : hero["frontier"].Vector())
		{
			const int64_t turns = spot["turns"].Integer();
			JsonNode option;
			option["id"].String() = "move:h" + heroKey + ":t" + tileId(spot["pos"]);
			option["type"].String() = "move";
			option["hero"].Integer() = heroID;
			option["to"] = spot["pos"];
			option["target_type"].String() = "explore";
			option["turns"].Integer() = turns;
			option["cost"].Float() = spot["cost"].Float();
			option["desc"].String() = heroName + " explores " + spot["direction"].String() + " towards " + tileText(spot["pos"])
				+ (turns == 0 ? "" : " (" + std::to_string(turns) + (turns == 1 ? " more day)" : " more days)"));
			add(option);
		}
	}

	JsonNode endTurn;
	endTurn["id"].String() = "end_turn";
	endTurn["type"].String() = "end_turn";
	endTurn["desc"].String() = "End the turn";
	add(endTurn);

	return options;
}

// ---------------------------------------------------------------------------
// Battles

namespace
{
const char * sideName(BattleSide side)
{
	return side == BattleSide::LEFT_SIDE ? "left" : "right";
}
}

bool battleActionAccepted(const IGameInfoCallback & game, const CPlayerBattleCallback & battle, const BattleAction & action, std::string * why)
{
	const auto * type = BattleActionType::find(action);
	if(!type)
	{
		if(why)
			*why = "unknown battle action type";
		return false;
	}
	spells::detail::ProblemImpl problem;
	if(type->validate(game, battle, action, problem))
		return true;
	if(why)
	{
		std::vector<std::string> texts;
		problem.getAll(texts);
		*why = texts.empty() ? "refused by the battle rules" : boost::algorithm::join(texts, "; ");
	}
	return false;
}

BattleTurnOptions enumerateBattleTurn(const IGameInfoCallback & game, const BattleID & battleID, const CPlayerBattleCallback & battle, const CStack * stack)
{
	BattleTurnOptions result;
	result.mySide = battle.battleGetMySide();
	const BattleSide mySide = result.mySide;
	JsonNode & message = result.message;

	message["type"].String() = "battle";
	message["battle_id"].Integer() = battleID.getNum();
	message["round"].Integer() = std::max(0, battle.getBattle()->getRound());
	message["my_side"].String() = sideName(mySide);
	message["active"].Integer() = stack->unitId();

	// Units on the battlefield, and the abilities of each creature among them
	std::vector<const CStack *> enemies;
	message["units"].Vector();
	message["abilities"].Struct();
	for(const auto * unit : battle.battleGetAllStacks())
	{
		if(!unit->alive() || unit->isGhost())
			continue;
		JsonNode entry;
		entry["id"].Integer() = unit->unitId();
		entry["creature"].String() = unit->unitType()->getJsonKey();
		entry["side"].String() = sideName(unit->unitSide());
		entry["mine"].Bool() = unit->unitSide() == mySide;
		entry["count"].Integer() = unit->getCount();
		entry["first_hp_left"].Integer() = unit->getFirstHPleft();
		entry["total_health"].Integer() = unit->getTotalHealth();
		entry["pos"].Integer() = unit->getPosition().toInt();
		entry["double_wide"].Bool() = unit->doubleWide();
		entry["shooter"].Bool() = unit->isShooter();
		entry["speed"].Integer() = unit->getMovementRange();
		entry["attack"].Integer() = unit->getAttack(false);
		entry["defense"].Integer() = unit->getDefense(false);
		entry["min_damage"].Integer() = unit->getMinDamage(false);
		entry["max_damage"].Integer() = unit->getMaxDamage(false);
		entry["waited"].Bool() = unit->waited();
		entry["turret"].Bool() = unit->isTurret();
		message["units"].Vector().push_back(entry);
		JsonNode & abilities = message["abilities"][unit->unitType()->getJsonKey()];
		if(abilities.isNull())
			for(const auto & ability : GameReference::creatureAbilities(*unit->unitType()))
				abilities.Vector().emplace_back(ability);
		if(unit->unitSide() != mySide && unit->isValidTarget())
			enemies.push_back(unit);
	}

	// What the active unit can do; the reply is checked against these before it is sent
	BattleHexArray reachable = battle.battleGetAvailableHexes(stack, true);
	BattleHexArray standable = reachable;
	standable.insert(stack->getPosition());

	message["moves"].Vector();
	for(const auto & hex : reachable)
	{
		if(hex == stack->getPosition() || !battleActionAccepted(game, battle, BattleAction::makeMove(stack, hex)))
			continue;
		result.moves.insert(hex.toInt());
		message["moves"].Vector().emplace_back(static_cast<int32_t>(hex.toInt()));
	}

	message["melee"].Vector();
	for(const auto * enemy : enemies)
	{
		if(!battle.battleCanAttackUnit(stack, enemy))
			continue;
		for(const auto & from : standable)
		{
			bool canAttack = false;
			for(const auto & targetHex : enemy->getHexes())
				if(battle.battleCanAttackFromHex(standable, stack, targetHex, from))
					canAttack = true;
			// battleCanAttackFromHex is looser than the server's check (isMeleeAttackPossible in
			// MeleeAttackBase::validate) for some positions; the server refuses those attacks and
			// the unit loses its turn, so only attacks the server accepts are offered
			if(!canAttack || !battleActionAccepted(game, battle, BattleAction::makeMeleeAttack(stack, enemy, from)))
				continue;
			if(!result.melee.emplace(enemy->unitId(), from.toInt()).second)
				continue;
			JsonNode entry;
			entry["target"].Integer() = enemy->unitId();
			entry["from"].Integer() = from.toInt();
			message["melee"].Vector().push_back(entry);
		}
	}

	message["ranged"].Vector();
	if(battle.battleCanShoot(stack))
	{
		for(const auto * enemy : enemies)
		{
			if(!battle.battleCanShoot(stack, enemy->getPosition()) || !battleActionAccepted(game, battle, BattleAction::makeRangedAttack(stack, enemy)))
				continue;
			result.ranged.insert(enemy->unitId());
			message["ranged"].Vector().emplace_back(static_cast<int64_t>(enemy->unitId()));
		}
	}

	result.canWait = !stack->waited() && battleActionAccepted(game, battle, BattleAction::makeWait(stack));
	result.canRetreat = battle.battleCanFlee() && battleActionAccepted(game, battle, BattleAction::makeRetreat(mySide));
	message["can_wait"].Bool() = result.canWait;
	message["can_retreat"].Bool() = result.canRetreat;

	// Hero spells that can be cast now, with the unit hexes each one can target
	message["spells"].Vector();
	const CGHeroInstance * hero = battle.battleGetMyHero();
	if(hero)
	{
		message["hero_mana"].Integer() = hero->mana;
		if(battle.battleCanCastSpell(hero, spells::Mode::HERO) == ESpellCastProblem::OK)
		{
			for(const auto * spell : LIBRARY->spellh->getObjects())
			{
				if(!spell->isCombat() || !spell->canBeCast(&battle, spells::Mode::HERO, hero))
					continue;
				spells::BattleCast cast(&battle, hero, spells::Mode::HERO, spell);
				auto mechanics = spell->battleMechanics(&cast);
				JsonNode entry;
				entry["id"].Integer() = spell->getIndex();
				entry["name"].String() = spell->getJsonKey();
				entry["cost"].Integer() = battle.battleGetSpellCost(spell, hero);
				entry["targets"].Vector();
				for(const auto * unit : battle.battleGetAllStacks())
				{
					if(!unit->alive() || unit->isGhost())
						continue;
					spells::detail::ProblemImpl problem;
					battle::Target target = {battle::Destination(unit->getPosition())};
					if(!mechanics->canBeCastAt(target, problem))
						continue;
					if(!battleActionAccepted(game, battle, BattleAction::makeHeroSpell(mySide, target, SpellID(spell->getIndex()))))
						continue;
					if(result.spellTargets[spell->getIndex()].insert(unit->getPosition().toInt()).second)
					{
						JsonNode t;
						t["hex"].Integer() = unit->getPosition().toInt();
						t["unit"].Integer() = unit->unitId();
						entry["targets"].Vector().push_back(t);
					}
				}
				if(!entry["targets"].Vector().empty())
					message["spells"].Vector().push_back(entry);
			}
		}
	}

	return result;
}

BattleTurnOptions::Decision BattleTurnOptions::decide(const JsonNode & reply, const IGameInfoCallback & game, const CPlayerBattleCallback & battleNow, const CStack * stack) const
{
	Decision decision = decideListed(reply, battleNow, stack);
	std::string why;
	if((decision.kind == Kind::UNIT_ACTION || decision.kind == Kind::HERO_SPELL) && !battleActionAccepted(game, battleNow, decision.action, &why))
	{
		decision.kind = Kind::INVALID;
		decision.error = "the server would refuse it: " + why;
	}
	return decision;
}

BattleTurnOptions::Decision BattleTurnOptions::decideListed(const JsonNode & reply, const CPlayerBattleCallback & battleNow, const CStack * stack) const
{
	const std::string type = reply["type"].String();
	Decision decision;
	auto invalid = [&](const std::string & why)
	{
		decision.kind = Kind::INVALID;
		decision.error = why;
		return decision;
	};
	auto unitAction = [&](const BattleAction & action)
	{
		decision.kind = Kind::UNIT_ACTION;
		decision.action = action;
		return decision;
	};

	if(type == "move")
	{
		int hex = static_cast<int>(reply["hex"].Integer());
		if(!moves.count(hex))
			return invalid("hex is not reachable");
		return unitAction(BattleAction::makeMove(stack, BattleHex(hex)));
	}
	if(type == "melee")
	{
		auto targetID = static_cast<uint32_t>(reply["target"].Integer());
		int from = static_cast<int>(reply["from"].Integer());
		const auto * target = battleNow.battleGetUnitByID(targetID);
		if(!target || !melee.count({targetID, from}))
			return invalid("not a listed melee option");
		return unitAction(BattleAction::makeMeleeAttack(stack, target, BattleHex(from)));
	}
	if(type == "shoot")
	{
		auto targetID = static_cast<uint32_t>(reply["target"].Integer());
		const auto * target = battleNow.battleGetUnitByID(targetID);
		if(!target || !ranged.count(targetID))
			return invalid("cannot shoot that target");
		return unitAction(BattleAction::makeRangedAttack(stack, target));
	}
	if(type == "wait")
	{
		if(!canWait)
			return invalid("unit already waited");
		return unitAction(BattleAction::makeWait(stack));
	}
	if(type == "defend")
		return unitAction(BattleAction::makeDefend(stack));
	if(type == "retreat")
	{
		if(!canRetreat)
			return invalid("cannot retreat");
		return unitAction(BattleAction::makeRetreat(mySide));
	}
	if(type == "cast")
	{
		int spellID = static_cast<int>(reply["spell"].Integer());
		int hex = static_cast<int>(reply["target_hex"].Integer());
		auto it = spellTargets.find(spellID);
		if(it == spellTargets.end() || !it->second.count(hex))
			return invalid("spell or target not available");
		battle::Target target = {battle::Destination(BattleHex(hex))};
		decision.kind = Kind::HERO_SPELL;
		decision.action = BattleAction::makeHeroSpell(mySide, target, SpellID(spellID));
		return decision;
	}
	if(type == "auto")
	{
		decision.kind = Kind::AUTO;
		return decision;
	}
	return invalid("unknown battle action '" + type + "'");
}
}
