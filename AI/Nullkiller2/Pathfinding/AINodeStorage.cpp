/*
* AINodeStorage.cpp, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/
#include "StdInc.h"
#include "AINodeStorage.h"
#include "../Engine/NullkillerSharedState.h"

#include "../../../lib/battle/CombatValue.h"
#include "../../../lib/CCreatureHandler.h"
#include "../../../lib/CPlayerState.h"
#include "../../../lib/IGameSettings.h"
#include "../../../lib/callback/IGameInfoCallback.h"
#include "../../../lib/mapping/CMap.h"
#include "../../../lib/pathfinder/CPathfinder.h"
#include "../../../lib/pathfinder/PathfinderOptions.h"
#include "../../../lib/pathfinder/PathfinderUtil.h"
#include "../../../lib/spells/ISpellMechanics.h"
#include "../../../lib/spells/CSpellHandler.h"
#include "../../../lib/spells/adventure/TownPortalEffect.h"
#include "../Engine/Nullkiller.h"
#include "../AIGateway.h"
#include "../Helpers/DimensionDoorUtils.h"
#include "Actions/DimensionDoorAction.h"
#include "Actions/TownPortalAction.h"
#include "Actions/WhirlpoolAction.h"

#include <limits>

namespace NK2AI
{

const uint64_t FirstActorMask = 1;
const uint64_t MIN_ARMY_STRENGTH_FOR_CHAIN = 5000;
const uint64_t MIN_ARMY_STRENGTH_FOR_NEXT_ACTOR = 1000;
const uint64_t CHAIN_MAX_DEPTH = 4;

const bool DO_NOT_SAVE_TO_COMMITTED_TILES = false;

static bool isWhirlpoolProtected(const ChainActor & actor)
{
	return actor.hero && CGWhirlpool::isProtected(actor.hero, *actor.creatureSet);
}

AIPathNodePool::AIPathNodePool(const int3 sizes, const size_t capacity)
	: sizes(sizes)
	, capacity(capacity)
	, tiles(static_cast<size_t>(sizes.x) * sizes.y * sizes.z)
	, accessibility(tiles.size() * EPathfindingLayer::NUM_LAYERS)
{
}

size_t AIPathNodePool::tileIndex(const int3 & tile) const
{
	return (static_cast<size_t>(tile.z) * sizes.x + tile.x) * sizes.y + tile.y;
}

AIPathNodePool::TileNodes & AIPathNodePool::getCurrentTile(const int3 & tile)
{
	auto & result = tiles[tileIndex(tile)];
	if(result.generation != generation)
	{
		result.nodes.clear();
		result.generation = generation;
	}
	return result;
}

void AIPathNodePool::beginGeneration()
{
	nodes.clear();

	++generation;
	if(generation != 0)
		return;

	for(auto & tile : tiles)
		tile.generation = 0;
	for(auto & info : accessibility)
		info.generation = 0;
	generation = 1;
}

AIPathNodePool::AccessibilityInfo & AIPathNodePool::getAccessibility(const int3 & tile, EPathfindingLayer layer)
{
	return accessibility[tileIndex(tile) * EPathfindingLayer::NUM_LAYERS + layer.getNum()];
}

bool AIPathNodePool::fits(const int3 & mapSize, size_t nodesPerTile) const
{
	return sizes == mapSize && capacity == nodesPerTile;
}

AIPathNode * AIPathNodePool::allocate(const int3 & tile)
{
	auto & tileNodes = getCurrentTile(tile).nodes;
	if(tileNodes.size() >= capacity)
		return nullptr;

	auto allocated = nodes.grow_by(1);
	auto * node = std::addressof(*allocated);
	node->coord = tile;
	node->storageOrder = tileIndex(tile) * capacity + tileNodes.size();
	tileNodes.push_back(node);

	return node;
}

const AIPathNodePool::NodeList & AIPathNodePool::get(const int3 & tile) const
{
	static const NodeList empty;
	const auto & result = tiles[tileIndex(tile)];
	return result.generation == generation ? result.nodes : empty;
}

uint64_t AIPathNodePool::nextStorageOrder(const int3 & tile, const size_t offset) const
{
	return tileIndex(tile) * capacity + get(tile).size() + offset;
}

void AIPathNode::addSpecialAction(std::shared_ptr<const SpecialAction> action)
{
	if(!specialAction)
	{
		specialAction = action;
	}
	else
	{
		auto parts = specialAction->getParts();

		if(parts.empty())
		{
			parts.push_back(specialAction);
		}

		parts.push_back(action);

		specialAction = std::make_shared<CompositeAction>(parts);
	}
}

int AINodeStorage::getBucketCount() const
{
	return aiNk->settings->getPathfinderBucketsCount();
}

int AINodeStorage::getBucketSize() const
{
	return aiNk->settings->getPathfinderBucketSize();
}

AINodeStorage::AINodeStorage(Nullkiller * aiNk, const int3 & sizes)
	: sizes(sizes)
	, aiNk(aiNk)
	, nodes(aiNk->sharedState->getNodePool(sizes, aiNk->settings->getPathfinderBucketSize() * aiNk->settings->getPathfinderBucketsCount()))
{
}

AINodeStorage::~AINodeStorage() = default;

void AINodeStorage::initialize(const PathfinderOptions & options, const IGameInfoCallback & gameInfo)
{
	if(heroChainPass != EHeroChainPass::INITIAL)
		return;

	heroChain.clear();
	nodes->beginGeneration();

	this->gameInfo = &gameInfo;
	playerTeam = gameInfo.getPlayerTeam(aiNk->playerID);
	useFlying = options.useFlying;
	useWaterWalking = options.useWaterWalking;
}

EPathAccessibility AINodeStorage::getAccessibility(
	const int3 & pos,
	const EPathfindingLayer layer) const
{
	auto & info = nodes->getAccessibility(pos, layer);
	if(info.generation == nodes->getGeneration())
		return info.value;

	const TerrainTile * tile = gameInfo->getTile(pos);
	const TerrainType * terrain = tile->getTerrain();
	info.value = EPathAccessibility::NOT_SET;

	if(terrain->isPassable())
	{
		const bool isWater = terrain->isWater();
		if(!((layer == ELayer::LAND && isWater)
			|| (layer == ELayer::SAIL && !isWater)
			|| (layer == ELayer::AIR && !useFlying)
			|| (layer == ELayer::WATER && (!isWater || !useWaterWalking))))
		{
			switch(layer.toEnum())
			{
			case ELayer::LAND:
				info.value = PathfinderUtil::evaluateAccessibility<ELayer::LAND>(
					pos, *tile, playerTeam->fogOfWarMap, playerID, *gameInfo);
				break;
			case ELayer::SAIL:
				info.value = PathfinderUtil::evaluateAccessibility<ELayer::SAIL>(
					pos, *tile, playerTeam->fogOfWarMap, playerID, *gameInfo);
				break;
			case ELayer::WATER:
				info.value = PathfinderUtil::evaluateAccessibility<ELayer::WATER>(
					pos, *tile, playerTeam->fogOfWarMap, playerID, *gameInfo);
				break;
			case ELayer::AIR:
				info.value = PathfinderUtil::evaluateAccessibility<ELayer::AIR>(
					pos, *tile, playerTeam->fogOfWarMap, playerID, *gameInfo);
				break;
			default:
				break;
			}
		}
	}

	info.generation = nodes->getGeneration();
	return info.value;
}

void AINodeStorage::clear()
{
	actors.clear();
	committedTiles.clear();
	dimensionDoorCapabilities.clear();
	dimensionDoorLandings.clear();
	heroChainPass = EHeroChainPass::INITIAL;
	heroChainTurn = 0;
	heroChainMaxTurns = 1;
	turnDistanceLimit[HeroRole::MAIN] = PathfinderSettings::MaxTurnDistanceLimit;;
	turnDistanceLimit[HeroRole::SCOUT] = PathfinderSettings::MaxTurnDistanceLimit;;
}

bool AINodeStorage::isSpellLevelBlockedAt(const CGHeroInstance * hero, const spells::Spell * spell, const int3 & tile) const
{
	return hero->isSpellLevelBlockedOn(spell, aiNk->cc->getSpecialTerrain(tile));
}

std::optional<AIPathNode *> AINodeStorage::getOrCreateNode(
	const int3 & pos,
	const EPathfindingLayer layer,
	const ChainActor * actor)
{
	// Modified to 1 bucket because properly load balancing multiple buckets is not worth. Backwards compatible
	const int total = aiNk->settings->getPathfinderBucketSize() * aiNk->settings->getPathfinderBucketsCount();

	if(blocked(pos, layer))
	{
		return std::nullopt;
	}

	const auto & chains = nodes->get(pos);
	for(AIPathNode * node : chains)
	{
		if(node->actor == actor && node->layer == layer)
			return node;
	}

	if(chains.size() >= total)
	{
		aiNk->pathfinderTurnStorageMisses.fetch_add(1);
		return std::nullopt;
	}

	AIPathNode * node = nodes->allocate(pos);
	if(!node)
	{
		aiNk->pathfinderTurnStorageMisses.fetch_add(1);
		return std::nullopt;
	}

	node->reset(layer, getAccessibility(pos, layer));
	node->version = nodes->getGeneration();
	node->actor = actor;
	return node;

}

std::vector<CGPathNode *> AINodeStorage::getInitialNodes()
{
	if(heroChainPass)
	{
		if(heroChainTurn == 0)
			calculateTownPortalTeleportations(heroChain);

		return heroChain;
	}

	std::vector<CGPathNode *> initialNodes;

	for(const auto & actorPtr : actors)
	{
		const ChainActor * actor = actorPtr.get();

		auto allocated = getOrCreateNode(actor->initialPosition, actor->layer, actor);
		if(!allocated)
		{
#if NK2AI_PATHFINDER_TRACE_LEVEL >= 1
			logAi->warn(
				"P:Step0 AINodeStorage::getInitialNodes Failed to allocate node at %s[%d]",
				actor->initialPosition.toString(),
				static_cast<int32_t>(actor->layer));
#endif
			continue;
		}

		AIPathNode * initialNode = allocated.value();
		initialNode->queued = false;
		initialNode->turns = actor->initialTurn;
		initialNode->moveRemains = actor->initialMovement;
		initialNode->danger = 0;
		initialNode->setCost(actor->initialTurn);
		initialNode->action = EPathNodeAction::NORMAL;

		if(actor->isMovable)
		{
			initialNodes.push_back(initialNode);
		}
		else
		{
			initialNode->locked = true;
		}
	}

	if(heroChainTurn == 0)
		calculateTownPortalTeleportations(initialNodes);

	return initialNodes;
}

void AINodeStorage::commit(CDestinationNodeInfo & destination, const PathNodeInfo & source)
{
	const AIPathNode * srcNode = getAINode(source.node);

	updateAINode(destination.node, [&](AIPathNode * dstNode)
	{
		// special transitions attach their action to an uncommitted node, teleports attach theirs in calculateTeleportations,
		// so any other action on a committed node belongs to the transition being replaced
		const bool isTeleport = destination.action == EPathNodeAction::TELEPORT_NORMAL
			|| destination.action == EPathNodeAction::TELEPORT_BLOCKING_VISIT
			|| destination.action == EPathNodeAction::TELEPORT_BATTLE;

		if(dstNode->action != EPathNodeAction::UNKNOWN && !isTeleport)
			dstNode->specialAction.reset();

		commit(dstNode, srcNode, destination.action, destination.turn, destination.movementLeft, destination.cost);

		// units are taken once, by stepping onto the whirlpool or by visiting the one the hero stands on;
		// unprotected hero is sent to a random exit, so the route is executed up to the whirlpool and continued from where he lands
		const bool entersUnprotectedWhirlpool = destination.nodeObject
			&& destination.nodeObject->ID == Obj::WHIRLPOOL
			&& (!isTeleport || source.isInitialPosition)
			&& !isWhirlpoolProtected(*dstNode->actor);

		// last SAIL node must stay in the path, its tile is checked in LayerTransitionRule
		const bool leavesBoat = destination.action == EPathNodeAction::DISEMBARK;

		if(srcNode->specialAction
			|| srcNode->chainOther
			|| leavesBoat
			|| entersUnprotectedWhirlpool)
		{
			// there is some action on source tile which should be performed before we can bypass it
			dstNode->theNodeBefore = source.node;

			if(entersUnprotectedWhirlpool)
			{
				const auto & weakest = vstd::minElementByFun(dstNode->actor->creatureSet->Slots(), [](const auto & pair) -> int
					{
						return pair.second->getCount() * LIBRARY->creh->getCombatValue().getAIValue(pair.second->getCreatureID().toCreature());
					});

				if(dstNode->actor->creatureSet->getFreeSlots().size())
					dstNode->armyLoss += LIBRARY->creh->getCombatValue().getAIValue(weakest->second->getCreatureID().toCreature());
				else
					dstNode->armyLoss += (weakest->second->getCount() + 1) / 2 * LIBRARY->creh->getCombatValue().getAIValue(weakest->second->getCreatureID().toCreature());

				dstNode->specialAction = AIPathfinding::WhirlpoolAction::instance;
			}
		}

		if(dstNode->specialAction && dstNode->actor)
		{
			dstNode->specialAction->applyOnDestination(dstNode->actor->hero, destination, source, dstNode, srcNode);
		}
	});
}

void AINodeStorage::commit(
	AIPathNode * destination,
	const AIPathNode * source,
	EPathNodeAction action,
	int turn,
	int movementLeft,
	float cost,
	bool saveToCommitted)
{
	destination->action = action;
	destination->setCost(cost);
	destination->moveRemains = movementLeft;
	destination->turns = turn;
	destination->armyLoss = source->armyLoss;
	destination->manaCost = source->manaCost;
	destination->dimensionDoorCasts = destination->turns == source->turns ? source->dimensionDoorCasts : 0;
	destination->danger = source->danger;
	destination->theNodeBefore = source->theNodeBefore;
	destination->chainOther = nullptr;

#if NK2AI_PATHFINDER_TRACE_LEVEL >= 2
	logAi->trace(
		"Committed %s -> %s, layer: %d, cost: %f, turn: %s, mp: %d, hero: %s, mask: %x, army: %lld",
		source->coord.toString(),
		destination->coord.toString(),
		destination->layer,
		destination->getCost(),
		std::to_string(destination->turns),
		destination->moveRemains,
		destination->actor->toString(),
		destination->actor->chainMask,
		destination->actor->armyValue);
#endif

	if(saveToCommitted && destination->turns <= heroChainTurn)
	{
		committedTiles.insert(destination->coord);
	}

	destination->dayFlags = destination->turns == source->turns ? source->dayFlags : DayFlags::NONE;
}

void AINodeStorage::calculateNeighbours(
	std::vector<CGPathNode *> & result,
	const PathNodeInfo & source,
	EPathfindingLayer layer,
	const PathfinderConfig * pathfinderConfig,
	const CPathfinderHelper * pathfinderHelper)
{
	NeighbourTilesVector accessibleNeighbourTiles;

	result.clear();
	pathfinderHelper->calculateNeighbourTiles(accessibleNeighbourTiles, source);

	const AIPathNode * srcNode = getAINode(source.node);

	for(auto & neighbour : accessibleNeighbourTiles)
	{
		if(getAccessibility(neighbour, layer) == EPathAccessibility::NOT_SET)
		{
#if NK2AI_PATHFINDER_TRACE_LEVEL >= 2
			logAi->trace(
				"AINodeStorage::calculateNeighbours Node %s rejected for %s, layer %d because of inaccessibility",
				neighbour.toString(),
				source.coord.toString(),
				static_cast<int32_t>(layer));
#endif
			continue;
		}

		auto nextNode = getOrCreateNode(neighbour, layer, srcNode->actor);
		if(!nextNode)
		{
#if NK2AI_PATHFINDER_TRACE_LEVEL >= 2 // Suuuuper noisy, leave on 2
			logAi->warn(
				"P:Step1 AINodeStorage::calculateNeighbours Failed to allocate node at %s[%d]",
				neighbour.toString(),
				static_cast<int32_t>(layer));
#endif
			continue;
		}

#if NK2AI_PATHFINDER_TRACE_LEVEL >= 2
		logAi->trace(
			"AINodeStorage::calculateNeighbours Node %s added to neighbors of %s, layer %d",
			neighbour.toString(),
			source.coord.toString(),
			static_cast<int32_t>(layer));
#endif

		result.push_back(nextNode.value());
	}
}

constexpr std::array phisycalLayers = {EPathfindingLayer::LAND, EPathfindingLayer::SAIL};

bool AINodeStorage::increaseHeroChainTurnLimit()
{
	if(heroChainTurn >= heroChainMaxTurns)
		return false;

	heroChainTurn++;
	committedTiles.clear();

	for(auto layer : phisycalLayers)
	{
		foreach_visible_tile_pos(*aiNk->cc, [&](const int3 & pos)
		{
			iterateValidNodesUntil(pos, layer, [&](AIPathNode & node)
				{
					if(node.turns <= heroChainTurn && node.action != EPathNodeAction::UNKNOWN)
					{
						committedTiles.insert(pos);
						return true;
					}

					return false;
				});
		});
	}

	return true;
}

bool AINodeStorage::calculateHeroChainFinal()
{
	heroChainPass = EHeroChainPass::FINAL;
	heroChain.resize(0);

	for(auto layer : phisycalLayers)
	{
		foreach_visible_tile_pos(*aiNk->cc, [&](const int3 & pos)
		{
			iterateValidNodes(pos, layer, [&](AIPathNode & node)
				{
					if(node.turns > heroChainTurn
						&& !node.locked
						&& node.action != EPathNodeAction::UNKNOWN
						&& node.actor->actorExchangeCount > 1
						&& !hasBetterChain(&node, node))
					{
						heroChain.push_back(&node);
					}
				});
		});
	}

	return heroChain.size();
}

class HeroChainCalculationTask
{
private:
	AINodeStorage & storage;
	std::vector<AIPathNode *> existingChains;
	std::vector<ExchangeCandidate> newChains;
	uint64_t chainMask;
	int heroChainTurn;
	std::vector<CGPathNode *> heroChain;
	const std::vector<int3> & tiles;

public:
	HeroChainCalculationTask(AINodeStorage & storage, const std::vector<int3> & tiles, const uint64_t chainMask, const int heroChainTurn)
		: storage(storage), chainMask(chainMask), heroChainTurn(heroChainTurn), tiles(tiles)
	{
		existingChains.reserve(storage.getBucketCount() * storage.getBucketSize());
		newChains.reserve(storage.getBucketCount() * storage.getBucketSize());
	}

	void execute(const tbb::blocked_range<size_t> & r)
	{
		std::minstd_rand randomEngine;

		for(int i = r.begin(); i != r.end(); i++)
		{
			auto & pos = tiles[i];

			for(auto layer : phisycalLayers)
			{
				existingChains.clear();
				storage.iterateValidNodes(
					pos,
					layer,
					[this](AIPathNode & node)
					{
						if(node.turns <= heroChainTurn && node.action != EPathNodeAction::UNKNOWN)
							existingChains.push_back(&node);
					}
				);

				if(existingChains.empty())
					continue;

				newChains.clear();
				std::shuffle(existingChains.begin(), existingChains.end(), randomEngine);
				for(AIPathNode * node : existingChains)
				{
					if(node->actor->isMovable)
					{
						calculateHeroChain(node, existingChains, newChains);
					}
				}

				cleanupInefectiveChains(newChains);
				addHeroChain(newChains);
			}
		}
	}

	void calculateHeroChain(
		AIPathNode * srcNode,
		const std::vector<AIPathNode *> & variants,
		std::vector<ExchangeCandidate> & result);

	void calculateHeroChain(
		AIPathNode * carrier,
		AIPathNode * other,
		std::vector<ExchangeCandidate> & result);

	void cleanupInefectiveChains(std::vector<ExchangeCandidate> & result) const;
	void addHeroChain(const std::vector<ExchangeCandidate> & result);

	ExchangeCandidate calculateExchange(
		ChainActor * exchangeActor,
		AIPathNode * carrierParentNode,
		AIPathNode * otherParentNode) const;

	void flushResult(std::vector<CGPathNode *> & result)
	{
		vstd::concatenate(result, heroChain);
	}
};

bool AINodeStorage::calculateHeroChain()
{
	heroChainPass = EHeroChainPass::CHAIN;
	heroChain.clear();

	const std::vector<int3> tiles(committedTiles.begin(), committedTiles.end());
	constexpr size_t chunkSize = 1024;
	const size_t chunkCount = (tiles.size() + chunkSize - 1) / chunkSize;
	std::vector<std::vector<CGPathNode *>> results(chunkCount);
	logAi->trace("AINodeStorage::calculateHeroChain for %zu items in %zu chunks", tiles.size(), chunkCount);

	tbb::parallel_for(
		tbb::blocked_range<size_t>(0, chunkCount),
		[&](const tbb::blocked_range<size_t> & chunkRange)
		{
			for(size_t chunk = chunkRange.begin(); chunk != chunkRange.end(); ++chunk)
			{
				const size_t begin = chunk * chunkSize;
				const size_t end = std::min(tiles.size(), begin + chunkSize);
				HeroChainCalculationTask task(*this, tiles, chainMask, heroChainTurn);
				task.execute(tbb::blocked_range<size_t>(begin, end));
				task.flushResult(results[chunk]);
			}
		}
	);

	for(const auto & result : results)
		vstd::concatenate(heroChain, result);

	committedTiles.clear();
	return !heroChain.empty();
}

bool AINodeStorage::selectFirstActor()
{
	if(actors.empty())
		return false;

	auto strongest = *vstd::maxElementByFun(actors, [](std::shared_ptr<ChainActor> actor) -> uint64_t
	{
		return actor->armyValue;
	});

	chainMask = strongest->chainMask;
	committedTilesInitial = committedTiles;

	return true;
}

bool AINodeStorage::selectNextActor()
{
	auto currentActor = std::find_if(actors.begin(), actors.end(), [&](std::shared_ptr<ChainActor> actor)-> bool
	{
		return actor->chainMask == chainMask;
	});

	auto nextActor = actors.end();

	for(auto actor = actors.begin(); actor != actors.end(); actor++)
	{
		if(actor->get()->armyValue > currentActor->get()->armyValue
			|| (actor->get()->armyValue == currentActor->get()->armyValue && actor <= currentActor))
		{
			continue;
		}

		if(nextActor == actors.end()
			|| actor->get()->armyValue > nextActor->get()->armyValue)
		{
			nextActor = actor;
		}
	}

	if(nextActor != actors.end())
	{
		if(nextActor->get()->armyValue < MIN_ARMY_STRENGTH_FOR_NEXT_ACTOR)
			return false;

		chainMask = nextActor->get()->chainMask;
		committedTiles = committedTilesInitial;

		return true;
	}

	return false;
}

uint64_t evaluateArmyLossValue(uint64_t armyValue, uint64_t danger, double fightingStrength)
{
	if(danger == 0)
		return 0;

	if(armyValue == 0)
		return std::numeric_limits<uint64_t>::max();

	const double normalizedFightingStrength = normalizeHeroStrength(fightingStrength);
	const double ratio = static_cast<double>(danger) / (static_cast<double>(armyValue) * normalizedFightingStrength);
	const double loss = static_cast<double>(armyValue) * ratio * ratio;

	if(!std::isfinite(loss) || loss >= static_cast<double>(std::numeric_limits<uint64_t>::max()))
		return std::numeric_limits<uint64_t>::max();

	return static_cast<uint64_t>(loss);
}

uint64_t AINodeStorage::evaluateArmyLoss(const CGHeroInstance * hero, uint64_t armyValue, uint64_t danger) const
{
	return evaluateArmyLossValue(armyValue, danger, aiNk->heroManager->getFightingStrengthCached(hero));
}

void HeroChainCalculationTask::cleanupInefectiveChains(std::vector<ExchangeCandidate> & result) const
{
	vstd::erase_if(result, [&](const ExchangeCandidate & chainInfo) -> bool
	{
		auto isNotEffective = storage.hasBetterChain(chainInfo.carrierParent, chainInfo)
			|| storage.hasBetterChain(chainInfo.carrierParent, chainInfo, result);

#if NK2AI_PATHFINDER_TRACE_LEVEL >= 2
		if(isNotEffective)
		{
			logAi->trace(
				"Skip exchange %s[%x] -> %s[%x] at %s is inefficient",
				chainInfo.otherParent->actor->toString(),
				chainInfo.otherParent->actor->chainMask,
				chainInfo.carrierParent->actor->toString(),
				chainInfo.carrierParent->actor->chainMask,
				chainInfo.carrierParent->coord.toString());
		}
#endif

		return isNotEffective;
	});
}

void HeroChainCalculationTask::calculateHeroChain(
	AIPathNode * srcNode,
	const std::vector<AIPathNode *> & variants,
	std::vector<ExchangeCandidate> & result)
{
	for(AIPathNode * node : variants)
	{
		if(node == srcNode || !node->actor || !storage.isCurrentNode(node))
			continue;

		if((node->actor->chainMask & chainMask) == 0 && (srcNode->actor->chainMask & chainMask) == 0)
			continue;

		if(node->actor->actorExchangeCount + srcNode->actor->actorExchangeCount > CHAIN_MAX_DEPTH)
			continue;

		if(node->action == EPathNodeAction::BATTLE
			|| node->action == EPathNodeAction::TELEPORT_BATTLE
			|| node->action == EPathNodeAction::TELEPORT_NORMAL
			|| node->action == EPathNodeAction::DISEMBARK
			|| node->action == EPathNodeAction::TELEPORT_BLOCKING_VISIT)
		{
			continue;
		}

		// tile is occupied by the carrier until the exchange, so a boat can not be summoned or built here
		if(node->action == EPathNodeAction::EMBARK && node->specialAction)
			continue;

		if(node->turns > heroChainTurn
			|| (node->action == EPathNodeAction::UNKNOWN && node->actor->hero)
			|| (node->actor->chainMask & srcNode->actor->chainMask) != 0)
		{
#if NK2AI_PATHFINDER_TRACE_LEVEL >= 2
			logAi->trace(
				"Skip exchange %s[%x] -> %s[%x] at %s because of %s",
				node->actor->toString(),
				node->actor->chainMask,
				srcNode->actor->toString(),
				srcNode->actor->chainMask,
				srcNode->coord.toString(),
				(node->turns > heroChainTurn
					? "turn limit"
					: (node->action == EPathNodeAction::UNKNOWN && node->actor->hero)
						? "action unknown"
						: "chain mask"));
#endif
			continue;
		}

#if NK2AI_PATHFINDER_TRACE_LEVEL >= 2
		logAi->trace(
			"Thy exchange %s[%x] -> %s[%x] at %s",
			node->actor->toString(),
			node->actor->chainMask,
			srcNode->actor->toString(),
			srcNode->actor->chainMask,
			srcNode->coord.toString());
#endif

		calculateHeroChain(srcNode, node, result);
	}
}

void HeroChainCalculationTask::calculateHeroChain(
	AIPathNode * carrier,
	AIPathNode * other,
	std::vector<ExchangeCandidate> & result)
{
	if(carrier->armyLoss < carrier->actor->armyValue
		&& (carrier->action != EPathNodeAction::BATTLE || (carrier->actor->allowBattle && carrier->specialAction))
		&& carrier->action != EPathNodeAction::BLOCKING_VISIT
		&& (other->armyLoss == 0 || other->armyLoss < other->actor->armyValue))
	{
#if NK2AI_PATHFINDER_TRACE_LEVEL >= 2
		logAi->trace(
			"Exchange allowed %s[%x] -> %s[%x] at %s",
			other->actor->toString(),
			other->actor->chainMask,
			carrier->actor->toString(),
			carrier->actor->chainMask,
			carrier->coord.toString());
#endif

		if(other->actor->isMovable)
		{
			bool hasLessMp = carrier->turns > other->turns || (carrier->turns == other->turns && carrier->moveRemains < other->moveRemains);
			const auto * carrierHero = carrier->actor->hero;
			const auto * otherHero = other->actor->hero;
			bool hasLowerLevel = std::tie(carrierHero->level, carrierHero->exp) < std::tie(otherHero->level, otherHero->exp);

			if(hasLessMp && hasLowerLevel)
			{
#if NK2AI_PATHFINDER_TRACE_LEVEL >= 2
				logAi->trace("Exchange at %s is inefficient. Blocked.", carrier->coord.toString());
#endif
				return;
			}
		}

		const auto exchangeResult = carrier->actor->tryExchangeNoLock(other->actor);
		if(exchangeResult.lockAcquired)
		{
			if (exchangeResult.actor)
			{
				if(exchangeResult.actor->hero != carrier->actor->hero)
				{
#if NK2AI_PATHFINDER_TRACE_LEVEL >= 1
					logAi->trace(
		"HeroChainCalculationTask::calculateHeroChain exchange direction mismatch: result=%s, carrier=%s, other=%s",
						exchangeResult.actor->toString(),
					carrier->actor->toString(),
					other->actor->toString());
#endif
					return;
				}
				auto candidate = calculateExchange(exchangeResult.actor, carrier, other);
				candidate.storageOrder = storage.nextStorageOrder(candidate.coord, result.size());
				result.push_back(std::move(candidate));
			}
			return;
		}
	}
}

void HeroChainCalculationTask::addHeroChain(const std::vector<ExchangeCandidate> & result)
{
	for(const ExchangeCandidate & chainInfo : result)
	{
		auto carrier = chainInfo.carrierParent;
		auto newActor = chainInfo.actor;
		auto other = chainInfo.otherParent;
		auto chainNodeOptional = storage.getOrCreateNode(carrier->coord, carrier->layer, newActor);

		if(!chainNodeOptional)
		{
#if NK2AI_PATHFINDER_TRACE_LEVEL >= 2 // Suuuuper noisy, leave on 2
			logAi->warn(
				"P:Step4 HeroChainCalculationTask::addHeroChain Failed to allocate node at %s[%d]",
				carrier->coord.toString(),
				static_cast<int32_t>(carrier->layer));
#endif
			continue;
		}

		auto * const exchangeNode = chainNodeOptional.value();
		if(exchangeNode->action != EPathNodeAction::UNKNOWN)
		{
#if NK2AI_PATHFINDER_TRACE_LEVEL >= 2
			logAi->trace(
				"HeroChainCalculationTask::addHeroChain Skip exchange %s[%x] -> %s[%x] at %s because node is in use",
				other->actor->toString(),
				other->actor->chainMask,
				carrier->actor->toString(),
				carrier->actor->chainMask,
				carrier->coord.toString());
#endif
			continue;
		}

		if(exchangeNode->turns != 0xFF && exchangeNode->getCost() < chainInfo.getCost())
		{
#if NK2AI_PATHFINDER_TRACE_LEVEL >= 2
			logAi->trace(
				"HeroChainCalculationTask::addHeroChain Skip exchange %s[%x] -> %s[%x] at %s because not effective enough. %f < %f",
				other->actor->toString(),
				other->actor->chainMask,
				carrier->actor->toString(),
				carrier->actor->chainMask,
				carrier->coord.toString(),
				exchangeNode->getCost(),
				chainInfo.getCost());
#endif
			continue;
		}

		storage.commit(
			exchangeNode,
			carrier,
			carrier->action,
			chainInfo.turns,
			chainInfo.moveRemains,
			chainInfo.getCost(),
			DO_NOT_SAVE_TO_COMMITTED_TILES);

		if(carrier->specialAction || carrier->chainOther)
		{
			// there is some action on source tile which should be performed before we can bypass it
			exchangeNode->theNodeBefore = carrier;
		}

		if(exchangeNode->actor->actorAction)
		{
			exchangeNode->theNodeBefore = carrier;
			exchangeNode->addSpecialAction(exchangeNode->actor->actorAction);
		}

		exchangeNode->chainOther = other;
		exchangeNode->armyLoss = chainInfo.armyLoss;

#if NK2AI_PATHFINDER_TRACE_LEVEL >= 2
		logAi->trace(
			"HeroChainCalculationTask::addHeroChain Chain accepted at %s %s -> %s, mask %x, cost %f, turn: %s, mp: %d, army %i",
			exchangeNode->coord.toString(),
			other->actor->toString(),
			exchangeNode->actor->toString(),
			exchangeNode->actor->chainMask,
			exchangeNode->getCost(),
			std::to_string(exchangeNode->turns),
			exchangeNode->moveRemains,
			exchangeNode->actor->armyValue);
#endif
		heroChain.push_back(exchangeNode);
	}
}

ExchangeCandidate HeroChainCalculationTask::calculateExchange(
	ChainActor * exchangeActor,
	AIPathNode * carrierParentNode,
	AIPathNode * otherParentNode) const
{
	ExchangeCandidate candidate;

	candidate.layer = carrierParentNode->layer;
	candidate.coord = carrierParentNode->coord;
	candidate.carrierParent = carrierParentNode;
	candidate.otherParent = otherParentNode;
	candidate.actor = exchangeActor;
	candidate.armyLoss = carrierParentNode->armyLoss + otherParentNode->armyLoss;
	candidate.turns = carrierParentNode->turns;
	candidate.setCost(carrierParentNode->getCost() + otherParentNode->getCost() / 1000.0);
	candidate.moveRemains = carrierParentNode->moveRemains;
	candidate.danger = carrierParentNode->danger;
	candidate.version = carrierParentNode->version;

	if(carrierParentNode->turns < otherParentNode->turns)
	{
		int moveRemains = exchangeActor->maxMovePoints(carrierParentNode->layer);
		float waitingCost = otherParentNode->turns - carrierParentNode->turns - 1
			+ carrierParentNode->moveRemains / (float)moveRemains;

		candidate.turns = otherParentNode->turns;
		candidate.setCost(candidate.getCost() + waitingCost);
		candidate.moveRemains = moveRemains;
	}

	return candidate;
}

const std::set<const CGHeroInstance *> AINodeStorage::getAllHeroes() const
{
	std::set<const CGHeroInstance *> heroes;

	for(auto actor : actors)
	{
		if(actor->hero)
			heroes.insert(actor->hero);
	}

	return heroes;
}

bool AINodeStorage::isDistanceLimitReached(const PathNodeInfo & source, CDestinationNodeInfo & destination) const
{
	if(heroChainPass == EHeroChainPass::CHAIN && destination.node->turns > heroChainTurn)
	{
		return true;
	}

	auto aiNode = getAINode(destination.node);

	if(heroChainPass != EHeroChainPass::CHAIN
		&& destination.node->turns > turnDistanceLimit[aiNode->actor->heroRole])
	{
		return true;
	}

	return false;
}

void AINodeStorage::setHeroes(HeroMap<HeroRole> heroes)
{
	playerID = aiNk->playerID;

	for(auto & hero : heroes)
	{
		// do not allow our own heroes in garrison to act on map
		if(hero.first->getOwner() == aiNk->playerID
			&& hero.first->isGarrisoned()
			&& (aiNk->isHeroLocked(hero.first) || aiNk->heroManager->heroCapReached(false)))
		{
			continue;
		}

		uint64_t mask = FirstActorMask << actors.size();
		auto actor = std::make_shared<HeroActor>(hero.first, hero.second, mask, aiNk);

		if(actor->hero->tempOwner != aiNk->playerID)
		{
			actor->initialMovement = actor->hero->movementPointsLimit();
		}

		playerID = actor->hero->tempOwner;

		// filled here, before paths are checked in parallel, which only reads it
		getDimensionDoorCapabilities(actor->hero);
		actors.push_back(actor);
	}
}

void AINodeStorage::setTownsAndDwellings(
	const std::vector<const CGTownInstance *> & towns,
	const std::set<const CGObjectInstance *> & visitableObjs)
{
	for(auto town : towns)
	{
		uint64_t mask = FirstActorMask << actors.size();

		// TODO: investigate logix of second condition || ai->nullkiller->getHeroLockedReason(town->getGarrisonHero()) != HeroLockedReason::DEFENCE
		// check defence imrove
		if(!town->getGarrisonHero())
		{
			actors.push_back(std::make_shared<TownGarrisonActor>(town, mask));
		}
	}

	/*auto dayOfWeek = cb->getCalendar().getDayOfWeek();
	auto waitForGrowth = dayOfWeek > 4;*/

	for(auto obj: visitableObjs)
	{
		if(obj->ID == Obj::HILL_FORT)
		{
			uint64_t mask = FirstActorMask << actors.size();

			actors.push_back(std::make_shared<HillFortActor>(obj, mask));
		}
		/*const CGDwelling * dwelling = dynamic_cast<const CGDwelling *>(obj);

		if(dwelling)
		{
			uint64_t mask = 1 << actors.size();
			auto dwellingActor = std::make_shared<DwellingActor>(dwelling, mask, false, dayOfWeek);

			if(dwellingActor->creatureSet->estimateCombatValue())
			{
				actors.push_back(dwellingActor);
			}

			if(waitForGrowth)
			{
				mask = 1 << actors.size();
				dwellingActor = std::make_shared<DwellingActor>(dwelling, mask, waitForGrowth, dayOfWeek);

				if(dwellingActor->creatureSet->estimateCombatValue())
				{
					actors.push_back(dwellingActor);
				}
			}
		}*/
	}
}

