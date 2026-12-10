/*
 * CGPathNode.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../constants/Enumerations.h"
#include "../constants/EntityIdentifiers.h"
#include "../int3.h"

#include <boost/heap/fibonacci_heap.hpp>

class CGHeroInstance;
class CGObjectInstance;
class CGameState;
class CPathfinderHelper;
struct TerrainTile;

template<typename N>
struct DLL_LINKAGE NodeComparer
{
	inline
	bool operator()(const N * lhs, const N * rhs) const
	{
		return lhs->getCost() > rhs->getCost();
	}
};

enum class EPathAccessibility : ui8
{
	NOT_SET,
	ACCESSIBLE, //tile can be entered and passed
	VISITABLE, //tile can be entered as the last tile in path
	GUARDED,  //tile can be entered, but is in zone of control of nearby monster (may also contain visitable object, if any)
	BLOCKVIS,  //visitable from neighboring tile but not passable
	FLYABLE, //can only be accessed in air layer
	BLOCKED //tile can be neither entered nor visited
};

enum class EPathNodeAction : ui8
{
	UNKNOWN,
	EMBARK,
	DISEMBARK,
	NORMAL,
	BATTLE,
	VISIT,
	BLOCKING_VISIT,
	TELEPORT_NORMAL,
	TELEPORT_BLOCKING_VISIT,
	TELEPORT_BATTLE
};

struct DLL_LINKAGE CGPathNode
{
	using TFibHeap = boost::heap::fibonacci_heap<CGPathNode *, boost::heap::compare<NodeComparer<CGPathNode>>>;
	using ELayer = EPathfindingLayer;

	TFibHeap::handle_type pqHandle;
	TFibHeap * pq;
	CGPathNode * theNodeBefore;

	int3 coord; //coordinates
	ELayer layer;

	float cost; //total cost of the path to this tile measured in turns with fractions
	int moveRemains; //remaining movement points after hero reaches the tile
	ui8 turns; //how many turns we have to wait before reaching the tile - 0 means current turn
	EPathAccessibility accessible;
	EPathNodeAction action;
	bool locked;
	uint32_t generation = 0;

	CGPathNode()
		: coord(-1),
		layer(ELayer::WRONG),
		pqHandle(nullptr)
	{
		reset();
	}

	inline
	void reset()
	{
		locked = false;
		accessible = EPathAccessibility::NOT_SET;
		moveRemains = 0;
		cost = std::numeric_limits<float>::max();
		turns = 255;
		theNodeBefore = nullptr;
		pq = nullptr;
		action = EPathNodeAction::UNKNOWN;
	}

	inline
	bool inPQ() const
	{
		return pq != nullptr;
	}

	inline
	float getCost() const
	{
		return cost;
	}

	inline
	void setCost(float value)
	{
		if(vstd::isAlmostEqual(value, cost))
			return;

		bool getUpNode = value < cost;
		cost = value;
		// If the node is in the heap, update the heap.
		if(inPQ())
		{
			if(getUpNode)
			{
				pq->increase(this->pqHandle);
			}
			else
			{
				pq->decrease(this->pqHandle);
			}
		}
	}

	inline
	void update(const int3 & Coord, const ELayer Layer, const EPathAccessibility Accessible)
	{
		coord = Coord;
		layer = Layer;
		reset();
		accessible = Accessible;
	}

	inline
	bool reachable() const
	{
		return turns < 255;
	}

	bool isTeleportAction() const
	{
		if (action != EPathNodeAction::TELEPORT_NORMAL &&
			action != EPathNodeAction::TELEPORT_BLOCKING_VISIT &&
			action != EPathNodeAction::TELEPORT_BATTLE)
		{
			return false;
		}

		return true;
	}
};

struct DLL_LINKAGE CGPath
{
	using ELayer = EPathfindingLayer;

	std::vector<CGPathNode> nodes; //just get node by node

	/// Starting position of path, matches location of hero
	const CGPathNode & currNode() const;
	/// First node in path, this is where hero will move next
	const CGPathNode & nextNode() const;
	/// Last node in path, this is what hero wants to reach in the end
	const CGPathNode & lastNode() const;

	/// if nextNode() can be accessed
	bool hasNextNode() const;

	/// starting point
	int3 startPos() const;
	/// destination point
	int3 endPos() const;
	/// start layer
	ELayer startLayer() const;
	/// destination layer
	ELayer endLayer() const;
};

struct DLL_LINKAGE CPathsInfo
{
	using ELayer = EPathfindingLayer;

private:
	friend class NodeStorage;

	struct FreeDeleter
	{
		void operator()(CGPathNode * memory) const { std::free(memory); }
	};

	uint32_t currentGeneration = 1;
	CGPathNode unreachableNode;

	/// [layer][level][w][h]. Zero-filled memory from calloc, whose pages the OS provides only once
	/// written - most layers stay untouched, since a hero without flying or water walking never enters them
	std::unique_ptr<CGPathNode[], FreeDeleter> nodes;

	void allocateNodes();
	void beginSearch();

	inline
	size_t nodeIndex(const int3 & coord, const ELayer layer) const
	{
		return ((static_cast<size_t>(layer.getNum()) * sizes.z + coord.z) * sizes.x + coord.x) * sizes.y + coord.y;
	}

	inline
	CGPathNode * getNodeForWrite(const int3 & coord, const ELayer layer)
	{
		return &nodes[nodeIndex(coord, layer)];
	}

	inline
	bool isCurrent(const CGPathNode & node) const
	{
		return node.generation == currentGeneration;
	}

public:
	const CGHeroInstance * hero;
	int3 hpos;
	int3 sizes;
	/// Bonus tree version for which this information can be considered to be valid
	int heroBonusTreeVersion = 0;

	CPathsInfo(const int3 & Sizes, const CGHeroInstance * hero_);
	CPathsInfo(CPathsInfo &&) = default;
	~CPathsInfo();
	void prepareForReuse(const CGHeroInstance * hero_);
	const CGPathNode * getPathInfo(const int3 & tile, const ELayer layer = ELayer::AUTO) const;
	bool getPath(CGPath & out, const int3 & dst, const ELayer layer = ELayer::AUTO) const;
	const CGPathNode * getNode(const int3 & coord) const;

	inline
	const CGPathNode * getNode(const int3 & coord, const ELayer layer) const
	{
		const auto * node = &nodes[nodeIndex(coord, layer)];
		return isCurrent(*node) ? node : &unreachableNode;
	}
};

struct PathNodeInfo
{
	CGPathNode * node;
	const CGObjectInstance * nodeObject;
	const CGHeroInstance * nodeHero;
	const TerrainTile * tile;
	int3 coord;
	bool guarded;
	PlayerRelations objectRelations;
	PlayerRelations heroRelations;
	bool isInitialPosition;

	PathNodeInfo();

	virtual void setNode(const IGameInfoCallback & gameInfo, CGPathNode * n);

	void updateInfo(CPathfinderHelper * hlp, const IGameInfoCallback & gameInfo);

	bool isNodeObjectVisitable() const;
};

struct CDestinationNodeInfo : public PathNodeInfo
{
	EPathNodeAction action;
	int turn;
	int movementLeft;
	float cost; //same as CGPathNode::cost
	bool blocked;
	bool isGuardianTile;

	CDestinationNodeInfo();

	void setNode(const IGameInfoCallback & gameInfo, CGPathNode * n) override;

	virtual bool isBetterWay() const;
};
