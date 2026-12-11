/*
 * PathfinderUtil.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../mapObjects/CGObjectInstance.h"
#include "../mapObjects/CGHeroInstance.h"
#include "../mapObjects/MiscObjects.h"
#include "../mapping/TerrainTile.h"
#include "../mapping/MapTilesStorage.h"
#include "../callback/IGameInfoCallback.h"
#include "CGPathNode.h"

namespace PathfinderUtil
{
	using FoW = MapTilesStorage<uint8_t>;
	using ELayer = EPathfindingLayer;

	template<EPathfindingLayer::Type layer>
	EPathAccessibility evaluateAccessibility(const int3 & pos, const TerrainTile & tinfo, const FoW & fow, const PlayerColor player, const IGameInfoCallback & gameInfo)
	{
		if(!fow[pos])
			return EPathAccessibility::BLOCKED;

		switch(layer)
		{
		case ELayer::LAND:
		case ELayer::SAIL:
			if(tinfo.visitable())
			{
				if (tinfo.visitableObjects.size() > 1)
				{
					auto frontVisitable = gameInfo.getObjInstance(tinfo.visitableObjects.front());
					auto backVisitable = gameInfo.getObjInstance(tinfo.visitableObjects.back());
					if(frontVisitable->ID == Obj::SANCTUARY && backVisitable->ID == Obj::HERO && backVisitable->getOwner() != player)
					{
						return EPathAccessibility::BLOCKED;
					}
				}

				bool hasBlockedVisitable = false;
				bool hasVisitable = false;

				for(const auto objID : tinfo.visitableObjects)
				{
					auto obj = gameInfo.getObjInstance(objID);

					if(obj->isBlockedVisitable())
						hasBlockedVisitable = true;
					else if(!obj->passableFor(player) && obj->ID != Obj::EVENT)
						hasVisitable = true;
				}

				if(hasBlockedVisitable)
					return EPathAccessibility::BLOCKVIS;
				if(hasVisitable)
					return EPathAccessibility::VISITABLE;

				return EPathAccessibility::ACCESSIBLE;
			}
			else if(tinfo.blocked())
			{
				return EPathAccessibility::BLOCKED;
			}
			else if(gameInfo.guardingCreaturePosition(pos).isValid())
			{
				// Monster close by; blocked visit for battle
				return EPathAccessibility::GUARDED;
			}

			break;

		case ELayer::WATER:
			if(tinfo.blocked() || tinfo.isLand())
				return EPathAccessibility::BLOCKED;

			break;

		case ELayer::AVIATE:
			//cannot aviate over blocked and visitable tiles (use FLY layer instead)
			//hero and its boat may have different visitable positions, so either object can identify an occupied airship tile.
			for(const auto objID : tinfo.visitableObjects)
			{
				const auto * object = gameInfo.getObjInstance(objID);
				const auto * boat = dynamic_cast<const CGBoat *>(object);
				if(boat && boat->layer == ELayer::AVIATE)
					return EPathAccessibility::VISITABLE;

				const auto * hero = dynamic_cast<const CGHeroInstance *>(object);
				if(hero && hero->inBoat() && hero->getBoat()->layer == ELayer::AVIATE)
					return EPathAccessibility::VISITABLE;
			}
			if(tinfo.blocked() || tinfo.visitable())
				return EPathAccessibility::BLOCKED;
			return EPathAccessibility::ACCESSIBLE;
			break;

		case ELayer::AIR:
			return EPathAccessibility::FLYABLE;

			break;
		}

		return EPathAccessibility::ACCESSIBLE;
	}
}
