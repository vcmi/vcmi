/*
 * CGPathNode.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "CGPathNode.h"

#include "CPathfinder.h"

#include "../callback/IGameInfoCallback.h"
#include "../mapObjects/CGHeroInstance.h"
#include "../mapping/TerrainTile.h"

static bool canSeeObj(const CGObjectInstance * obj)
{
	/// Pathfinder should ignore placed events
	return obj != nullptr && obj->ID != Obj::EVENT;
}

const CGPathNode & CGPath::currNode() const
{
	assert(nodes.size() > 1);
	return nodes[nodes.size()-1];
}

const CGPathNode & CGPath::nextNode() const
{
	assert(nodes.size() > 1);
	return nodes[nodes.size()-2];
}

const CGPathNode & CGPath::lastNode() const
{
	assert(nodes.size() > 1);
	return nodes[0];
}

bool CGPath::hasNextNode() const
{
	return nodes.size() >= 2;
}

int3 CGPath::startPos() const
{
	return currNode().coord;
}

CGPath::ELayer CGPath::startLayer() const
{
	return nodes[nodes.size()-1].layer;
}

int3 CGPath::endPos() const
{
	return lastNode().coord;
}

CGPath::ELayer CGPath::endLayer() const
{
	return nodes[0].layer;
}

// calloc implicitly creates the nodes, which is only valid for such types. All-zero node has
// generation 0, which is never current, so it is treated as not yet reached
static_assert(std::is_trivially_copyable_v<CGPathNode> && std::is_trivially_destructible_v<CGPathNode>);

CPathsInfo::CPathsInfo(const int3 & Sizes, const CGHeroInstance * hero_)
	: hero(hero_), sizes(Sizes)
{
	allocateNodes();
	heroBonusTreeVersion = hero->getTreeVersion();
}

void CPathsInfo::allocateNodes()
{
	const size_t count = static_cast<size_t>(ELayer::NUM_LAYERS) * sizes.z * sizes.x * sizes.y;

	nodes.reset(static_cast<CGPathNode *>(std::calloc(count, sizeof(CGPathNode))));
	if(!nodes)
		throw std::bad_alloc();
}

CPathsInfo::~CPathsInfo() = default;

void CPathsInfo::prepareForReuse(const CGHeroInstance * hero_)
{
	hero = hero_;
	heroBonusTreeVersion = hero->getTreeVersion();
}

void CPathsInfo::beginSearch()
{
	++currentGeneration;
	if(currentGeneration != CGPathNode::GENERATION_LIMIT)
		return;

	// fresh memory instead of clearing every node, which would make all pages resident
	allocateNodes();
	currentGeneration = 1;
}

const CGPathNode * CPathsInfo::getPathInfo(const int3 & tile, const ELayer layer) const
{
	assert(vstd::iswithin(tile.x, 0, sizes.x));
	assert(vstd::iswithin(tile.y, 0, sizes.y));
	assert(vstd::iswithin(tile.z, 0, sizes.z));
	if (layer < ELayer::NUM_LAYERS)
		return getNode(tile, layer);
	else
		return getNode(tile);
}

bool CPathsInfo::getPath(CGPath & out, const int3 & dst, const ELayer layer) const
{
	out.nodes.clear();
	const CGPathNode * curnode = layer < ELayer::NUM_LAYERS ? getNode(dst, layer) : getNode(dst);
	if(!curnode->theNodeBefore)
		return false;

	while(curnode)
	{
		const CGPathNode cpn = * curnode;
		curnode = curnode->theNodeBefore;
		out.nodes.push_back(cpn);
	}
	return true;
}

const CGPathNode * CPathsInfo::getNode(const int3 & coord) const
{
	const auto * landNode = getNode(coord, ELayer::LAND);
	if(landNode->reachable())
		return landNode;
	return getNode(coord, ELayer::SAIL);
}

PathNodeInfo::PathNodeInfo()
	: node(nullptr), nodeObject(nullptr), tile(nullptr), coord(-1, -1, -1), guarded(false),	isInitialPosition(false)
{
}

void PathNodeInfo::setNode(const IGameInfoCallback & gameInfo, CGPathNode * n)
{
	node = n;
	guarded = false;

	if(coord != node->coord)
	{
		assert(node->coord.isValid());

		coord = node->coord;
		tile = gameInfo.getTileUnchecked(coord);
		nodeObject = nullptr;
		nodeHero = nullptr;

		ObjectInstanceID topObjectID = tile->topVisitableObj();
		if (topObjectID.hasValue())
		{
			nodeObject = gameInfo.getObjInstance(topObjectID);

			if (nodeObject->ID == Obj::HERO)
			{
				nodeHero = dynamic_cast<const CGHeroInstance *>(nodeObject);
				ObjectInstanceID bottomObjectID = tile->topVisitableObj(true);

				if (bottomObjectID.hasValue())
					nodeObject = gameInfo.getObjInstance(bottomObjectID);
			}
		}
	}

}

void PathNodeInfo::updateInfo(CPathfinderHelper * hlp, const IGameInfoCallback & gameInfo)
{
	if(gameInfo.guardingCreaturePosition(node->coord).isValid() && !isInitialPosition)
	{
		guarded = true;
	}

	if(nodeObject)
	{
		objectRelations = gameInfo.getPlayerRelations(hlp->owner, nodeObject->tempOwner);
	}

	if(nodeHero)
	{
		heroRelations = gameInfo.getPlayerRelations(hlp->owner, nodeHero->tempOwner);
	}
}

bool PathNodeInfo::isNodeObjectVisitable() const
{
	/// Hero can't visit objects while walking on water or flying
	return (node->layer == EPathfindingLayer::LAND || node->layer == EPathfindingLayer::SAIL)
		&& (canSeeObj(nodeObject) || canSeeObj(nodeHero));
}


CDestinationNodeInfo::CDestinationNodeInfo():
	blocked(false),
	action(EPathNodeAction::UNKNOWN)
{
}

void CDestinationNodeInfo::setNode(const IGameInfoCallback & gameInfo, CGPathNode * n)
{
	PathNodeInfo::setNode(gameInfo, n);

	blocked = false;
	action = EPathNodeAction::UNKNOWN;
}

bool CDestinationNodeInfo::isBetterWay() const
{
	if(node->turns == 0xff) //we haven't been here before
		return true;

	// Routes that use up all movement points of a turn cost the same regardless of their length.
	// Rounding errors must not replace the straight route, which is found first, with a detour.
	return cost < node->getCost() && !vstd::isAlmostEqual(cost, node->getCost());
}
