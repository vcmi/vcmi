/*
 * ActionExecutor.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "ActionExecutor.h"

#include "AICoreJson.h"
#include "ServerStatus.h"

#include "../../lib/CCreatureHandler.h"
#include "../../lib/entities/building/CBuilding.h"
#include "../../lib/entities/faction/CTown.h"
#include "../../lib/IGameSettings.h"
#include "../../lib/constants/NumericConstants.h"
#include "../../lib/callback/CCallback.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapObjects/CGTownInstance.h"
#include "../../lib/mapObjects/army/CStackInstance.h"
#include "../../lib/mapObjects/IObjectInterface.h"
#include "../../lib/pathfinder/CGPathNode.h"
#include "../../lib/pathfinder/PathfinderCache.h"

namespace AICore
{
int ActionExecutor::moveStacks(CCallback & cc, const CArmedInstance * from, const CArmedInstance * to, KeepBack keep)
{
	std::vector<std::pair<SlotID, const CStackInstance *>> stacks;
	for(const auto & [slot, stack] : from->Slots())
		if(stack->getType())
			stacks.emplace_back(slot, stack.get());
	if(stacks.empty())
		return 0;
	// strongest last, so STRONGEST keeps it and ONE_CREATURE keeps a creature of the weakest stack moved last
	std::sort(stacks.begin(), stacks.end(), [](const auto & a, const auto & b){ return a.second->getPower() < b.second->getPower(); });
	if(keep == KeepBack::STRONGEST)
		stacks.pop_back();
	else if(keep == KeepBack::ONE_CREATURE)
		std::rotate(stacks.begin(), stacks.begin() + 1, stacks.end()); // the weakest stack goes last

	// slots `to` will have: occupied ones, and the ones this loop fills
	// requests are applied later, so counts come from this plan instead of the army
	std::map<SlotID, CreatureID> planned;
	std::map<SlotID, int> plannedCount;
	for(const auto & [slot, stack] : to->Slots())
	{
		if(!stack->getType())
			continue;
		planned[slot] = stack->getCreature()->getId();
		plannedCount[slot] = stack->getCount();
	}
	auto slotFor = [&](CreatureID creature) -> SlotID
	{
		for(const auto & [slot, existing] : planned)
			if(existing == creature)
				return slot;
		for(int i = 0; i < GameConstants::ARMY_SIZE; ++i)
			if(!planned.count(SlotID(i)))
				return SlotID(i);
		return SlotID();
	};

	int moved = 0;
	int left = static_cast<int>(stacks.size());
	for(const auto & [slot, stack] : stacks)
	{
		--left;
		const CreatureID creature = stack->getCreature()->getId();
		const SlotID destination = slotFor(creature);
		if(!destination.validSlot())
			continue;
		const bool lastOfArmy = keep == KeepBack::ONE_CREATURE && left == 0 && moved == static_cast<int>(stacks.size()) - 1;
		if(lastOfArmy)
		{
			// a hero can't be left without troops: one creature stays
			if(stack->getCount() < 2)
				continue;
			cc.splitStack(from, to, slot, destination, plannedCount[destination] + stack->getCount() - 1);
			plannedCount[destination] += stack->getCount() - 1;
		}
		else
		{
			if(planned.count(destination))
				cc.mergeStacks(from, to, slot, destination);
			else
				cc.swapCreatures(from, to, slot, destination);
			plannedCount[destination] += stack->getCount();
		}
		planned[destination] = creature;
		++moved;
	}
	return moved;
}

int ActionExecutor::transferBetween(CCallback & cc, const CGHeroInstance * hero, const CGHeroInstance * other, const std::string & army, const std::string & artifacts)
{
	int moved = 0;
	if(army == "give")
		moved = moveStacks(cc, hero, other, KeepBack::ONE_CREATURE);
	else if(army == "take")
		moved = moveStacks(cc, other, hero, KeepBack::ONE_CREATURE);
	if(artifacts == "give")
		cc.bulkMoveArtifacts(hero->id, other->id, false, true, true);
	else if(artifacts == "take")
		cc.bulkMoveArtifacts(other->id, hero->id, false, true, true);
	return moved;
}

ActionExecutor::ActionExecutor(CCallback & cc, PathfinderCache & paths, ServerStatus & status)
	: cc(cc)
	, paths(paths)
	, status(status)
{
}

const std::vector<ActionDefinition> & ActionExecutor::definitions()
{
	static const std::vector<ActionDefinition> result = {
		{"move", "Walk a hero towards a tile; it stops when out of movement points and continues on later turns only if asked again. "
			"Stepping onto an object visits it (monsters and enemy heroes or towns mean a battle).",
			{{"hero", "hero", true, "id of one of our heroes"}, {"to", "tile", true, "destination tile [x, y, z]"}}},
		{"build", "Build a structure in one of our towns (one per town per day).",
			{{"town", "town", true, "id of our town"}, {"building", "building", true, "building id"}}},
		{"recruit", "Recruit creatures in one of our towns into its garrison (use transfer_army afterwards to give them to the visiting hero).",
			{{"town", "town", true, "id of our town"}, {"creature", "creature", true, "creature id"},
			 {"amount", "count", true, "how many; capped by what is available and affordable"}}},
		{"recruit_hero", "Hire a hero in the tavern of one of our towns (2500 gold).",
			{{"town", "town", true, "id of our town with a tavern"}, {"hero_index", "index", false, "which of the tavern's heroes, 0 or 1"}}},
		{"transfer_army", "Move a town's garrison into the army of the hero visiting it.",
			{{"town", "town", true, "id of our town"}, {"hero", "hero", true, "id of the hero in that town"}}},
		{"build_boat", "Build a boat at a shipyard we own (a town with a shipyard, or a shipyard object).",
			{{"object", "object", true, "id of the town or shipyard"}}},
		{"exchange", "Walk a hero onto another of our heroes (or meet it in a town) and move troops and artifacts between them. "
			"army and artifacts: give (from hero to other), take (from other to hero) or none. A hero that gives away its whole army keeps one creature.",
			{{"hero", "hero", true, "id of the hero that walks"}, {"other", "hero", true, "id of the other hero"},
			 {"army", "direction", false, "give, take or none (default give)"}, {"artifacts", "direction", false, "give, take or none (default give)"}}},
		{"swap_garrison", "Swap a town's visiting hero and garrison hero; with only one of them, it moves into or out of the garrison.",
			{{"town", "town", true, "id of our town"}}},
		{"leave_army", "Leave a visiting hero's troops in its town's garrison; the hero keeps its strongest stack.",
			{{"town", "town", true, "id of our town"}, {"hero", "hero", true, "id of the hero visiting it"}}},
		{"end_turn", "End the turn.", {}},
	};
	return result;
}

const ActionDefinition * ActionExecutor::definition(const std::string & type)
{
	for(const auto & entry : definitions())
		if(entry.type == type)
			return &entry;
	return nullptr;
}

std::string ActionExecutor::checkShape(const JsonNode & action)
{
	const std::string & type = action["type"].String();
	const auto * def = definition(type);
	if(!def)
		return "unknown action type '" + type + "'";
	for(const auto & parameter : def->parameters)
	{
		const JsonNode & value = action[parameter.name];
		if(value.isNull())
		{
			if(parameter.required)
				return "'" + type + "' needs '" + parameter.name + "'";
			continue;
		}
		if(parameter.kind == "tile")
		{
			int3 tile;
			if(!tileFromJson(value, tile))
				return "'" + parameter.name + "' must be [x, y, z]";
		}
		else if(parameter.kind == "direction")
		{
			if(!value.isString() || !vstd::contains(std::vector<std::string>{"give", "take", "none"}, value.String()))
				return "'" + parameter.name + "' must be give, take or none";
		}
		else if(!value.isNumber())
			return "'" + parameter.name + "' must be an integer";
	}
	return {};
}

bool ActionExecutor::canBuildNow(const CCallback & cc, const CGTownInstance * town, const BuildingID & building)
{
	if(cc.canBuildStructure(town, building) != EBuildingState::ALLOWED)
		return false;
	// The checks CGameHandler::buildStructure makes beyond canBuildStructure
	auto it = town->getTown()->buildings.find(building);
	if(it == town->getTown()->buildings.end())
		return false;
	switch(it->second->mode)
	{
		case CBuilding::BUILD_NORMAL:
			return true;
		case CBuilding::BUILD_GRAIL:
			return town->getVisitingHero() && town->getVisitingHero()->hasArt(ArtifactID::GRAIL);
		default:
			return false;
	}
}

std::string ActionExecutor::hireHeroProblem(const CCallback & cc, const CGTownInstance * town)
{
	const PlayerColor player = *cc.getPlayerID();
	if(!town->hasBuilt(BuildingID::TAVERN))
		return "the town has no tavern";
	if(town->getVisitingHero())
		return "a hero is visiting the town, so a hired hero would have no place";
	if(cc.getResourceAmount()[EGameResID::GOLD] < GameConstants::HERO_GOLD_COST)
		return "needs " + std::to_string(GameConstants::HERO_GOLD_COST) + " gold";
	if(cc.getHeroCount(player, false) >= cc.getSettings().getInteger(EGameSettings::HEROES_PER_PLAYER_ON_MAP_CAP)
		|| cc.getHeroCount(player, true) >= cc.getSettings().getInteger(EGameSettings::HEROES_PER_PLAYER_TOTAL_CAP))
		return "the hero limit is reached";
	if(cc.getAvailableHeroes(town).empty())
		return "no hero in the tavern";
	return {};
}

std::string ActionExecutor::swapGarrisonProblem(const CCallback & cc, const CGTownInstance * town)
{
	const auto * visiting = town->getVisitingHero();
	const auto * garrison = town->getGarrisonHero();
	if(!visiting && !garrison)
		return "no hero in or at the town";
	if(visiting && !garrison && !visiting->canBeMergedWith(*town))
		return "the garrison's troops don't fit into the hero's army";
	if(garrison && !visiting && cc.getHeroCount(*cc.getPlayerID(), false) >= cc.getSettings().getInteger(EGameSettings::HEROES_PER_PLAYER_ON_MAP_CAP))
		return "hero limit on the map reached";
	return {};
}

bool ActionExecutor::inGarrison(const CGHeroInstance * hero)
{
	return hero->getVisitedTown() && hero->getVisitedTown()->getGarrisonHero() == hero;
}

JsonNode ActionExecutor::execute(const JsonNode & action, bool & endTurn)
{
	const PlayerColor playerID = *cc.getPlayerID();
	const std::string & type = action["type"].String();

	if(auto problem = checkShape(action); !problem.empty())
		return errorResult(problem);

	if(type == "end_turn")
	{
		endTurn = true;
		return okResult();
	}

	if(type == "move")
	{
		const auto * hero = cc.getHero(ObjectInstanceID(static_cast<int32_t>(action["hero"].Integer())));
		if(!hero || hero->getOwner() != playerID)
			return errorResult("no such hero");
		int3 destination;
		if(!tileFromJson(action["to"], destination))
			return errorResult("'to' must be [x, y, z]");
		if(inGarrison(hero))
			return errorResult("the hero is in a town's garrison and can't walk; swap_garrison first");
		return moveHero(hero, destination);
	}

	if(type == "build")
	{
		const auto * town = cc.getTown(ObjectInstanceID(static_cast<int32_t>(action["town"].Integer())));
		if(!town || town->getOwner() != playerID)
			return errorResult("no such town");
		BuildingID building(static_cast<int32_t>(action["building"].Integer()));
		if(!canBuildNow(cc, town, building))
			return errorResult("cannot build that now");
		if(!cc.buildBuilding(town, building))
			return errorResult("build request failed");
		return okResult();
	}

	if(type == "recruit")
	{
		const auto * town = cc.getTown(ObjectInstanceID(static_cast<int32_t>(action["town"].Integer())));
		if(!town || town->getOwner() != playerID)
			return errorResult("no such town");
		CreatureID creature(static_cast<int32_t>(action["creature"].Integer()));
		int amount = static_cast<int>(action["amount"].Integer());

		int level = -1;
		int available = 0;
		for(size_t i = 0; i < town->creatures.size(); ++i)
		{
			if(vstd::contains(town->creatures[i].second, creature))
			{
				level = static_cast<int>(i);
				available = town->creatures[i].first;
			}
		}
		if(level < 0)
			return errorResult("creature not recruitable in this town");

		vstd::amin(amount, available);
		vstd::amin(amount, cc.getResourceAmount().affordableCount(creature.toCreature()->getFullRecruitCost()));
		if(amount <= 0)
			return errorResult("nothing affordable to recruit");

		const CArmedInstance * recruiter = town->getUpperArmy();
		if(!recruiter->getSlotFor(creature).validSlot())
			return errorResult("no free army slot");

		cc.recruitCreatures(town, recruiter, creature, amount, level);
		auto result = okResult();
		result["amount"].Integer() = amount;
		return result;
	}

	if(type == "transfer_army")
	{
		// Move every garrison stack of a town into the hero standing in it
		const auto * town = cc.getTown(ObjectInstanceID(static_cast<int32_t>(action["town"].Integer())));
		const auto * hero = cc.getHero(ObjectInstanceID(static_cast<int32_t>(action["hero"].Integer())));
		if(!town || town->getOwner() != playerID || !hero || hero->getOwner() != playerID)
			return errorResult("no such town or hero");
		if(town->getVisitingHero() != hero && town->getGarrisonHero() != hero)
			return errorResult("hero is not in that town");
		if(town->getGarrisonHero() == hero)
			return errorResult("hero is garrisoned; its army is already the town's");

		std::vector<std::pair<SlotID, const CCreature *>> stacks;
		for(const auto & [slot, stack] : town->Slots())
			if(stack->getType())
				stacks.emplace_back(slot, stack->getCreature());

		int moved = 0;
		for(const auto & [slot, creature] : stacks)
		{
			SlotID destination = hero->getSlotFor(creature);
			if(!destination.validSlot())
				continue;
			cc.mergeOrSwapStacks(town, hero, slot, destination);
			++moved;
		}
		auto result = okResult();
		result["stacks_moved"].Integer() = moved;
		return result;
	}

	if(type == "exchange")
	{
		const auto * hero = cc.getHero(ObjectInstanceID(static_cast<int32_t>(action["hero"].Integer())));
		const auto * other = cc.getHero(ObjectInstanceID(static_cast<int32_t>(action["other"].Integer())));
		if(!hero || hero->getOwner() != playerID || !other || other->getOwner() != playerID || hero == other)
			return errorResult("no such pair of our heroes");
		ServerStatus::PlannedExchange plan;
		plan.hero = hero->id;
		plan.other = other->id;
		plan.army = action["army"].isNull() ? "give" : action["army"].String();
		plan.artifacts = action["artifacts"].isNull() ? "give" : action["artifacts"].String();

		// Two heroes in one town (visiting and garrisoned) trade without meeting
		if(hero->getVisitedTown() && hero->getVisitedTown() == other->getVisitedTown())
		{
			plan.stacksMoved = transferBetween(cc, hero, other, plan.army, plan.artifacts);
			auto result = okResult();
			result["stacks_moved"].Integer() = plan.stacksMoved;
			return result;
		}

		if(inGarrison(hero))
			return errorResult("the hero is in a town's garrison and can't walk; swap_garrison first");
		if(other->getVisitedTown() || other->inBoat())
			return errorResult("the other hero is in a town or a boat; meet it elsewhere");
		status.setPlannedExchange(plan);
		JsonNode moved = moveHero(hero, other->visitablePos());
		auto done = status.plannedExchange();
		status.setPlannedExchange(std::nullopt);
		if(!moved["ok"].Bool())
			return moved;
		if(!done || done->stacksMoved < 0)
			return errorResult("the heroes did not meet (no exchange window)");
		auto result = okResult();
		result["stacks_moved"].Integer() = done->stacksMoved;
		result["artifacts_moved"].Bool() = done->artifactsMoved;
		return result;
	}

	if(type == "swap_garrison")
	{
		const auto * town = cc.getTown(ObjectInstanceID(static_cast<int32_t>(action["town"].Integer())));
		if(!town || town->getOwner() != playerID)
			return errorResult("no such town");
		if(const std::string problem = swapGarrisonProblem(cc, town); !problem.empty())
			return errorResult(problem);
		cc.swapGarrisonHero(town);
		status.waitTillFree();
		return okResult();
	}

	if(type == "leave_army")
	{
		const auto * town = cc.getTown(ObjectInstanceID(static_cast<int32_t>(action["town"].Integer())));
		const auto * hero = cc.getHero(ObjectInstanceID(static_cast<int32_t>(action["hero"].Integer())));
		if(!town || town->getOwner() != playerID || !hero || hero->getOwner() != playerID)
			return errorResult("no such town or hero");
		if(town->getVisitingHero() != hero)
			return errorResult("hero is not visiting that town");
		if(town->getGarrisonHero())
			return errorResult("the garrison has a hero; swap_garrison instead");
		const int moved = moveStacks(cc, hero, town, KeepBack::STRONGEST);
		auto result = okResult();
		result["stacks_moved"].Integer() = moved;
		return result;
	}

	if(type == "build_boat")
	{
		// object: one of our towns with a shipyard, or a shipyard we own
		const auto * object = cc.tryGetObj(ObjectInstanceID(static_cast<int32_t>(action["object"].Integer())));
		if(!object || object->getOwner() != playerID)
			return errorResult("no such object of ours");
		const auto * shipyard = dynamic_cast<const IShipyard *>(object);
		if(!shipyard)
			return errorResult("object cannot build boats");
		if(const auto * town = dynamic_cast<const CGTownInstance *>(object))
			if(!town->hasBuilt(BuildingID::SHIPYARD))
				return errorResult("town has no shipyard");
		if(shipyard->shipyardStatus() != IBoatGenerator::GOOD)
			return errorResult("boat cannot be built here now (already built, blocked or no water)");
		ResourceSet cost;
		shipyard->getBoatCost(cost);
		if(!cc.getResourceAmount().canAfford(cost))
			return errorResult("cannot afford a boat");
		cc.buildBoat(shipyard);
		return okResult();
	}

	if(type == "recruit_hero")
	{
		const auto * town = cc.getTown(ObjectInstanceID(static_cast<int32_t>(action["town"].Integer())));
		if(!town || town->getOwner() != playerID)
			return errorResult("no such town");
		if(const std::string problem = hireHeroProblem(cc, town); !problem.empty())
			return errorResult(problem);
		auto available = cc.getAvailableHeroes(town);
		const CGHeroInstance * chosen = available.front();
		if(action["hero_index"].isNumber())
		{
			auto index = static_cast<size_t>(action["hero_index"].Integer());
			if(index >= available.size())
				return errorResult("hero_index out of range");
			chosen = available[index];
		}
		cc.recruitHero(town, chosen);
		return okResult();
	}

	return errorResult("unknown action type '" + type + "'");
}

JsonNode ActionExecutor::moveHero(const CGHeroInstance * hero, const int3 & destination)
{
	status.waitTillFree();
	const PlayerColor playerID = *cc.getPlayerID();
	const ObjectInstanceID heroID = hero->id;
	const int3 start = hero->visitablePos();

	auto heroStillOurs = [&]() -> const CGHeroInstance *
	{
		const auto * h = cc.getHero(heroID);
		return h && h->getOwner() == playerID ? h : nullptr;
	};

	if(start == destination)
	{
		cc.moveHero(hero, hero->convertFromVisitablePos(destination), false);
		status.waitTillFree();
		return okResult();
	}

	CGPath path;
	paths.invalidatePaths();
	if(!paths.getPathsInfo(hero)->getPath(path, destination) || path.nodes.empty())
		return errorResult("no path");

	// path.nodes runs from the destination (index 0) back to the hero (last index)
	int steps = 0;
	for(int i = static_cast<int>(path.nodes.size()) - 1; i > 0; --i)
	{
		const CGPathNode & current = path.nodes[i];
		const CGPathNode & next = path.nodes[i - 1];

		hero = heroStillOurs();
		if(!hero)
			break;
		if(hero->visitablePos() != current.coord)
			break; // something on the way stopped us
		if(next.turns > 0)
			break; // out of movement points for today
		if(next.isTeleportAction())
		{
			// The hero stands on the entrance; entering it opens the exit dialog, which picks this exit
			status.setPlannedTeleportExit(next.coord);
			cc.moveHero(hero, hero->pos, false);
			status.waitTillFree();
			status.setPlannedTeleportExit(int3(-1));
			++steps;
			continue;
		}

		// Air needs transit; so does stepping onto a teleport we are about to enter on the next step,
		// so the hero waits on it instead of visiting it (and picking an exit) right away
		bool transit = next.layer == EPathfindingLayer::AIR || (i >= 2 && path.nodes[i - 2].isTeleportAction());
		cc.moveHero(hero, hero->convertFromVisitablePos(next.coord), transit, next.layer);
		status.waitTillFree();
		++steps;
	}

	auto result = okResult();
	result["steps"].Integer() = steps;
	hero = heroStillOurs();
	result["hero_alive"].Bool() = hero != nullptr;
	if(hero)
	{
		result["pos"] = tileToJson(hero->visitablePos());
		result["arrived"].Bool() = hero->visitablePos() == destination;
	}
	return result;
}
}