std::vector<CGPathNode *> AINodeStorage::calculateTeleportations(
	const PathNodeInfo & source,
	const PathfinderConfig * pathfinderConfig,
	const CPathfinderHelper * pathfinderHelper)
{
	std::vector<CGPathNode *> neighbours;
	auto srcNode = getAINode(source.node);

	calculateObjectTeleportations(neighbours, source, pathfinderHelper, srcNode);

	if(canCalculateDimensionDoorTeleportations(source, pathfinderConfig, srcNode))
		calculateDimensionDoorTeleportations(neighbours, source, pathfinderHelper, srcNode);

	return neighbours;
}

void AINodeStorage::calculateObjectTeleportations(
	std::vector<CGPathNode *> & neighbours,
	const PathNodeInfo & source,
	const CPathfinderHelper * pathfinderHelper,
	const AIPathNode * srcNode)
{
	if(!source.isNodeObjectVisitable())
		return;

	// unprotected hero is sent to a random exit, so a route through a whirlpool is only known with a single exit whirlpool
	if(const auto * whirlpool = dynamic_cast<const CGWhirlpool *>(source.nodeObject);
		whirlpool && !isWhirlpoolProtected(*srcNode->actor) && whirlpool->getAllExits(true).size() > 1)
	{
		return;
	}

	auto accessibleExits = pathfinderHelper->getTeleportExits(source);

	for(auto & neighbour : accessibleExits)
	{
		std::optional<AIPathNode *> node = getOrCreateNode(neighbour, source.node->layer, srcNode->actor);
		if(!node)
		{
#if NK2AI_PATHFINDER_TRACE_LEVEL >= 1
			logAi->warn(
				"P:Step3 AINodeStorage::calculateTeleportations Failed to allocate node at %s[%d]",
				neighbour.toString(),
				static_cast<int32_t>(source.node->layer));
#endif
			continue;
		}

		neighbours.push_back(node.value());
	}
}

