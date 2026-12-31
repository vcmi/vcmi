/*
* ExecuteHeroChain.cpp, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/
#include "StdInc.h"
#include "ExecuteHeroChain.h"
#include "../AIGateway.h"
#include "../Engine/Nullkiller.h"
#include "../Pathfinding/Actions/BattleAction.h"
#include "../Pathfinding/Actions/BoatActions.h"
#include "../Pathfinding/Actions/DimensionDoorAction.h"
#include "../Pathfinding/Actions/QuestAction.h"
#include "../Pathfinding/Actions/TownPortalAction.h"

namespace NK2AI
{

using namespace Goals;

namespace
{
/// Objects on a tile of the planned path. The tile may have become hidden since planning, e.g. by Cover of Darkness of a player acting simultaneously
std::vector<const CGObjectInstance *> pathTileObjects(const AIGateway * aiGw, const int3 & pos)
{
	if(!aiGw->cc->isVisible(pos))
		throw stalePlanException("Tile " + pos.toString() + " on the path is no longer visible.");

	return aiGw->cc->getVisitableObjs(pos);
}

const CGWhirlpool * whirlpoolAt(const AIGateway * aiGw, const int3 & pos)
{
	return dynamic_cast<const CGWhirlpool *>(findObjectOfType(pathTileObjects(aiGw, pos), Obj::WHIRLPOOL));
}

bool isDimensionDoorAction(const SpecialAction & action)
{
	return dynamic_cast<const AIPathfinding::DimensionDoorAction *>(&action) != nullptr;
}

bool recoverStaleDimensionDoorAction(
	AIGateway * aiGw,
	const CGHeroInstance * hero,
	const HeroPtr & heroPtr,
	const int3 & destination)
{
	if(!heroPtr.isVerified())
	{
		logAi->error("Hero %s was lost trying to execute Dimension Door. Exit hero chain.", heroPtr.nameOrDefault());

		throw cannotFulfillGoalException("Hero was lost!");
	}

	logAi->debug(
		"Skipping stale Dimension Door plan for hero %s towards %s. Replanning.",
		hero->getNameTextID(),
		destination.toString());
	aiGw->nullkiller->lockHero(hero, HeroLockedReason::HERO_CHAIN);
	aiGw->nullkiller->invalidatePathfinderData();
	return false;
}

bool executeSpecialAction(
	AIGateway * aiGw,
	const CGHeroInstance * hero,
	const HeroPtr & heroPtr,
	const int3 & destination,
	const std::shared_ptr<const SpecialAction> & action)
{
	const auto parts = action->getParts();
	for(const auto & part : parts)
	{
		if(!executeSpecialAction(aiGw, hero, heroPtr, destination, part))
			return false;
	}

	if(!parts.empty())
		return true;

	try
	{
		action->execute(aiGw, hero);
	}
	catch(const cannotFulfillGoalException &)
	{
		if(!isDimensionDoorAction(*action))
			throw;

		return recoverStaleDimensionDoorAction(aiGw, hero, heroPtr, destination);
	}

	return true;
}
}

ExecuteHeroChain::ExecuteHeroChain(const AIPath & path, const CGObjectInstance * obj)
	:ElementarGoal(Goals::EXECUTE_HERO_CHAIN), chainPath(path), closestWayRatio(1)
{
	hero = path.targetHero;
	tile = path.targetTile();
	closestWayRatio = 1;

	if(obj)
	{
		objid = obj->id.getNum();

#if NK2AI_TRACE_LEVEL >= 1
		targetName = obj->getObjectNameTextID() + tile.toString();
#else
		targetName = obj->getTypeName() + tile.toString();
#endif
	}
	else
	{
		targetName = "tile" + tile.toString();
	}
}

bool ExecuteHeroChain::operator==(const ExecuteHeroChain & other) const
{
	return tile == other.tile 
		&& chainPath.targetHero == other.chainPath.targetHero
		&& chainPath.nodes.size() == other.chainPath.nodes.size()
		&& chainPath.chainMask == other.chainPath.chainMask;
}

std::vector<ObjectInstanceID> ExecuteHeroChain::getAffectedObjects() const
{
	std::vector<ObjectInstanceID> affectedObjects = { chainPath.targetHero->id };

	if(objid != -1)
		affectedObjects.push_back(ObjectInstanceID(objid));

	for(auto & node : chainPath.nodes)
	{
		if(node.targetHero)
			affectedObjects.push_back(node.targetHero->id);
	}

	vstd::removeDuplicates(affectedObjects);

	return affectedObjects;
}

bool ExecuteHeroChain::isObjectAffected(ObjectInstanceID id) const
{
	if(chainPath.targetHero->id == id || objid == id.getNum())
		return true;

	for(auto & node : chainPath.nodes)
	{
		if(node.targetHero && node.targetHero->id == id)
			return true;
	}

	return false;
}

void ExecuteHeroChain::accept(AIGateway * aiGw)
{
	logAi->debug("Executing hero chain towards %s. Path %s", targetName, chainPath.toString());

	// paths of a pass are calculated once, so an earlier task of the pass may build the boat of this chain
	// or leave its hero in the town this chain casts Town Portal to
	for(const auto & node : chainPath.nodes)
	{
		if(!node.specialAction || node.specialAction->canAct(aiGw->nullkiller.get(), node))
			continue;

		if(dynamic_cast<const AIPathfinding::BuildBoatAction *>(node.specialAction.get()))
			throw stalePlanException("Shipyard on the path can no longer build a boat.");

		if(dynamic_cast<const AIPathfinding::TownPortalAction *>(node.specialAction.get()))
			throw stalePlanException("Town Portal target on the path is occupied by another hero.");
	}

	aiGw->nullkiller->setActive(chainPath.targetHero, tile);
	aiGw->nullkiller->setTargetObject(objid);
	aiGw->nullkiller->objectClusterizer->reset();

	auto targetObject = aiGw->cc->tryGetObj(static_cast<ObjectInstanceID>(objid));
	// entrances are terminal path nodes, so only the last tile can hold one
	const auto * pathEntrance = findObjectOfType(
		pathTileObjects(aiGw, chainPath.targetTile()),
		Obj::MONOLITH_ONE_WAY_ENTRANCE);
	// a battle or exchange with a hero standing on the entrance does not move the chain hero onto its tile
	const bool targetHeroOnEntrance = pathEntrance && targetObject && targetObject->ID == Obj::HERO
		&& targetObject->visitablePos() == pathEntrance->visitablePos();
	if(pathEntrance
		&& (!targetObject || (targetObject->id != pathEntrance->id && !targetHeroOnEntrance)))
	{
		throw cannotFulfillGoalException(
			"Hero chain would accidentally enter a one-way portal.");
	}

	if(targetObject && targetObject->ID == Obj::MONOLITH_ONE_WAY_ENTRANCE)
	{
		if(!aiGw->nullkiller->memory->reserveOneWayPortal(targetObject->id, chainPath.targetHero->id))
		{
			throw cannotFulfillGoalException(
				"One-way portal is already reserved for another hero.");
		}

		logAi->info(
			"One-way portal intent: probe entrance %d with %s hero %s",
			targetObject->id.getNum(),
			aiGw->nullkiller->heroManager->getHeroRoleOrDefaultInefficient(chainPath.targetHero) == HeroRole::SCOUT ? "scout" : "main",
			chainPath.targetHero->getNameTextID());
	}

	if(chainPath.turn() == 0 && targetObject && targetObject->ID == Obj::TOWN)
	{
		auto relations = aiGw->cc->getPlayerRelations(aiGw->playerID, targetObject->getOwner());

		if(relations == PlayerRelations::ENEMIES)
		{
			aiGw->nullkiller->armyFormation->rearrangeArmyForSiege(
				dynamic_cast<const CGTownInstance *>(targetObject),
				chainPath.targetHero);
		}
	}

	std::set<int> blockedIndexes;

	for(int i = chainPath.nodes.size() - 1; i >= 0; i--)
	{
		auto  * node = &chainPath.nodes[i];

		const CGHeroInstance * hero = node->targetHero;
		HeroPtr heroPtr(hero, aiGw->cc.get());

		if(!heroPtr.isVerified())
		{
			logAi->error("Hero %s was lost. Exit hero chain.", heroPtr.nameOrDefault());

			throw cannotFulfillGoalException("Hero was lost!");
		}

		if(node->parentIndex >= i)
		{
			logAi->error("Invalid parentIndex while executing node " + node->coord.toString());
		}

		if(vstd::contains(blockedIndexes, i))
		{
			blockedIndexes.insert(node->parentIndex);
			aiGw->nullkiller->lockHero(hero, HeroLockedReason::HERO_CHAIN);

			continue;
		}

		logAi->debug("Executing chain node %d. Moving hero %s to %s", i, hero->getNameTextID(), node->coord.toString());

		try
		{
			if(hero->movementPointsRemaining() > 0)
			{
				aiGw->nullkiller->setActive(hero, node->coord);

				// battle or quest visit of a later day is only approached today, like any other node
				const bool isLaterVisit = node->turns > 0 && !node->actionIsBlocked
					&& (dynamic_cast<const AIPathfinding::BattleAction *>(node->specialAction.get())
						|| dynamic_cast<const AIPathfinding::QuestAction *>(node->specialAction.get()));

				if(node->specialAction && !isLaterVisit)
				{
					if(node->actionIsBlocked)
					{
						throw cannotFulfillGoalException("Path is nondeterministic.");
					}

					if(!executeSpecialAction(aiGw, hero, heroPtr, node->coord, node->specialAction))
						return;

					if(!heroPtr.isVerified())
					{
						logAi->error("Hero %s was lost trying to execute special action. Exit hero chain.", heroPtr.nameOrDefault());

						throw cannotFulfillGoalException("Hero was lost!");
					}

					// quest visit changes passability of its object, so live paths beyond it are stale
					if(dynamic_cast<const AIPathfinding::QuestAction *>(node->specialAction.get()))
					{
						logAi->debug(
							"Hero %s visited quest object at %s. Replanning the remaining route.",
							hero->getNameTextID(),
							node->coord.toString());
						return;
					}

					// hero can be already on the target tile after move in specialAction->execute()
					if(node->coord == heroPtr->visitablePos())
						continue;
				}
				else if(!node->specialAction && i > 0 && aiGw->nullkiller->isObjectGraphAllowed())
				{
					auto chainMask = i < chainPath.nodes.size() - 1 ? chainPath.nodes[i + 1].chainMask : node->chainMask;

					for(auto j = i - 1; j >= 0; j--)
					{
						auto & nextNode = chainPath.nodes[j];

						if(nextNode.specialAction || nextNode.chainMask != chainMask)
							break;

						auto targetNode = aiGw->nullkiller->getPathsInfo(hero)->getPathInfo(nextNode.coord);

						if(!targetNode->reachable()
							|| targetNode->getCost() > nextNode.cost)
							break;

						i = j;
						node = &nextNode;

						if(targetNode->action == EPathNodeAction::BATTLE || targetNode->action == EPathNodeAction::TELEPORT_BATTLE)
							break;
					}
				}

				const auto * heroWhirlpool = whirlpoolAt(aiGw, hero->visitablePos());
				const auto * nodeWhirlpool = whirlpoolAt(aiGw, node->coord);
				const bool heroOnPreviousNode = i == chainPath.nodes.size() - 1 || hero->visitablePos() == chainPath.nodes[i + 1].coord;
				const bool heroAlreadyOnNode = i > 0 && hero->visitablePos() == node->coord;
				// unprotected hero lands on a random tile of the exit whirlpool
				const bool landedOnNodeWhirlpool = !heroOnPreviousNode && heroWhirlpool && heroWhirlpool == nodeWhirlpool;

				if(heroAlreadyOnNode || landedOnNodeWhirlpool)
				{
					if(hero->visitablePos() != node->coord)
						logAi->trace("AI exited whirlpool at %s but expected at %s", hero->visitablePos().toString(), node->coord.toString());

					// path may count on garrison of the town or upgrades of the hill fort that hero already stands on
					const auto * visitedObject = vstd::frontOrNull(aiGw->cc->getVisitableObjs(hero->visitablePos()));
					if(heroAlreadyOnNode && visitedObject && visitedObject != hero)
						aiGw->performObjectInteraction(visitedObject, heroPtr);
					continue;
				}

				if(heroWhirlpool && nodeWhirlpool && heroWhirlpool != nodeWhirlpool && heroWhirlpool->channel == nodeWhirlpool->channel)
				{
					if(!heroOnPreviousNode)
						throw stalePlanException("Whirlpool sent hero to an exit other than planned.");

					// unprotected hero can not choose the exit, so his pathfinder does not route through whirlpools:
					// he leaves the one he stands on by visiting it again and the chain continues from where he lands
					if(!CGWhirlpool::isProtected(hero))
					{
						moveHeroToTile(aiGw, hero, hero->visitablePos());
						if(!heroPtr.isVerified())
							throw cannotFulfillGoalException("Hero was lost!");
						continue;
					}
				}

				if(node->turns == 0 && node->coord != hero->visitablePos())
				{
					auto targetNode = aiGw->nullkiller->getPathsInfo(hero)->getPathInfo(node->coord);

					if(targetNode->accessible == EPathAccessibility::NOT_SET
						|| targetNode->accessible == EPathAccessibility::BLOCKED
						|| targetNode->accessible == EPathAccessibility::FLYABLE)
					{
						logAi->debug(
							"Replanning stale hero chain for %s: immediate destination %s is no longer reachable",
							hero->getNameTextID(),
							node->coord.toString());

						throw unreachableTargetException("Hero chain target is no longer reachable.");
					}

					if(targetNode->turns != 0)
					{
						logAi->debug(
							"Stopping stale hero chain for %s: expected immediate move to %s, but live path now takes %d turns with %d MP left",
							hero->getNameTextID(),
							node->coord.toString(),
							static_cast<int>(targetNode->turns),
							hero->movementPointsRemaining());

						throw unreachableTargetException("Hero chain target is no longer reachable this turn.");
					}
				}

				if(hero->movementPointsRemaining())
				{
					try
					{
						const auto movementResult = moveHeroToTile(aiGw, hero, node->coord);
						if(movementResult == HeroMovementResult::COMPLETE)
						{
							if(!heroPtr.isVerified())
								throw cannotFulfillGoalException("Hero was lost!");

							// hero stepped onto a whirlpool and was sent to one of its exits, following nodes continue from there
							if(hero->visitablePos() != node->coord && nodeWhirlpool && whirlpoolAt(aiGw, hero->visitablePos()))
							{
								if(i > 0 && !aiGw->nullkiller->getPathsInfo(hero)->getPathInfo(chainPath.nodes[i - 1].coord)->reachable())
									throw stalePlanException("Whirlpool sent hero to an exit from which the route can not be continued.");
								continue;
							}

							if(hero->visitablePos() != node->coord)
							{
								logAi->debug(
									"Hero %s completed an interaction towards %s without occupying the tile.",
									hero->getNameTextID(),
									node->coord.toString());

								// e.g. quest guard that is still closed or own hero standing on a teleport exit
								if(aiGw->nullkiller->repeatsIdleInteraction(hero, node->coord))
								{
									// army exchange never moves the hero, so a repeated one is not an error
									const auto * occupant = aiGw->cc->getTopObj(node->coord);
									if(occupant && occupant->ID == Obj::HERO && occupant->getOwner() == aiGw->playerID)
										throw unreachableTargetException("Heroes have already met this turn.");

									throw cannotFulfillGoalException("Repeated interaction did not move the hero.");
								}

								// picked up resource or defeated monster no longer blocks an intermediate node, retry it
								if(i > 0 && pathTileObjects(aiGw, node->coord).empty())
								{
									i++;
									continue;
								}

								return;
							}

							continue;
						}

						// a multi-turn node is expected to stop short: lock the hero below and keep its dependants waiting
						const bool stoppedAsPlanned = node->turns > 0
							&& (movementResult == HeroMovementResult::PROGRESSED
								|| aiGw->nullkiller->getPathsInfo(hero)->getPathInfo(node->coord)->reachable());

						if(!stoppedAsPlanned)
						{
							if(movementResult == HeroMovementResult::PROGRESSED)
							{
								logAi->debug(
									"Pausing hero chain for %s: movement towards %s stopped at %s with %d MP left",
									hero->getNameTextID(),
									node->coord.toString(),
									hero->visitablePos().toString(),
									hero->movementPointsRemaining());

								aiGw->nullkiller->lockHero(hero, HeroLockedReason::HERO_CHAIN);
								return;
							}

							logAi->debug(
								"Replanning stale hero chain for %s: no current path to %s",
								hero->getNameTextID(),
								node->coord.toString());

							throw unreachableTargetException("Hero cannot reach hero chain target.");
						}
					}
					catch(const cannotFulfillGoalException &)
					{
						if(!heroPtr.isVerified())
						{
							logAi->error("Hero %s was lost. Exit hero chain.", heroPtr.nameOrDefault());

							throw cannotFulfillGoalException("Hero was lost!");
						}

						throw;
					}
				}
			}

			if(node->coord == hero->visitablePos())
				continue;

			if(node->turns == 0 && !hero->movementPointsRemaining())
			{
				logAi->debug(
					"Pausing hero chain for %s: movement towards %s exhausted at %s",
					hero->getNameTextID(),
					node->coord.toString(),
					hero->visitablePos().toString());
				aiGw->nullkiller->lockHero(hero, HeroLockedReason::HERO_CHAIN);
				return;
			}

			if(node->turns == 0)
			{
				logAi->error(
					"Unable to complete chain. Expected hero %s to arrive to %s but he is at %s",
					hero->getNameTextID(),
					node->coord.toString(),
					hero->visitablePos().toString());

				throw cannotFulfillGoalException("Hero did not reach the expected hero chain destination.");
			}
			
			// no exception means we were not able to reach the tile
			aiGw->nullkiller->lockHero(hero, HeroLockedReason::HERO_CHAIN);
			blockedIndexes.insert(node->parentIndex);
		}
		catch(const goalFulfilledException &)
		{
			if(!heroPtr.isVerified())
			{
				logAi->debug("Hero %s was killed while attempting to reach %s", heroPtr.nameOrDefault(), node->coord.toString());

				throw cannotFulfillGoalException("Hero was lost!");
			}
		}
	}
}

std::string ExecuteHeroChain::toString() const
{
#if NK2AI_TRACE_LEVEL >= 1
	return "ExecuteHeroChain " + targetName + " by " + chainPath.toString();
#else
	return "ExecuteHeroChain " + targetName + " by " + chainPath.targetHero->getNameTextID();
#endif
}

HeroMovementResult ExecuteHeroChain::moveHeroToTile(AIGateway * aiGw, const CGHeroInstance * hero, const int3 & tile)
{
	if(tile == hero->visitablePos())
	{
		// a repeated visit of the object under the hero during the same turn gives nothing new,
		// e.g. one-way monolith with occupied exits, shipyard or seer hut with unfulfilled quest
		if(aiGw->nullkiller->repeatsIdleInteraction(hero, tile))
			throw cannotFulfillGoalException("Hero keeps targeting the tile it stands on.");

		if(aiGw->cc->getVisitableObjs(hero->visitablePos()).size() < 2)
		{
			logAi->warn("Why do I want to move hero %s to tile %s? Already standing on that tile! ", hero->getNameTextID(), tile.toString());
			return HeroMovementResult::COMPLETE;
		}
	}

	return aiGw->moveHeroToTile(tile, HeroPtr(hero, aiGw->cc.get()));
}

}