bool AINodeStorage::canCalculateDimensionDoorTeleportations(
	const PathNodeInfo & source,
	const PathfinderConfig * pathfinderConfig,
	const AIPathNode * srcNode) const
{
	return pathfinderConfig->options.canUseCast
		&& pathfinderConfig->options.useDimensionDoor
		&& srcNode->actor
		&& srcNode->actor->hero
		&& srcNode->actor->castActor
		&& source.node->layer != EPathfindingLayer::AIR;
}

void AINodeStorage::calculateDimensionDoorTeleportations(
	std::vector<CGPathNode *> & neighbours,
	const PathNodeInfo & source,
	const CPathfinderHelper * pathfinderHelper,
	const AIPathNode * srcNode)
{
	const auto * hero = srcNode->actor->hero;

	for(const auto & capability : getDimensionDoorCapabilities(hero))
	{
		auto plan = getDimensionDoorSpellPlan(source, pathfinderHelper, srcNode, hero, capability);

		if(!plan)
			continue;

		calculateDimensionDoorTeleportationsForSpell(neighbours, source, srcNode, *plan);
	}
}

const std::vector<AINodeStorage::DimensionDoorCapability> & AINodeStorage::getDimensionDoorCapabilities(
	const CGHeroInstance * hero)
{
	auto existing = dimensionDoorCapabilities.find(hero);
	if(existing != dimensionDoorCapabilities.end())
		return existing->second;

	std::vector<DimensionDoorCapability> capabilities;
	const int3 mapSize = aiNk->cc->getMapSize();
	forEachDimensionDoorSpell(hero, [&](const CSpell * spell, const auto & mechanics, const DimensionDoorEffect * effect)
	{
		if(!hero->canCastThisSpell(spell))
			return;

		DimensionDoorCapability capability;
		capability.spell = spell;
		capability.effect = effect;
		capability.manaCost = hero->getSpellCost(spell);
		capability.castsLimit = mechanics.getCastsLimit(hero, mapSize);
		capability.castsAlreadyPerformed = mechanics.getCastsAlreadyPerformed(hero);
		capability.blockedOutsideSpecialTerrain = hero->isSpellLevelBlockedOn(spell, BattleField::NONE);
		capabilities.push_back(capability);
	});

	return dimensionDoorCapabilities.emplace(hero, std::move(capabilities)).first->second;
}

const std::vector<AINodeStorage::DimensionDoorCapability> * AINodeStorage::findDimensionDoorCapabilities(const CGHeroInstance * hero) const
{
	auto existing = dimensionDoorCapabilities.find(hero);
	return existing != dimensionDoorCapabilities.end() ? &existing->second : nullptr;
}

bool AINodeStorage::isSpellLevelBlockedAt(const CGHeroInstance * hero, const DimensionDoorCapability & capability, const int3 & tile) const
{
	const BattleField terrain = aiNk->cc->getSpecialTerrain(tile);
	return terrain == BattleField::NONE
		? capability.blockedOutsideSpecialTerrain
		: hero->isSpellLevelBlockedOn(capability.spell, terrain);
}

std::optional<AINodeStorage::DimensionDoorSpellPlan> AINodeStorage::getDimensionDoorSpellPlan(
	const PathNodeInfo & source,
	const CPathfinderHelper * pathfinderHelper,
	const AIPathNode * srcNode,
	const CGHeroInstance * hero,
	const DimensionDoorCapability & capability) const
{
	const int plannedSourceTurn = pathfinderHelper->turn;
	const int plannedSourceMoveLimit = pathfinderHelper->getMaxMovePoints(source.node->layer);
	const int plannedSourceMoveRemains = plannedSourceTurn == source.node->turns
		? source.node->moveRemains
		: plannedSourceMoveLimit;
	const int plannedDimensionDoorCasts = plannedSourceTurn == source.node->turns ? srcNode->dimensionDoorCasts : 0;
	const int castsAlreadyPerformed = plannedSourceTurn == 0 ? capability.castsAlreadyPerformed : 0;

	if(isSpellLevelBlockedAt(hero, capability, source.coord))
		return std::nullopt;

	if(!AIPathfinding::hasDimensionDoorActionResources({
		hero,
		capability.spell,
		capability.manaCost,
		srcNode->manaCost,
		plannedSourceMoveRemains,
		capability.effect->getMovementPointsRequired(),
		capability.castsLimit,
		castsAlreadyPerformed,
		plannedDimensionDoorCasts
	}))
	{
		return std::nullopt;
	}

	const int movementPointsTaken = std::min(plannedSourceMoveRemains, capability.effect->getMovementPointsTaken());
	const float movementCost = static_cast<float>(movementPointsTaken) / plannedSourceMoveLimit;

	DimensionDoorSpellPlan plan;
	plan.spell = capability.spell;
	plan.effect = capability.effect;
	plan.manaCost = capability.manaCost;
	plan.plannedSourceTurn = plannedSourceTurn;
	plan.plannedSourceMoveLimit = plannedSourceMoveLimit;
	plan.plannedSourceMoveRemains = plannedSourceMoveRemains;
	plan.plannedDimensionDoorCasts = plannedDimensionDoorCasts;
	plan.destinationCost = source.node->getCost() + movementCost;

	return plan;
}

void AINodeStorage::calculateDimensionDoorTeleportationsForSpell(
	std::vector<CGPathNode *> & neighbours,
	const PathNodeInfo & source,
	const AIPathNode * srcNode,
	const DimensionDoorSpellPlan & plan)
{
	const auto * hero = srcNode->actor->hero;
	const int3 mapSize = aiNk->cc->getMapSize();
	const int3 & from = source.node->coord;
	const int rangeX = plan.effect->getRangeX();
	const int rangeY = plan.effect->getRangeY();
	const auto & landings = getDimensionDoorLandings(plan.effect, *source.tile);

	auto tryLanding = [&](int x, int y)
	{
		const int3 destination(x, y, from.z);
		if(destination == from || !landings[(static_cast<size_t>(from.z) * mapSize.x + x) * mapSize.y + y])
			return;

		auto landing = getDimensionDoorLandingInfo(srcNode, hero, destination);
		if(landing.canLand)
			addDimensionDoorTeleportation(neighbours, source, srcNode, destination, plan, landing);
	};

	const int minX = std::max(0, from.x - rangeX);
	const int maxX = std::min(mapSize.x - 1, from.x + rangeX);
	const int minY = std::max(0, from.y - rangeY);
	const int maxY = std::min(mapSize.y - 1, from.y + rangeY);

	const auto * covering = findDimensionDoorCoveringNeighbour(source, srcNode, plan);
	if(!covering)
	{
		for(int x = minX; x <= maxX; ++x)
			for(int y = minY; y <= maxY; ++y)
				tryLanding(x, y);
		return;
	}

	// the neighbour offered all landings in range of both tiles at a lower cost, only the leading edge is new
	const int3 step = from - covering->coord;
	const int edgeX = from.x + step.x * rangeX;
	const int edgeY = from.y + step.y * rangeY;

	if(step.x != 0 && edgeX >= 0 && edgeX < mapSize.x)
		for(int y = minY; y <= maxY; ++y)
			tryLanding(edgeX, y);

	if(step.y != 0 && edgeY >= 0 && edgeY < mapSize.y)
		for(int x = minX; x <= maxX; ++x)
			if(step.x == 0 || x != edgeX)
				tryLanding(x, edgeY);
}

const AIPathNode * AINodeStorage::findDimensionDoorCoveringNeighbour(
	const PathNodeInfo & source,
	const AIPathNode * srcNode,
	const DimensionDoorSpellPlan & plan) const
{
	// a node continued on the next day has the casts of a new day, which no neighbour of the previous day had
	if(plan.plannedSourceTurn != source.node->turns)
		return nullptr;

	// orthogonal neighbours first, they leave one row or column to check instead of two
	static const std::array<int3, 8> directions = {
		int3(1, 0, 0), int3(-1, 0, 0), int3(0, 1, 0), int3(0, -1, 0),
		int3(1, 1, 0), int3(1, -1, 0), int3(-1, 1, 0), int3(-1, -1, 0)
	};

	for(const int3 & direction : directions)
	{
		const int3 tile = source.node->coord + direction;
		if(!aiNk->cc->isInTheMap(tile) || aiNk->cc->getSpecialTerrain(tile) != BattleField::NONE)
			continue;

		for(const AIPathNode * node : nodes->get(tile))
		{
			// a fight, a cast or a layer change on the way may have allowed landings the neighbour did not have
			if(node->version == nodes->getGeneration()
				&& node->locked
				&& node->actor == srcNode->actor
				&& node->layer == source.node->layer
				&& node->turns == source.node->turns
				&& node->moveRemains > 0
				&& node->getCost() <= srcNode->getCost()
				&& node->armyLoss == srcNode->armyLoss
				&& node->manaCost == srcNode->manaCost
				&& node->dimensionDoorCasts == srcNode->dimensionDoorCasts)
			{
				return node;
			}
		}
	}

	return nullptr;
}

const std::vector<bool> & AINodeStorage::getDimensionDoorLandings(const DimensionDoorEffect * effect, const TerrainTile & source)
{
	auto & landings = dimensionDoorLandings[{effect, source.isWater()}];
	if(!landings.empty())
		return landings;

	const int3 mapSize = aiNk->cc->getMapSize();
	landings.resize(static_cast<size_t>(mapSize.x) * mapSize.y * mapSize.z);
	int3 tile;
	for(tile.z = 0; tile.z < mapSize.z; ++tile.z)
		for(tile.x = 0; tile.x < mapSize.x; ++tile.x)
			for(tile.y = 0; tile.y < mapSize.y; ++tile.y)
				landings[(static_cast<size_t>(tile.z) * mapSize.x + tile.x) * mapSize.y + tile.y] = effect->canLandOn(source, *aiNk->cc->getTileUnchecked(tile));

	return landings;
}

AINodeStorage::DimensionDoorLandingInfo AINodeStorage::getDimensionDoorLandingInfo(
	const AIPathNode * srcNode,
	const CGHeroInstance * hero,
	const int3 & destination) const
{
	DimensionDoorLandingInfo landing;
	landing.destinationActor = srcNode->actor->castActor;

	if(!aiNk->cc->getSettings().getBoolean(EGameSettings::SPELLS_DIMENSION_DOOR_TRIGGERS_GUARDS)
		|| !aiNk->cc->isTileGuardedUnchecked(destination))
	{
		return landing;
	}

	landing.guardedLandingDanger = aiNk->dangerEvaluator->evaluateDanger(destination, hero, true);

	if(landing.guardedLandingDanger == 0)
		return landing;

	const uint64_t actualArmyValue = srcNode->actor->armyValue - srcNode->armyLoss;
	landing.guardedLandingArmyLoss = evaluateArmyLoss(hero, actualArmyValue, landing.guardedLandingDanger);

	if(landing.guardedLandingArmyLoss >= actualArmyValue)
	{
		landing.canLand = false;
		return landing;
	}

	landing.destinationActor = landing.destinationActor->battleActor;
	return landing;
}

void AINodeStorage::addDimensionDoorTeleportation(
	std::vector<CGPathNode *> & neighbours,
	const PathNodeInfo & source,
	const AIPathNode * srcNode,
	const int3 & destination,
	const DimensionDoorSpellPlan & plan,
	const DimensionDoorLandingInfo & landing)
{
	auto nodeOptional = getOrCreateNode(destination, source.node->layer, landing.destinationActor);
	if(!nodeOptional)
	{
#if NK2AI_PATHFINDER_TRACE_LEVEL >= 1
		logAi->warn(
			"P:Step6 AINodeStorage::calculateTeleportations Failed to allocate Dimension Door node at %s[%d]",
			destination.toString(),
			static_cast<int32_t>(source.node->layer));
#endif
		return;
	}

	AIPathNode * node = nodeOptional.value();

	if(node->locked || node->getCost() <= plan.destinationCost)
		return;

	AIPathfinding::DimensionDoorActionParameters parameters;
	parameters.usedSpell = plan.spell->id;
	parameters.destination = destination;
	parameters.manaCost = plan.manaCost;
	parameters.movementPointsRequired = plan.effect->getMovementPointsRequired();
	parameters.movementPointsTaken = plan.effect->getMovementPointsTaken();
	parameters.plannedSourceTurn = plan.plannedSourceTurn;
	parameters.plannedSourceMoveRemains = plan.plannedSourceMoveRemains;
	parameters.plannedSourceMoveLimit = plan.plannedSourceMoveLimit;
	parameters.plannedDimensionDoorCasts = plan.plannedDimensionDoorCasts;
	parameters.guardedLandingDanger = landing.guardedLandingDanger;
	parameters.guardedLandingArmyLoss = landing.guardedLandingArmyLoss;

	node->specialAction = std::make_shared<AIPathfinding::DimensionDoorAction>(parameters);
	neighbours.push_back(node);
}

struct TownPortalFinder
{
	const std::vector<CGPathNode *> & initialNodes;
	const ChainActor * actor;
	const CGHeroInstance * hero;
	std::vector<const CGTownInstance *> targetTowns;
	AINodeStorage * nodeStorage;
	const CSpell * townPortal;
	uint64_t movementNeeded;
	SpellID spellID;
	bool townSelectionAllowed;

	TownPortalFinder(const ChainActor * actor, const std::vector<CGPathNode *> & initialNodes, const std::vector<const CGTownInstance *> & targetTowns, AINodeStorage * nodeStorage, SpellID spellID)
		: initialNodes(initialNodes)
		, actor(actor)
		, hero(actor->hero)
		, targetTowns(targetTowns)
		, nodeStorage(nodeStorage)
		, townPortal(spellID.toSpell())
		, spellID(spellID)
	{
		auto townPortalEffect = townPortal->getAdventureMechanics().getEffectAs<TownPortalEffect>(hero);
		movementNeeded = townPortalEffect->getMovementPointsRequired();
		townSelectionAllowed = townPortalEffect->townSelectionAllowed();
	}

	bool actorCanCastTownPortal()
	{
		return hero->canCastThisSpell(townPortal) && hero->mana >= hero->getSpellCost(townPortal);
	}

	CGPathNode * getBestInitialNodeForTownPortal(const CGTownInstance * targetTown)
	{
		for(CGPathNode * node : initialNodes)
		{
			auto aiNode = nodeStorage->getAINode(node);

			if(aiNode->actor->baseActor != actor
				|| node->layer != EPathfindingLayer::LAND
				|| node->moveRemains < movementNeeded
				|| aiNode->manaCost + hero->getSpellCost(townPortal) > hero->mana
				|| nodeStorage->isSpellLevelBlockedAt(hero, townPortal, node->coord))
			{
				continue;
			}

			if(!townSelectionAllowed && targetTown != TownPortalEffect::findNearestTown(node->coord, targetTowns))
				continue;

			return node;
		}

		return nullptr;
	}

	std::optional<AIPathNode *> createTownPortalNode(const CGTownInstance * targetTown)
	{
		auto bestNode = getBestInitialNodeForTownPortal(targetTown);
		if(!bestNode)
			return std::nullopt;

		const auto nodeOptional = nodeStorage->getOrCreateNode(targetTown->visitablePos(), EPathfindingLayer::LAND, actor->castActor);
		if(!nodeOptional)
		{
#if NK2AI_PATHFINDER_TRACE_LEVEL >= 1
			logAi->warn(
				"P:Step5 TownPortalFinder createTownPortalNode Failed to allocate node at %s[%d]",
				targetTown->visitablePos().toString(),
				static_cast<int32_t>(EPathfindingLayer::LAND));
#endif
			return std::nullopt;
		}

		AIPathNode * node = nodeOptional.value();
		float movementCost = (float)movementNeeded / (float)hero->movementPointsLimit();
		movementCost += bestNode->getCost();

		if(node->action == EPathNodeAction::UNKNOWN || node->getCost() > movementCost)
		{
			nodeStorage->commit(
				node,
				nodeStorage->getAINode(bestNode),
				EPathNodeAction::TELEPORT_NORMAL,
				bestNode->turns,
				bestNode->moveRemains - movementNeeded,
				movementCost,
				DO_NOT_SAVE_TO_COMMITTED_TILES);

			node->theNodeBefore = bestNode;
			node->manaCost += hero->getSpellCost(townPortal);
			node->addSpecialAction(std::make_shared<AIPathfinding::TownPortalAction>(targetTown, spellID));
		}

		return nodeOptional;
	}
};

template<class TVector>
void AINodeStorage::calculateTownPortal(
	const ChainActor * actor,
	const HeroMap<int> & maskMap,
	const std::vector<CGPathNode *> & initialNodes,
	TVector & output)
{
	auto towns = aiNk->cc->getVisibleTowns();

	vstd::erase_if(towns, [&](const CGTownInstance * t) -> bool
		{
			return aiNk->cc->getPlayerRelations(actor->hero->tempOwner, t->tempOwner) == PlayerRelations::ENEMIES;
		});

	if(!towns.size())
	{
		return; // no towns no need to run loop further
	}

	for (const CSpell * spell : LIBRARY->spellh->getObjects())
	{
		if (!spell || !spell->isAdventure())
			continue;

		auto townPortalEffect = spell->getAdventureMechanics().getEffectAs<TownPortalEffect>(actor->hero);

		if (!townPortalEffect)
			continue;

		auto spellTowns = towns;
		if(townPortalEffect->occupiedTownsSkipped())
			vstd::erase_if(spellTowns, [](const CGTownInstance * t){ return t->getVisitingHero() != nullptr; });

		TownPortalFinder townPortalFinder(actor, initialNodes, spellTowns, this, spell->id);

		if(!townPortalFinder.actorCanCastTownPortal())
			continue;

		for(const CGTownInstance * targetTown : spellTowns)
		{
			if(targetTown->getVisitingHero()
				&& targetTown->getUpperArmy()->stacksCount()
				&& maskMap.find(targetTown->getVisitingHero()) != maskMap.end())
			{
				auto basicMask = maskMap.at(targetTown->getVisitingHero());
				bool sameActorInTown = actor->chainMask == basicMask;

				if(!sameActorInTown)
					continue;
			}

			if (targetTown->getVisitingHero()
				&& (targetTown->getVisitingHero()->getFactionID() != actor->hero->getFactionID()
					|| targetTown->getUpperArmy()->stacksCount()))
				continue;

			// a path rejected by this check before execution is replanned without being remembered, so it must not be planned again
			if(!AIPathfinding::TownPortalAction::canTarget(targetTown, actor->hero))
				continue;

			auto nodeOptional = townPortalFinder.createTownPortalNode(targetTown);

			if(nodeOptional.has_value())
			{
#if NK2AI_PATHFINDER_TRACE_LEVEL >= 1
				logAi->trace("Adding town portal node at %s", targetTown->getNameTextID());
#endif
				output.push_back(nodeOptional.value());
			}
		}
	}
}

void AINodeStorage::calculateTownPortalTeleportations(std::vector<CGPathNode *> & initialNodes)
{
	std::set<const ChainActor *> actorsOfInitial;

	for(const CGPathNode * node : initialNodes)
	{
		auto aiNode = getAINode(node);

		if(aiNode->actor->hero)
			actorsOfInitial.insert(aiNode->actor->baseActor);
	}

	HeroMap<int> maskMap;

	for(std::shared_ptr<ChainActor> basicActor : actors)
	{
		if(basicActor->hero)
			maskMap[basicActor->hero] = basicActor->chainMask;
	}

	std::ranges::sort(initialNodes, NodeComparer<CGPathNode>());

	std::vector<const ChainActor *> actorsVector(actorsOfInitial.begin(), actorsOfInitial.end());
	tbb::concurrent_vector<CGPathNode *> output;

// TODO: re-enable after fixing thread races. See issue for details:
// https://github.com/vcmi/vcmi/pull/4130
#if 0
	if (actorsVector.size() * initialNodes.size() > 1000)
	{
		tbb::parallel_for(tbb::blocked_range<size_t>(0, actorsVector.size()), [&](const tbb::blocked_range<size_t> & r)
			{
				for(int i = r.begin(); i != r.end(); i++)
				{
					calculateTownPortal(actorsVector[i], maskMap, initialNodes, output);
				}
			});

		std::copy(output.begin(), output.end(), std::back_inserter(initialNodes));
	}
	else
#endif
	{
		for(auto actor : actorsVector)
		{
			calculateTownPortal(actor, maskMap, initialNodes, initialNodes);
		}
	}
}

bool AINodeStorage::hasBetterChain(const PathNodeInfo & source, CDestinationNodeInfo & destination) const
{
	auto candidateNode = getAINode(destination.node);

	return hasBetterChain(source.node, *candidateNode);
}

bool AINodeStorage::hasBetterChain(
	const CGPathNode * source,
	const AIPathNode & candidateNode) const
{
	return iterateValidNodesUntil(
		candidateNode.coord,
		candidateNode.layer,
		[this, &source, candidateNode](const AIPathNode & node) -> bool
		{
			return isOtherChainBetter(source, candidateNode, node);
		});
}

template<class NodeRange>
bool AINodeStorage::hasBetterChain(
	const CGPathNode * source,
	const AIPathNode & candidateNode,
	const NodeRange & nodes) const
{
	for(const AIPathNode & node : nodes)
	{
		if(isOtherChainBetter(source, candidateNode, node))
			return true;
	}

	return false;
}

bool AINodeStorage::isOtherChainBetter(
	const CGPathNode * source,
	const AIPathNode & candidateNode,
	const AIPathNode & other) const
{
	auto sameNode = other.actor == candidateNode.actor;

	if(sameNode || other.action == EPathNodeAction::UNKNOWN || !other.actor || !other.actor->hero)
	{
		return false;
	}

	if(other.danger <= candidateNode.danger && candidateNode.actor == other.actor->battleActor)
	{
		if(other.getCost() < candidateNode.getCost())
		{
#if NK2AI_PATHFINDER_TRACE_LEVEL >= 2
			logAi->trace(
				"Block inefficient battle move %s->%s, hero: %s[%X], army %lld, mp diff: %i",
				source->coord.toString(),
				candidateNode.coord.toString(),
				candidateNode.actor->hero->getNameTranslated(),
				candidateNode.actor->chainMask,
				candidateNode.actor->armyValue,
				other.moveRemains - candidateNode.moveRemains);
#endif
			return true;
		}
	}

	if(candidateNode.actor->chainMask != other.actor->chainMask && heroChainPass != EHeroChainPass::FINAL)
		return false;

	auto nodeActor = other.actor;
	auto nodeArmyValue = nodeActor->armyValue - other.armyLoss;
	auto candidateArmyValue = candidateNode.actor->armyValue - candidateNode.armyLoss;

	if(nodeArmyValue > candidateArmyValue
		&& other.getCost() <= candidateNode.getCost())
	{
#if NK2AI_PATHFINDER_TRACE_LEVEL >= 2
		logAi->trace(
			"Block inefficient move because of stronger army %s->%s, hero: %s[%X], army %lld, mp diff: %i",
			source->coord.toString(),
			candidateNode.coord.toString(),
			candidateNode.actor->hero->getNameTranslated(),
			candidateNode.actor->chainMask,
			candidateNode.actor->armyValue,
			other.moveRemains - candidateNode.moveRemains);
#endif
		return true;
	}

	if(heroChainPass == EHeroChainPass::FINAL)
	{
		if(nodeArmyValue == candidateArmyValue
			&& nodeActor->heroFightingStrength >= candidateNode.actor->heroFightingStrength
			&& other.getCost() <= candidateNode.getCost())
		{
			if(vstd::isAlmostEqual(nodeActor->heroFightingStrength, candidateNode.actor->heroFightingStrength)
				&& vstd::isAlmostEqual(other.getCost(), candidateNode.getCost())
				&& other.storageOrder <= candidateNode.storageOrder)
			{
				return false;
			}

#if NK2AI_PATHFINDER_TRACE_LEVEL >= 2
			logAi->trace(
				"Block inefficient move because of stronger hero %s->%s, hero: %s[%X], army %lld, mp diff: %i",
				source->coord.toString(),
				candidateNode.coord.toString(),
				candidateNode.actor->hero->getNameTranslated(),
				candidateNode.actor->chainMask,
				candidateNode.actor->armyValue,
				other.moveRemains - candidateNode.moveRemains);
#endif
			return true;
		}
	}

	return false;
}

bool AINodeStorage::isTileAccessible(const HeroPtr & heroPtr, const int3 & pos, const EPathfindingLayer layer) const
{
	const auto & chains = nodes->get(pos);
	for(const AIPathNode * node : chains)
	{
		if(node->version == nodes->getGeneration()
			&& node->layer == layer
			&& node->action != EPathNodeAction::UNKNOWN
			&& node->actor
			&& node->actor->hero == heroPtr.get())
		{
			return true;
		}
	}

	return false;
}

bool AINodeStorage::hasCurrentNodes(const int3 & pos) const
{
	if(pos.x < 0 || pos.x >= sizes.x || pos.y < 0 || pos.y >= sizes.y || pos.z < 0 || pos.z >= sizes.z)
		return false;

	return !nodes->get(pos).empty();
}

void AINodeStorage::calculateChainInfo(std::vector<AIPath> & paths, const int3 & pos, const bool isOnLand) const
{
	const auto layer = isOnLand ? EPathfindingLayer::LAND : EPathfindingLayer::SAIL;
	for(const AIPathNode * node : nodes->get(pos))
	{
		if(node->version != nodes->getGeneration() || node->layer != layer)
			continue;

		AIPath & path = paths.emplace_back();
		if(!calculatePathInfo(path, node))
			paths.pop_back();
	}
}

void AINodeStorage::calculatePathSummaries(
	std::vector<AIPathSummary> & summaries,
	const int3 & pos,
	const bool isOnLand) const
{
	summaries.clear();
	const auto layer = isOnLand ? EPathfindingLayer::LAND : EPathfindingLayer::SAIL;
	const auto & chains = nodes->get(pos);

	for(const AIPathNode * node : chains)
	{
		if(node->version != nodes->getGeneration()
			|| node->layer != layer
			|| node->action == EPathNodeAction::UNKNOWN
			|| !node->actor
			|| !node->actor->hero)
		{
			continue;
		}

		if(HeroPtr heroPtr(node->actor->hero, aiNk->cc.get()); !heroPtr.isVerified(false))
		{
#if NK2AI_TRACE_LEVEL >= 1
			logAi->warn("AINodeStorage::calculateChainInfo Skipping path due to unverified hero: %s", heroPtr.nameOrDefault());
#endif
			continue;
		}

#if NK2AI_PATHFINDER_TRACE_LEVEL >= 2
		logAi->trace(
			"AINodeStorage::calculatePathSummaries found %s for %s",
			node->coord.toString(),
			node->actor->hero->getNameTranslated());
#endif

		auto & summary = summaries.emplace_back();
		summary.node = node;
		summary.targetHero = node->actor->hero;
		summary.cost = node->getCost();
		summary.exchangeCount = node->actor->actorExchangeCount;
		summary.generation = nodes->getGeneration();
		summary.stableOrder = node->storageOrder;
	}
}

void AINodeStorage::calculateTileReach(std::vector<AITileReach> & result, const int3 & pos, const bool isOnLand) const
{
	const auto layer = isOnLand ? EPathfindingLayer::LAND : EPathfindingLayer::SAIL;
	for(const AIPathNode * node : nodes->get(pos))
	{
		if(node->version != nodes->getGeneration() || node->layer != layer)
			continue;

		if(auto reach = calculateTileReach(node))
			result.push_back(*reach);
	}
}

// Same outcome as calculatePathInfo() followed by AIPath::getFirstBlockedAction(), but evaluates
// danger only in the rare case where calculatePathInfo() would use it to reject the path
std::optional<AITileReach> AINodeStorage::calculateTileReach(const AIPathNode * node) const
{
	if(node->action == EPathNodeAction::UNKNOWN || !node->actor || !node->actor->hero)
		return std::nullopt;

	if(!HeroPtr(node->actor->hero, aiNk->cc.get()).isVerified(false))
		return std::nullopt;

	for(const AIPathNode * current = node; current != nullptr && current->actor->hero; current = getAINode(current->theNodeBefore))
	{
		// exchanges need the full reconstruction; without them the chain mask is constant and can not conflict
		if(current->chainOther)
		{
			AIPath path;
			if(!calculatePathInfo(path, node) || path.getFirstBlockedAction())
				return std::nullopt;
			return AITileReach{node->actor, path.movementCost(), path.turn()};
		}

		if(current->specialAction)
		{
			const auto * source = current->theNodeBefore ? getAINode(current->theNodeBefore) : current;
			if(!current->specialAction->canAct(aiNk, source))
				return std::nullopt;
		}
	}

	// calculatePathInfo() rejects a dangerous path that ends with a hero staying on the same tile
	const auto * previousNode = node->theNodeBefore ? getAINode(node->theNodeBefore) : nullptr;
	if(previousNode && previousNode->coord == node->coord && previousNode->actor->hero == node->actor->hero)
	{
		for(const AIPathNode * current = node; current != nullptr && current->actor->hero; current = getAINode(current->theNodeBefore))
		{
			if(aiNk->dangerEvaluator->evaluateDanger(current->coord, node->actor->hero, !node->actor->allowBattle) > 0)
				return std::nullopt;
		}
	}

	return AITileReach{node->actor, node->getCost(), node->turns};
}

bool AINodeStorage::calculatePathInfo(AIPath & path, const AIPathSummary & summary) const
{
	if(!summary.node
		|| summary.generation != nodes->getGeneration()
		|| summary.node->version != nodes->getGeneration()
		|| summary.node->storageOrder != summary.stableOrder)
	{
		return false;
	}

	return calculatePathInfo(path, summary.node);
}

bool AINodeStorage::calculatePathInfo(AIPath & path, const AIPathNode * node) const
{
	if(node->action == EPathNodeAction::UNKNOWN || !node->actor || !node->actor->hero)
		return false;

	HeroPtr heroPtr(node->actor->hero, aiNk->cc.get());
	if(!heroPtr.isVerified(false))
		return false;

	path = AIPath();
	path.targetHero = node->actor->hero;
	path.heroArmy = node->actor->creatureSet;
	path.armyLoss = node->armyLoss;
	path.chainMask = node->actor->chainMask;

	RealMoveMasksByHero realMoveMasks;
	int parentIndex = -1;
	if(!tryReconstructChainInfo(node, path, parentIndex, realMoveMasks))
	{
#if NK2AI_PATHFINDER_TRACE_LEVEL >= 2
		logAi->trace("AINodeStorage::calculatePathInfo skipped conflicting path %s", path.toString());
#endif
		return false;
	}

	path.targetObjectDanger = aiNk->dangerEvaluator->evaluateDanger(
		node->coord,
		path.targetHero,
		!node->actor->allowBattle);
	for(const auto & pathNode : path.nodes)
	{
		const auto pathNodeDanger = aiNk->dangerEvaluator->evaluateDanger(
			pathNode.coord,
			path.targetHero,
			!node->actor->allowBattle);
		path.targetObjectDanger = std::max(pathNodeDanger, path.targetObjectDanger);
	}

	if(path.targetObjectDanger > 0)
	{
		if(node->theNodeBefore)
		{
			const auto * previousNode = getAINode(node->theNodeBefore);
			if(node->coord == previousNode->coord
				&& node->actor->hero == previousNode->actor->hero)
			{
				return false;
			}
			path.armyLoss = previousNode->armyLoss;
		}
		else
		{
			path.armyLoss = 0;
		}
	}

	int fortLevel = 0;
	for(const auto * object : aiNk->cc->getVisitableObjs(node->coord))
	{
		if(objWithID<Obj::TOWN>(object))
			fortLevel = dynamic_cast<const CGTownInstance *>(object)->fortLevel();
	}

	path.targetObjectArmyLoss = evaluateArmyLoss(
		path.targetHero,
		getHeroArmyStrengthWithCommander(path.targetHero, path.heroArmy, fortLevel),
		path.targetObjectDanger);
	path.exchangeCount = node->actor->actorExchangeCount;
	return true;
}

bool AINodeStorage::tryReconstructChainInfo(const AIPathNode * node, AIPath & path,	int & parentIndex, RealMoveMasksByHero & realMoveMasks) const
{
	while(node != nullptr)
	{
		if(!node->actor->hero)
			return true;

		const auto tryAppendCurrentNode = [this, &node](AIPath & candidatePath, int candidateParentIndex,
																										RealMoveMasksByHero & candidateMasks) -> std::optional<int>
		{
			if(isRealMovementNode(node))
			{
				auto existingMask = candidateMasks.find(node->actor->hero);
				if(existingMask != candidateMasks.end() && existingMask->second != node->actor->chainMask)
					return std::nullopt;
			}

			AIPathNodeInfo pathNode;
			pathNode.cost = node->getCost();
			pathNode.targetHero = node->actor->hero;
			pathNode.chainMask = node->actor->chainMask;
			pathNode.specialAction = node->specialAction;
			pathNode.turns = node->turns;
			pathNode.danger = node->danger;
			pathNode.coord = node->coord;
			pathNode.parentIndex = candidateParentIndex;
			pathNode.actionIsBlocked = false;
			pathNode.layer = node->layer;

			if(pathNode.specialAction)
			{
				auto targetNode = node->theNodeBefore ? getAINode(node->theNodeBefore) : node;
				pathNode.actionIsBlocked = !pathNode.specialAction->canAct(aiNk, targetNode);
			}

			const int nextParentIndex = static_cast<int>(candidatePath.nodes.size());

			candidatePath.nodes.push_back(pathNode);
			if(isRealMovementNode(node))
				candidateMasks[node->actor->hero] = node->actor->chainMask;

			return nextParentIndex;
		};

		if(node->chainOther)
		{
			AIPath pathWithBranch = path;
			auto masksWithBranch = realMoveMasks;
			int parentIndexWithBranch = parentIndex;

			if(!tryReconstructChainInfo(node->chainOther, pathWithBranch, parentIndexWithBranch, masksWithBranch))
				return false; // Reject path because chainOther branch is conflicting for hero

			auto nextParentIndex = tryAppendCurrentNode(pathWithBranch, parentIndexWithBranch, masksWithBranch);
			if(!nextParentIndex)
				return false; // Reject path because current node conflicts after chainOther for hero

			path = std::move(pathWithBranch);
			realMoveMasks = std::move(masksWithBranch);
			parentIndex = *nextParentIndex;
			node = getAINode(node->theNodeBefore);
			continue;
		}

		auto nextParentIndex = tryAppendCurrentNode(path, parentIndex, realMoveMasks);
		if(!nextParentIndex)
			return false;

		parentIndex = *nextParentIndex;
		node = getAINode(node->theNodeBefore);
	}

	return true;
}

AIPath::AIPath()
	: nodes({})
{
}

std::shared_ptr<const SpecialAction> AIPath::getFirstBlockedAction() const
{
	for(auto node = nodes.rbegin(); node != nodes.rend(); node++)
	{
		if(node->specialAction && node->actionIsBlocked)
			return node->specialAction;
	}

	return std::shared_ptr<const SpecialAction>();
}

int3 AIPath::firstTileToGet() const
{
	if(nodes.size())
	{
		return nodes.back().coord;
	}

	return int3(-1, -1, -1);
}

int3 AIPath::targetTile() const
{
	if(nodes.size())
	{
		return targetNode().coord;
	}

	return int3(-1, -1, -1);
}

const AIPathNodeInfo & AIPath::firstNode() const
{
	return nodes.back();
}

const AIPathNodeInfo & AIPath::targetNode() const
{
	if(nodes.empty())
		throw std::runtime_error("AIPath::targetNode called on empty path");

	const auto & node = nodes.front();
	if(targetHero == node.targetHero)
		return node;

	if(nodes.size() < 2)
	{
		logAi->error("AIPath::targetNode path reconstruction issue: targetHero %s doesn't match first node hero %s, path size: %d",
			targetHero->getNameTextID(), node.targetHero->getNameTextID(), nodes.size());
		throw std::runtime_error("AIPath::targetNode path reconstruction issue");
	}

	return nodes.at(1);
}

uint64_t AIPath::getPathDanger() const
{
	if(nodes.empty())
		return 0;

	return targetNode().danger;
}

float AIPath::movementCost() const
{
	if(nodes.empty())
		return 0.0f;

	return targetNode().cost;
}

uint8_t AIPath::turn() const
{
	if(nodes.empty())
		return 0;

	return targetNode().turns;
}

uint64_t AIPath::getHeroStrength() const
{
	return normalizeHeroStrength(targetHero->getHeroStrength())
		* getHeroArmyStrengthWithCommander(targetHero, heroArmy);
}

uint64_t AIPath::getTotalDanger() const
{
	uint64_t pathDanger = getPathDanger();
	uint64_t danger = pathDanger > targetObjectDanger ? pathDanger : targetObjectDanger;

	return danger;
}

bool AIPath::containsHero(const CGHeroInstance * hero) const
{
	if(targetHero == hero)
		return true;

	for(auto node : nodes)
	{
		if(node.targetHero == hero)
			return true;
	}

	return false;
}

uint64_t AIPath::getTotalArmyLoss() const
{
	return armyLoss + targetObjectArmyLoss;
}

std::string AIPath::toString() const
{
	std::stringstream str;
	str << targetHero->getNameTextID() << "[" << std::hex << chainMask << std::dec << "]" << ", turn " << (int)turn() << ": ";

	for(const auto & node : nodes)
		str << node.targetHero->getNameTextID() << "[" << std::hex << node.chainMask << std::dec << "]" << "->" << node.coord.toString() << "; ";

	return str.str();
}

}
