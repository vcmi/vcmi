/*
 * MiscObjects.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "MiscObjects.h"

#include "../bonuses/Propagators.h"
#include "../callback/IGameInfoCallback.h"
#include "../callback/IGameEventCallback.h"
#include "../callback/IGameRandomizer.h"
#include "../constants/StringConstants.h"
#include "../entities/artifact/ArtifactUtils.h"
#include "../entities/artifact/CArtifact.h"
#include "../entities/ResourceTypeHandler.h"
#include "../CConfigHandler.h"
#include "../texts/CGeneralTextHandler.h"
#include "../CSkillHandler.h"
#include "../gameState/CGameState.h"
#include "../mapping/CMap.h"
#include "../CPlayerState.h"
#include "../StartInfo.h"
#include "../serializer/JsonSerializeFormat.h"
#include "../mapObjectConstructors/AObjectTypeHandler.h"
#include "../mapObjectConstructors/CObjectClassesHandler.h"
#include "../mapObjectConstructors/CommonConstructors.h"
#include "../mapObjectConstructors/ShipyardInstanceConstructor.h"
#include "CGHeroInstance.h"
#include "../networkPacks/PacksForClient.h"
#include "../networkPacks/PacksForClientBattle.h"
#include "../networkPacks/StackLocation.h"
#include "../gameState/UpgradeInfo.h"
#include "../modding/CModHandler.h"
#include "ObjectTemplate.h"

#include <vstd/RNG.h>

///helpers
static MetaString visitedTxt(const bool visited)
{
	int id = visited ? 352 : 353;
	MetaString result;
	result.appendLocalString(EMetaText::GENERAL_TXT, id);
	return result;
}

void CTeamVisited::setPropertyDer(ObjProperty what, ObjPropertyID identifier)
{
	if(what == ObjProperty::VISITED)
		players.insert(identifier.as<PlayerColor>());
}

bool CTeamVisited::wasVisited(PlayerColor player) const
{
	return wasVisited(cb->getPlayerState(player)->team);
}

bool CTeamVisited::wasVisited(const CGHeroInstance * h) const
{
	return wasVisited(h->tempOwner);
}

bool CTeamVisited::wasVisited(const TeamID & team) const
{
	for(const auto & i : players)
	{
		if(cb->getPlayerState(i)->team == team)
			return true;
	}
	return false;
}

//CGMine
const MineInstanceConstructor * CGMine::getResourceHandler() const
{
	return dynamic_cast<const MineInstanceConstructor *>(&getObjectHandler());
}

void CGMine::onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const
{
	auto relations = cb->getPlayerRelations(h->tempOwner, tempOwner);

	if(relations == PlayerRelations::SAME_PLAYER) //we're visiting our mine
	{
		if(LIBRARY->getGameDataMode() != GameLibrary::GameDataMode::DEMO_ROE)
			gameEvents.showGarrisonDialog(id, h->id, MetaString());
		return;
	}
	else if (relations == PlayerRelations::ALLIES)//ally
		return;

	if(stacksCount()) //Mine is guarded
	{
		BlockingDialog ynd(true,false);
		ynd.player = h->tempOwner;
		// ownedGuardedMessage applies to any owned mine with guards.
		const bool useOwnedGuardedMessage = tempOwner != PlayerColor::NEUTRAL;
		const std::string guardedMessageTextID = useOwnedGuardedMessage ? getResourceHandler()->getOwnedGuardedMessageTextID() : getResourceHandler()->getOnGuardedMessageTextID();
		if(!guardedMessageTextID.empty())
			ynd.text.appendTextID(guardedMessageTextID);
		else
			ynd.text.appendTextID("core.advevent.187");

		gameEvents.showBlockingDialog(&ynd);
		return;
	}

	flagMine(gameEvents, h->tempOwner);
}

void CGMine::initObj(IGameRandomizer & gameRandomizer)
{
	if(abandonedMineGuards.creature.hasValue())
	{
		int amount = gameRandomizer.getDefault().nextInt(abandonedMineGuards.minAmount, abandonedMineGuards.maxAmount);
		putStack(SlotID(stacksCount()), std::make_unique<CStackInstance>(cb, abandonedMineGuards.creature, amount));
	}
	else
	{
		for(const auto & stack : getResourceHandler()->getGuards(cb, gameRandomizer))
			putStack(SlotID(stacksCount()), std::make_unique<CStackInstance>(cb, stack.getId(), stack.getCount()));
	}

	if(isAbandoned())
	{
		assert(!abandonedMineResources.empty());
		if (!abandonedMineResources.empty())
		{
			producedResource = *RandomGeneratorUtil::nextItem(abandonedMineResources, gameRandomizer.getDefault());
		}
		else
		{
			logGlobal->error("Abandoned mine at (%s) has no valid resource candidates!", anchorPos().toString());
			producedResource = GameResID::GOLD;
		}
	}
	else
	{
		if(getResourceHandler()->getResourceType() == GameResID::NONE) // fallback
			producedResource = GameResID(getObjTypeIndex().getNum());
		else
			producedResource = getResourceHandler()->getResourceType();
	}
	producedQuantity = defaultResProduction();
}

bool CGMine::isAbandoned() const
{
	return subID.getNum() >= 7 && getResourceHandler()->getResourceType() == GameResID::NONE;
}

const IOwnableObject * CGMine::asOwnable() const
{
	return this;
}

std::vector<CreatureID> CGMine::providedCreatures() const
{
	return {};
}

ResourceSet CGMine::dailyIncome() const
{
	ResourceSet result;

	for (GameResID k : LIBRARY->resourceTypeHandler->getAllObjects())
		result[k] += valOfBonuses(BonusType::GENERATE_RESOURCE, BonusSubtypeID(k));

	result[producedResource] += defaultResProduction();

	const auto & playerSettings = cb->getPlayerSettings(getOwner());
	result.applyHandicap(playerSettings->handicap.percentIncome);

	return result;
}

MetaString CGMine::getObjectName() const
{
	return MetaString::createFromTextID(getResourceHandler()->getNameTextID());
}

MetaString CGMine::getHoverText(PlayerColor player) const
{
	MetaString hoverName = CArmedInstance::getHoverText(player);

	if (tempOwner != PlayerColor::NEUTRAL)
	{
		hoverName.appendEOL();
		hoverName.appendRawString("(");
		hoverName.appendName(producedResource);
		hoverName.appendRawString(")");
	}

	if(stacksCount())
	{
		hoverName.appendEOL();
		hoverName.appendTextID("core.genrltxt.202"); //Guarded by
		hoverName.appendRawString(" ");
		hoverName.append(getArmyDescription());
	}
	return hoverName;
}

void CGMine::flagMine(IGameEventCallback & gameEvents, const PlayerColor & player) const
{
	assert(tempOwner != player);
	gameEvents.setOwner(this, player); //not ours? flag it!

	InfoWindow iw;
	iw.type = EInfoWindowMode::AUTO;
	const auto descriptionTextID = getResourceHandler()->getDescriptionTextID();
	if(!descriptionTextID.empty())
		iw.text.appendTextID(descriptionTextID);
	else
		iw.text.appendTextID("core.mineevnt", producedResource.getNum());
	iw.player = player;
	iw.components.emplace_back(ComponentType::RESOURCE_PER_DAY, producedResource, getProducedQuantity());
	gameEvents.showInfoDialog(&iw);
}

ui32 CGMine::defaultResProduction() const
{
	if(isAbandoned())
	{
		switch(producedResource.toEnum())
		{
		case EGameResID::WOOD:
		case EGameResID::ORE:
			return 2;
		case EGameResID::GOLD:
			return 1000;
		default:
			return 1;
		}
	}
	return getResourceHandler()->getDefaultQuantity();
}

ui32 CGMine::getProducedQuantity() const
{
	auto * playerSettings = cb->getPlayerSettings(getOwner());
	// always round up income - we don't want mines to always produce zero if handicap in use
	return vstd::divideAndCeil(producedQuantity * playerSettings->handicap.percentIncome, 100);
}

void CGMine::battleFinished(IGameEventCallback & gameEvents, const CGHeroInstance *hero, const BattleResult &result) const
{
	if(result.winner == BattleSide::ATTACKER) //attacker won
	{
		if(isAbandoned())
		{
			const auto onCaptureMessageTextID = getResourceHandler()->getOnCaptureMessageTextID();
			if(!onCaptureMessageTextID.empty())
			{
				InfoWindow iw;
				iw.type = EInfoWindowMode::AUTO;
				iw.player = hero->tempOwner;
				iw.text.appendTextID(onCaptureMessageTextID);
				gameEvents.showInfoDialog(&iw);
			}
		}
		flagMine(gameEvents, hero->tempOwner);
	}
}

void CGMine::blockingDialogAnswered(IGameEventCallback & gameEvents, const CGHeroInstance *hero, int32_t answer, const JsonNode & visitState) const
{
	if(answer)
		gameEvents.startBattle(hero, this);
}

void CGMine::serializeJsonOptions(JsonSerializeFormat & handler)
{
	CArmedInstance::serializeJsonOptions(handler);
	serializeJsonOwner(handler);
	if(isAbandoned())
		handler.serializeIdArray<GameResID>("possibleResources", abandonedMineResources);
}

bool CGTeleport::isEntrance() const
{
	return type == BOTH || type == ENTRANCE;
}

bool CGTeleport::isExit() const
{
	return type == BOTH || type == EXIT;
}

bool CGTeleport::isChannelEntrance(const ObjectInstanceID & id) const
{
	return vstd::contains(getAllEntrances(), id);
}

bool CGTeleport::isChannelExit(const ObjectInstanceID & id) const
{
	return vstd::contains(getAllExits(), id);
}

std::vector<ObjectInstanceID> CGTeleport::getAllEntrances(bool excludeCurrent) const
{
	auto ret = cb->getTeleportChannelEntrances(channel);
	if(excludeCurrent)
		vstd::erase_if_present(ret, id);

	return ret;
}

std::vector<ObjectInstanceID> CGTeleport::getAllExits(bool excludeCurrent) const
{
	auto ret = cb->getTeleportChannelExits(channel);
	if(excludeCurrent)
		vstd::erase_if_present(ret, id);

	return ret;
}

ObjectInstanceID CGTeleport::getRandomExit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const
{
	auto passableExits = getPassableExits(cb->gameState(), h, getAllExits(true));
	if(!passableExits.empty())
		return *RandomGeneratorUtil::nextItem(passableExits, gameEvents.getRandomGenerator());

	return ObjectInstanceID();
}

bool CGTeleport::isTeleport(const CGObjectInstance * obj)
{
	return dynamic_cast<const CGTeleport *>(obj) != nullptr;
}

bool CGTeleport::isConnected(const CGTeleport * src, const CGTeleport * dst)
{
	return src && dst && src->isChannelExit(dst->id);
}

bool CGTeleport::isConnected(const CGObjectInstance * src, const CGObjectInstance * dst)
{
	const auto * srcObj = dynamic_cast<const CGTeleport *>(src);
	const auto * dstObj = dynamic_cast<const CGTeleport *>(dst);
	return isConnected(srcObj, dstObj);
}

bool CGTeleport::isExitPassable(const IGameInfoCallback & gameInfo, const CGHeroInstance * h, const CGObjectInstance * obj)
{
	ObjectInstanceID topObjectID = gameInfo.getTile(obj->visitablePos())->topVisitableObj();
	const CGObjectInstance * topObject = gameInfo.getObjInstance(topObjectID);

	if(topObject->ID == Obj::HERO)
	{
		if(h->id == topObject->id) // Just to be sure it's won't happen.
			return false;

		// Check if it's friendly hero or not
		if(gameInfo.getPlayerRelations(h->tempOwner, topObject->tempOwner) != PlayerRelations::ENEMIES)
		{
			// Exchange between heroes only possible via subterranean gates
			if(!dynamic_cast<const CGSubterraneanGate *>(obj))
				return false;
		}
	}
	return true;
}

std::vector<ObjectInstanceID> CGTeleport::getPassableExits(const IGameInfoCallback & gameInfo, const CGHeroInstance * h, std::vector<ObjectInstanceID> exits)
{
	vstd::erase_if(exits, [&](const ObjectInstanceID & exit) -> bool 
	{
		return !isExitPassable(gameInfo, h, gameInfo.getObj(exit));
	});
	return exits;
}

void CGTeleport::warnIfNotVisitable() const
{
	if(!appearance || isVisitable())
		return;

	std::string modName = "unknown";
	try
	{
		modName = LIBRARY->modh->findResourceOrigin(appearance->animationFile.addPrefix("SPRITES/"));
	}
	catch(const std::runtime_error &)
	{
		// the sprite may be missing entirely, which is reported when the map is loaded
	}

	logGlobal->warn("%s at %s uses template '%s' from mod '%s' that has no visitable tile, heroes can neither enter nor leave it!",
		getObjectNameTextID(), anchorPos().toString(), appearance->animationFile.getOriginalName(), modName);
}

void CGTeleport::addToChannel(std::map<TeleportChannelID, std::shared_ptr<TeleportChannel> > &channelsList, const CGTeleport * obj)
{
	obj->warnIfNotVisitable();

	std::shared_ptr<TeleportChannel> tc;
	if(channelsList.find(obj->channel) == channelsList.end())
	{
		tc = std::make_shared<TeleportChannel>();
		channelsList.insert(std::make_pair(obj->channel, tc));
	}
	else
		tc = channelsList[obj->channel];

	// a template with no visitable tile, used by maps as decoration, can be neither entered nor left
	if(!obj->isVisitable())
		return;

	if(obj->isEntrance() && !vstd::contains(tc->entrances, obj->id))
		tc->entrances.push_back(obj->id);

	if(obj->isExit() && !vstd::contains(tc->exits, obj->id))
		tc->exits.push_back(obj->id);

	if(!tc->entrances.empty() && !tc->exits.empty()
		&& (tc->entrances.size() != 1 || tc->entrances != tc->exits))
	{
		tc->passability = TeleportChannel::PASSABLE;
	}
}

TeleportChannelID CGMonolith::findMeChannel(const std::vector<Obj> & IDs, MapObjectSubID SubID) const
{
	// teleportChannels only ever contains already-paired monoliths, same as before this searched
	auto matches = [&](const ObjectInstanceID & objId) -> bool
	{
		const auto * obj = cb->tryGetObj(objId);
		return obj && vstd::contains(IDs, obj->ID) && obj->subID == SubID;
	};

	for(const auto & [channelID, teleportChannel] : cb->gameState().getMap().teleportChannels)
	{
		if(vstd::contains_if(teleportChannel->entrances, matches) || vstd::contains_if(teleportChannel->exits, matches))
			return channelID;
	}
	return TeleportChannelID();
}

void CGMonolith::onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const
{
	TeleportDialog td(h->id, channel);
	if(isEntrance())
	{
		if(cb->isTeleportChannelBidirectional(channel) && 1 < cb->getTeleportChannelExits(channel).size())
		{
			auto exits = cb->getTeleportChannelExits(channel);
			for(const auto & exit : exits)
			{
				td.exits.push_back(std::make_pair(exit, cb->getObj(exit)->visitablePos()));
			}
		}

		if(cb->isTeleportChannelImpassable(channel))
		{
			logGlobal->debug("Cannot find corresponding exit monolith for %d at %s", id.getNum(), anchorPos().toString());
			td.impassable = true;
		}
		else if(getRandomExit(gameEvents, h) == ObjectInstanceID())
			logGlobal->debug("All exits blocked for monolith %d at %s", id.getNum(), anchorPos().toString());
	}
	else
		h->showInfoDialog(gameEvents, 70);

	gameEvents.showTeleportDialog(&td);
}

void CGMonolith::teleportDialogAnswered(IGameEventCallback & gameEvents, const CGHeroInstance *hero, ui32 answer, TTeleportExitsList exits) const
{
	int3 dPos;
	auto randomExit = getRandomExit(gameEvents, hero);
	auto realExits = getAllExits(true);
	if(!isEntrance() // Do nothing if hero visited exit only object
		|| (exits.empty() && realExits.empty()) // Do nothing if there no exits on this channel
		|| ObjectInstanceID() == randomExit) // Do nothing if all exits are blocked by friendly hero and it's not subterranean gate
	{
		return;
	}
	else if(vstd::isValidIndex(exits, answer))
		dPos = exits[answer].second;
	else
		dPos = cb->getObj(randomExit)->visitablePos();

	gameEvents.moveHero(hero->id, hero->convertFromVisitablePos(dPos), EMovementMode::MONOLITH);
}

void CGMonolith::initObj(IGameRandomizer & gameRandomizer)
{
	// channel pairing is deferred to assignTeleportChannel()
	switch(ID.toEnum())
	{
	case Obj::MONOLITH_ONE_WAY_ENTRANCE:
		type = ENTRANCE;
		break;
	case Obj::MONOLITH_ONE_WAY_EXIT:
		type = EXIT;
		break;
	case Obj::MONOLITH_TWO_WAY:
	default:
		type = BOTH;
		break;
	}
}

void CGMonolith::assignTeleportChannel()
{
	std::vector<Obj> IDs;
	IDs.push_back(ID);
	switch(type)
	{
	case ENTRANCE:
		IDs.emplace_back(Obj::MONOLITH_ONE_WAY_EXIT);
		break;
	case EXIT:
		IDs.emplace_back(Obj::MONOLITH_ONE_WAY_ENTRANCE);
		break;
	default:
		break;
	}

	channel = findMeChannel(IDs, subID);
	if(channel == TeleportChannelID())
		channel = TeleportChannelID(static_cast<si32>(cb->gameState().getMap().teleportChannels.size()));

	addToChannel(cb->gameState().getMap().teleportChannels, this);
}

void CGSubterraneanGate::onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const
{
	TeleportDialog td(h->id, channel);
	if(cb->isTeleportChannelImpassable(channel))
	{
		h->showInfoDialog(gameEvents, 153);//Just inside the entrance you find a large pile of rubble blocking the tunnel. You leave discouraged.
		logGlobal->debug("Cannot find exit subterranean gate for  %d at %s", id.getNum(), anchorPos().toString());
		td.impassable = true;
	}
	else
	{
		auto exit = getRandomExit(gameEvents, h);
		td.exits.push_back(std::make_pair(exit, cb->getObj(exit)->visitablePos()));
	}

	gameEvents.showTeleportDialog(&td);
}

void CGSubterraneanGate::initObj(IGameRandomizer & gameRandomizer)
{
	type = BOTH;
}

std::vector<int> CGSubterraneanGate::pairByPosition(const std::vector<int3> & sortedPositions)
{
	std::vector<int> partners(sortedPositions.size(), -1);
	std::vector<bool> assigned(sortedPositions.size(), false);

	for(size_t i = 0; i < sortedPositions.size(); i++)
	{
		if(assigned[i])
			continue;

		const int3 & current = sortedPositions[i];

		// find nearest gate on any other layer
		std::pair<int, si32> best(-1, std::numeric_limits<si32>::max()); //pair<pos_in_vector, distance^2>
		for(size_t j = 0; j < sortedPositions.size(); j++)
		{
			if(i == j)
				continue;

			if(assigned[j])
				continue;

			const int3 & checked = sortedPositions[j];

			// Prefer pairing surface → underground
			if(current.z > checked.z)
				continue;

			if(checked.z == current.z)
				continue;

			si32 hlp = checked.dist2dSQ(current);
			if(hlp < best.second)
			{
				best.first = static_cast<int>(j);
				best.second = hlp;
			}
		}

		assigned[i] = true;
		if(best.first >= 0) //found pair
		{
			partners[i] = best.first;
			partners[best.first] = static_cast<int>(i);
			assigned[best.first] = true;
		}
	}

	return partners;
}

void CGSubterraneanGate::postInit(IGameInfoCallback * cb) //matches subterranean gates into pairs
{
	// for > 2 layers it's still choosing the nearest in x/y axis independent from level
	// collect all gates
	auto allGates = cb->gameState().getMap().getObjects<CGSubterraneanGate>();

	// a gate that heroes can not enter, used by maps as decoration, gets a channel of its own instead of taking the pair of a real gate
	auto isDecorative = [](const CGSubterraneanGate * gate){ return !gate->isVisitable(); };
	std::vector<CGSubterraneanGate *> decorativeGates;
	std::ranges::copy_if(allGates, std::back_inserter(decorativeGates), isDecorative);
	vstd::erase_if(allGates, isDecorative);

	// sort by position for deterministic behavior
	std::sort(allGates.begin(), allGates.end(), [](const CGObjectInstance * a, const CGObjectInstance * b)
	{
		return a->visitablePos() < b->visitablePos();
	});

	auto assignToChannel = [&](CGSubterraneanGate * obj)
	{
		if(obj->channel == TeleportChannelID())
		{ // if object not linked to channel then create new channel
			obj->channel = TeleportChannelID(static_cast<si32>(cb->gameState().getMap().teleportChannels.size()));
			addToChannel(cb->gameState().getMap().teleportChannels, obj);
		}
	};

	std::vector<int3> positions;
	for(const auto * gate : allGates)
		positions.push_back(gate->visitablePos());
	const auto partners = pairByPosition(positions);

	for(size_t i = 0; i < allGates.size(); i++)
	{
		CGSubterraneanGate * objCurrent = allGates[i];

		if(objCurrent->channel != TeleportChannelID())
			continue;

		assignToChannel(objCurrent);
		if(partners[i] >= 0) //found pair
		{
			allGates[partners[i]]->channel = objCurrent->channel;
			addToChannel(cb->gameState().getMap().teleportChannels, allGates[partners[i]]);
		}
	}

	// assign empty channels to any remaining unpaired gates
	for(auto & i : allGates)
		assignToChannel(i);
	for(auto & i : decorativeGates)
		assignToChannel(i);
}

void CGWhirlpool::onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const
{
	TeleportDialog td(h->id, channel);
	if(cb->isTeleportChannelImpassable(channel))
	{
		logGlobal->debug("Cannot find exit whirlpool for %d at %s", id.getNum(), anchorPos().toString());
		td.impassable = true;
	}
	else if(getPassableExitTiles(*cb, getAllExits(true)).empty())
		logGlobal->debug("All exits are blocked for whirlpool  %d at %s", id.getNum(), anchorPos().toString());

	if(!isProtected(h))
	{
		//weakest stack is determined by fight value of creatures in it, not by their AI value
		auto stackStrength = [h](const SlotID & slot) -> uint64_t
		{
			return static_cast<uint64_t>(h->getCreature(slot)->getFightValue()) * h->getStackCount(slot);
		};

		SlotID targetstack = h->Slots().begin()->first; //slot numbers may vary
		for(auto i = h->Slots().rbegin(); i != h->Slots().rend(); i++)
		{
			if(stackStrength(targetstack) > stackStrength(i->first))
				targetstack = (i->first);
		}

		auto countToTake = static_cast<TQuantity>((h->getStackCount(targetstack) + 1) / 2); // 50%, rounded up

		InfoWindow iw;
		iw.type = EInfoWindowMode::AUTO;
		iw.player = h->tempOwner;
		iw.text.appendTextID("core.advevent.168");
		iw.components.emplace_back(ComponentType::CREATURE, h->getCreature(targetstack)->getId(), -countToTake);
		gameEvents.showInfoDialog(&iw);
		gameEvents.changeStackCount(StackLocation(h->id, targetstack), -countToTake, ChangeValueMode::RELATIVE); // server already refuses to take hero's last stack
	}
	else
	{
		td.exits = getPassableExitTiles(*cb, getAllExits(true));
	}

	gameEvents.showTeleportDialog(&td);
}

void CGWhirlpool::teleportDialogAnswered(IGameEventCallback & gameEvents, const CGHeroInstance *hero, ui32 answer, TTeleportExitsList exits) const
{
	int3 dPos;
	auto realExits = getAllExits();
	if(exits.empty() && realExits.empty())
		return;
	else if(vstd::isValidIndex(exits, answer))
		dPos = exits[answer].second;
	else
	{
		auto passableTiles = getPassableExitTiles(*cb, getAllExits(true));

		if(passableTiles.empty())
			return;

		dPos = RandomGeneratorUtil::nextItem(passableTiles, gameEvents.getRandomGenerator())->second;
	}

	gameEvents.moveHero(hero->id, hero->convertFromVisitablePos(dPos), EMovementMode::MONOLITH);
}

TTeleportExitsList CGWhirlpool::getPassableExitTiles(const IGameInfoCallback & gameInfo, const std::vector<ObjectInstanceID> & exits)
{
	TTeleportExitsList result;
	for(const auto & exitID : exits)
	{
		const auto * exit = gameInfo.getObj(exitID);
		for(int w = 0; w < exit->getWidth(); ++w)
		{
			for(int h = 0; h < exit->getHeight(); ++h)
			{
				int3 tile = exit->anchorPos() - int3(w, h, 0);
				if(!exit->visitableAt(tile))
					continue;

				// a hero standing on the tile is the top visitable object there
				const TerrainTile * terrainTile = gameInfo.tryGetTile(tile);
				if(terrainTile && terrainTile->topVisitableObj() == exitID)
					result.emplace_back(exitID, tile);
			}
		}
	}
	return result;
}

bool CGWhirlpool::isProtected(const CGHeroInstance * h)
{
	return isProtected(h, *h);
}

bool CGWhirlpool::isProtected(const CGHeroInstance * h, const CCreatureSet & army)
{
	return h->hasBonusOfType(BonusType::WHIRLPOOL_PROTECTION)
		|| (army.stacksCount() == 1 && army.Slots().begin()->second->getCount() == 1)
		|| army.stacksCount() == 0;
}

const CArtifactInstance * CGArtifact::getArtifactInstance() const
{
	if(!storedArtifact.hasValue())
		return nullptr;

	return cb->getArtInstance(storedArtifact);
}

ArtifactID CGArtifact::getArtifactType() const
{
	if(ID == Obj::SPELL_SCROLL)
		return ArtifactID::SPELL_SCROLL;

	assert(ID == Obj::ARTIFACT);
	return getObjTypeIndex().getNum();
}

void CGArtifact::pickRandomObject(IGameRandomizer & gameRandomizer)
{
	switch(ID.toEnum())
	{
		case MapObjectID::RANDOM_ART:
			subID = gameRandomizer.rollArtifact();
			break;
		case MapObjectID::RANDOM_TREASURE_ART:
			subID = gameRandomizer.rollArtifact(EArtifactClass::ART_TREASURE);
			break;
		case MapObjectID::RANDOM_MINOR_ART:
			subID = gameRandomizer.rollArtifact(EArtifactClass::ART_MINOR);
			break;
		case MapObjectID::RANDOM_MAJOR_ART:
			subID = gameRandomizer.rollArtifact(EArtifactClass::ART_MAJOR);
			break;
		case MapObjectID::RANDOM_RELIC_ART:
			subID = gameRandomizer.rollArtifact(EArtifactClass::ART_RELIC);
			break;
	}

	if (ID != MapObjectID::SPELL_SCROLL && ID != MapObjectID::ARTIFACT)
	{
		ID = MapObjectID::ARTIFACT;
		setType(ID, subID);
	}
	else if (ID != MapObjectID::SPELL_SCROLL)
		ID = MapObjectID::ARTIFACT;
}

void CGArtifact::markFixedArtifacts(IGameRandomizer & gameRandomizer) const
{
	if(ID == Obj::ARTIFACT)
		gameRandomizer.markArtifactUsed(getArtifactType());
}

void CGArtifact::setArtifactInstance(const CArtifactInstance * instance)
{
	storedArtifact = instance->getId();
}

void CGArtifact::initObj(IGameRandomizer & gameRandomizer)
{
	assert(ID == Obj::ARTIFACT || ID == Obj::SPELL_SCROLL);
	blockVisit = true;
	if(ID == Obj::ARTIFACT)
	{
		assert(getArtifactType().hasValue());

		if (!storedArtifact.hasValue())
			setArtifactInstance(cb->gameState().createArtifact(getArtifactType()));
	}
	if(ID == Obj::SPELL_SCROLL)
		subID = 1;

	rollPickupCondition(gameRandomizer);

	assert(getArtifactInstance()->getType());
	assert(!getArtifactInstance()->getParentNodes().empty());
}

struct PickupConditionInfo
{
	std::string jsonName;
	int weight; ///< chance to be selected relative to other possible conditions, same as in HotA
};

static const std::map<CGArtifact::PickupCondition, PickupConditionInfo> pickupConditionInfos = {
	{CGArtifact::PickupCondition::NONE,           {"none",          48}},
	{CGArtifact::PickupCondition::GUARDS,         {"guards",        20}},
	{CGArtifact::PickupCondition::WISDOM,         {"wisdom",         6}},
	{CGArtifact::PickupCondition::LEADERSHIP,     {"leadership",     6}},
	{CGArtifact::PickupCondition::PRICE_BY_CLASS, {"priceByClass",  20}},
	{CGArtifact::PickupCondition::PRICE_TREASURE, {"priceTreasure",  7}},
	{CGArtifact::PickupCondition::PRICE_MINOR,    {"priceMinor",     7}},
	{CGArtifact::PickupCondition::PRICE_MAJOR,    {"priceMajor",     6}}
};

void CGArtifact::rollPickupCondition(IGameRandomizer & gameRandomizer)
{
	// as in H3, artifact with guards or message set by map has no other conditions
	if(possiblePickupConditions.empty() || stacksCount() != 0 || !message.empty())
		return;

	std::vector<int> weights;
	for(const auto & condition : possiblePickupConditions)
		weights.push_back(pickupConditionInfos.at(condition).weight);

	auto & rng = gameRandomizer.getDefault();
	pickupCondition = possiblePickupConditions.at(RandomGeneratorUtil::nextItemWeighted(weights, rng));

	if(pickupCondition == PickupCondition::GUARDS)
	{
		placeRandomGuards(gameRandomizer);
		pickupCondition = PickupCondition::NONE; // guards are stored as army, no other condition is needed
	}

	if(pickupCondition == PickupCondition::PRICE_BY_CLASS)
	{
		const auto artifactClass = getArtifactType().toArtifact()->aClass;
		if(artifactClass == EArtifactClass::ART_TREASURE)
			pickupCondition = PickupCondition::PRICE_TREASURE;
		else if(artifactClass == EArtifactClass::ART_MINOR)
			pickupCondition = PickupCondition::PRICE_MINOR;
		else
			pickupCondition = PickupCondition::PRICE_MAJOR;
	}

	if(pickupCondition == PickupCondition::PRICE_MINOR || pickupCondition == PickupCondition::PRICE_MAJOR)
	{
		auto resources = LIBRARY->resourceTypeHandler->getAllObjects();
		vstd::erase(resources, GameResID(GameResID::GOLD));
		pickupResource = *RandomGeneratorUtil::nextItem(resources, rng);
	}
}

void CGArtifact::placeRandomGuards(IGameRandomizer & gameRandomizer)
{
	const int price = getArtifactType().toArtifact()->getPrice();
	const CreatureID creature = gameRandomizer.rollCreatureForAIValue(std::nullopt, price, false);
	const int creatureValue = std::max(1, creature.toCreature()->getAIValue());
	const int amount = (price + creatureValue / 2) / creatureValue; // rounded to nearest

	putStack(SlotID(0), std::make_unique<CStackInstance>(cb, creature, std::max(1, amount)));
}

ResourceSet CGArtifact::getPickupPrice() const
{
	ResourceSet price;
	switch(pickupCondition)
	{
		case PickupCondition::PRICE_TREASURE:
			price[GameResID::GOLD] = 2000;
			break;
		case PickupCondition::PRICE_MINOR:
			price[GameResID::GOLD] = 2500;
			price[pickupResource] = 3;
			break;
		case PickupCondition::PRICE_MAJOR:
			price[GameResID::GOLD] = 3000;
			price[pickupResource] = 5;
			break;
	}
	return price;
}

bool CGArtifact::meetsPickupCondition(const CGHeroInstance * hero) const
{
	switch(pickupCondition)
	{
		case PickupCondition::WISDOM:
			return hero->getSecSkillLevel(SecondarySkill::WISDOM) > 0;
		case PickupCondition::LEADERSHIP:
			return hero->getSecSkillLevel(SecondarySkill::LEADERSHIP) > 0;
		default:
			return cb->getPlayerState(hero->getOwner())->resources.canAfford(getPickupPrice());
	}
}

MetaString CGArtifact::getPickupConditionText() const
{
	MetaString result;
	switch(pickupCondition)
	{
		case PickupCondition::WISDOM:
			result.appendTextID("core.advevent.3");
			break;
		case PickupCondition::LEADERSHIP:
			result.appendTextID("core.advevent.4");
			break;
		case PickupCondition::PRICE_TREASURE:
			result.appendTextID("core.advevent.5");
			break;
		case PickupCondition::PRICE_MINOR:
			result.appendTextID("core.advevent.6");
			break;
		case PickupCondition::PRICE_MAJOR:
			result.appendTextID("core.advevent.7");
			break;
		default:
			throw std::logic_error("Artifact without pickup condition has no condition text!");
	}

	result.replaceName(getArtifactType());
	if(pickupResource.hasValue())
		result.replaceName(pickupResource);
	return result;
}

MetaString CGArtifact::getObjectName() const
{
	if(ID == Obj::SPELL_SCROLL || ID == Obj::ARTIFACT)
		return MetaString::createFromTextID(getArtifactType().toEntity(LIBRARY)->getNameTextID());

	// random artifact
	return CGObjectInstance::getObjectName();
}

MetaString CGArtifact::getPopupText(PlayerColor player) const
{
	if (settings["general"]["enableUiEnhancements"].Bool())
	{
		// spell scroll description carries a placeholder for the spell name, which is not known yet
		if (getArtifactType() == ArtifactID::SPELL_SCROLL)
		{
			std::string description = getArtifactType().toEntity(LIBRARY)->getDescriptionTranslated();
			ArtifactUtils::insertScrrollSpellName(description, SpellID::NONE);
			return MetaString::createFromRawString(description);
		}
		return MetaString::createFromTextID(getArtifactType().toEntity(LIBRARY)->getDescriptionTextID());
	}
	else
		return getObjectName();
}

MetaString CGArtifact::getPopupText(const CGHeroInstance * hero) const
{
	return getPopupText(hero->getOwner());
}

std::vector<Component> CGArtifact::getPopupComponents(PlayerColor player) const
{
	return {
		Component(ComponentType::ARTIFACT, getArtifactType())
	};
}

void CGArtifact::onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const
{
	if(!stacksCount())
	{
		visitUnguarded(gameEvents, h);
	}
	else
	{
		switch(ID.toEnum())
		{
		case Obj::ARTIFACT:
			{
				BlockingDialog ynd(true,false);
				ynd.player = h->getOwner();
				if(!message.empty())
					ynd.text = message;
				else
				{
					// TODO: Guard text is more complex in H3, see mantis issue 2325 for details
					ynd.text.appendTextID("core.genrltxt.420");
					ynd.text.replaceRawString("");
					// TODO: server-side resolution, remove once MetaString supports nested replacement
					ynd.text.replaceRawString(getArmyDescription().toString(LIBRARY->staticTexts()));
					ynd.text.replaceTextID("core.genrltxt.43"); // creatures
				}
				gameEvents.showBlockingDialog(&ynd);
			}
			break;
		case Obj::SPELL_SCROLL:
			{
				if(!message.empty())
				{
					BlockingDialog ynd(true,false);
					ynd.player = h->getOwner();
					ynd.text = message;
					gameEvents.showBlockingDialog(&ynd);
				}
				else
					gameEvents.startBattle(h, this);
			}
			break;
		}
	}
}

void CGArtifact::visitUnguarded(IGameEventCallback & gameEvents, const CGHeroInstance * h) const
{
	const bool requiresPayment = !getPickupPrice().empty();
	const bool canTakeForFree = !requiresPayment && meetsPickupCondition(h);

	// free slots are checked before payment, so that price is not taken for an artifact that can't be placed
	if(canTakeForFree || !getArtifactInstance()->getType()->canBePutAt(h))
	{
		pickWithMessage(gameEvents, h);
		return;
	}

	if(requiresPayment)
	{
		BlockingDialog ynd(true, false);
		ynd.player = h->getOwner();
		ynd.text = getPickupConditionText();
		ynd.components.emplace_back(ComponentType::ARTIFACT, getArtifactType());
		gameEvents.showBlockingDialog(&ynd);
	}
	else
	{
		InfoWindow iw;
		iw.type = EInfoWindowMode::AUTO;
		iw.player = h->getOwner();
		iw.text = getPickupConditionText();
		gameEvents.showInfoDialog(&iw);
	}
}

void CGArtifact::pickWithMessage(IGameEventCallback & gameEvents, const CGHeroInstance * h) const
{
	InfoWindow iw;
	iw.type = EInfoWindowMode::AUTO;
	iw.player = h->tempOwner;

	if(getArtifactInstance()->getType()->canBePutAt(h))
	{
		switch (ID.toEnum())
		{
		case Obj::ARTIFACT:
		{
			iw.components.emplace_back(ComponentType::ARTIFACT, getArtifactType());
			if(!message.empty())
				iw.text = message;
			else
				iw.text.appendTextID(getArtifactType().toArtifact()->getEventTextID());
		}
		break;
		case Obj::SPELL_SCROLL:
		{
			SpellID spell = getArtifactInstance()->getScrollSpellID();
			iw.components.emplace_back(ComponentType::SPELL, spell);
			if(!message.empty())
				iw.text = message;
			else
			{
				iw.text.appendTextID("core.advevent.135");
				iw.text.replaceName(spell);
			}
		}
		break;
		}
	}
	else
	{
		iw.text.appendTextID("core.advevent.2");
	}
	gameEvents.showInfoDialog(&iw);
	pick(gameEvents, h);
}

void CGArtifact::pick(IGameEventCallback & gameEvents, const CGHeroInstance * h) const
{
	if(gameEvents.putArtifact(ArtifactLocation(h->id, ArtifactPosition::FIRST_AVAILABLE), getArtifactInstance()->getId()))
		gameEvents.removeObject(this, h->getOwner());
}

BattleField CGArtifact::getBattlefield() const
{
	return BattleField::NONE;
}

void CGArtifact::battleFinished(IGameEventCallback & gameEvents, const CGHeroInstance *hero, const BattleResult &result) const
{
	if(result.winner == BattleSide::ATTACKER) //attacker won
		pick(gameEvents, hero);
}

void CGArtifact::blockingDialogAnswered(IGameEventCallback & gameEvents, const CGHeroInstance *hero, int32_t answer, const JsonNode & visitState) const
{
	if(stacksCount())
	{
		if(answer)
			gameEvents.startBattle(hero, this);
		return;
	}

	if(answer && meetsPickupCondition(hero))
	{
		gameEvents.giveResources(hero->getOwner(), -getPickupPrice());
		pick(gameEvents, hero);
		return;
	}

	InfoWindow iw;
	iw.type = EInfoWindowMode::AUTO;
	iw.player = hero->getOwner();
	iw.text.appendTextID(answer ? "core.advevent.12" : "core.advevent.13"); // can not afford it : refused to pay
	gameEvents.showInfoDialog(&iw);
}

void CGArtifact::serializeJsonOptions(JsonSerializeFormat& handler)
{
	handler.serializeStruct("guardMessage", message);

	if(handler.saving)
	{
		std::vector<std::string> conditions;
		for(const auto & condition : possiblePickupConditions)
			conditions.push_back(pickupConditionInfos.at(condition).jsonName);

		if(!conditions.empty())
			handler.enterArray("pickupConditions").serializeArray(conditions);
	}
	else
	{
		for(const auto & node : handler.getCurrent()["pickupConditions"].Vector())
		{
			const auto info = std::ranges::find_if(pickupConditionInfos, [&node](const auto & entry){ return entry.second.jsonName == node.String(); });
			if(info != pickupConditionInfos.end())
				possiblePickupConditions.push_back(info->first);
			else
				logGlobal->warn("Artifact at %s: unknown pickup condition '%s'", anchorPos().toString(), node.String());
		}
	}

	CArmedInstance::serializeJsonOptions(handler);
	if(!handler.saving && !handler.getCurrent()["guards"].Vector().empty())
		CCreatureSet::serializeJson(handler, "guards", 7);

	if(handler.saving && ID == Obj::SPELL_SCROLL)
	{
		const auto & b = getArtifactInstance()->getFirstBonus(Selector::type()(BonusType::SPELL));
		SpellID spellId(b->subtype.as<SpellID>());

		handler.serializeId("spell", spellId, SpellID::NONE);
	}
}

void CGSignBottle::initObj(IGameRandomizer & gameRandomizer)
{
	//if no text is set than we pick random from the predefined ones
	if(message.empty())
	{
		int signIndex = gameRandomizer.getDefault().nextInt(GameConstants::RANDOM_SIGNS - 1);
		message.appendTextID(TextIdentifier("core.randsign", signIndex).get());
	}

	if(ID == Obj::OCEAN_BOTTLE)
	{
		blockVisit = true;
	}
}

void CGSignBottle::onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const
{
	InfoWindow iw;
	iw.player = h->getOwner();
	iw.text = message;
	gameEvents.showInfoDialog(&iw);

	if(ID == Obj::OCEAN_BOTTLE)
		gameEvents.removeObject(this, h->getOwner());
}

void CGSignBottle::serializeJsonOptions(JsonSerializeFormat& handler)
{
	handler.serializeStruct("text", message);
}

const IOwnableObject * CGGarrison::asOwnable() const
{
	return this;
}

ResourceSet CGGarrison::dailyIncome() const
{
	ResourceSet result;
	for (GameResID k : LIBRARY->resourceTypeHandler->getAllObjects())
		result[k] += valOfBonuses(BonusType::GENERATE_RESOURCE, BonusSubtypeID(k));

	return result;
}

std::vector<CreatureID> CGGarrison::providedCreatures() const
{
	return {};
}

void CGGarrison::onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const
{
	auto relations = cb->getPlayerRelations(h->tempOwner, tempOwner);
	if (relations == PlayerRelations::ENEMIES && stacksCount() > 0) {
		//TODO: Find a way to apply magic garrison effects in battle.
		gameEvents.startBattle(h, this);
		return;
	}

	//New owner.
	if (relations == PlayerRelations::ENEMIES)
		gameEvents.setOwner(this, h->tempOwner);

	gameEvents.showGarrisonDialog(id, h->id, MetaString());
}

bool CGGarrison::isLocked() const
{
	return !removableUnits;
}

bool CGGarrison::passableFor(PlayerColor player) const
{
	//FIXME: identical to same method in CGTownInstance

	if ( !stacksCount() )//empty - anyone can visit
		return true;
	if ( tempOwner == PlayerColor::NEUTRAL )//neutral guarded - no one can visit
		return false;

	if (cb->getPlayerRelations(tempOwner, player) != PlayerRelations::ENEMIES)
		return true;
	return false;
}

void CGGarrison::battleFinished(IGameEventCallback & gameEvents, const CGHeroInstance *hero, const BattleResult &result) const
{
	if (result.winner == BattleSide::ATTACKER)
		onHeroVisit(gameEvents, hero);
}

void CGGarrison::serializeJsonOptions(JsonSerializeFormat& handler)
{
	handler.serializeBool("removableUnits", removableUnits);
	serializeJsonOwner(handler);
	CArmedInstance::serializeJsonOptions(handler);
}

void CGGarrison::initObj(IGameRandomizer & gameRandomizer)
{
	if(this->subID == MapObjectSubID::decode(this->ID, "antiMagic"))
		addAntimagicGarrisonBonus();
}

void CGGarrison::addAntimagicGarrisonBonus()
{
	auto bonus = std::make_shared<Bonus>();
	bonus->type = BonusType::BLOCK_ALL_MAGIC;
	bonus->source = BonusSource::OBJECT_TYPE;
	bonus->sid = BonusSourceID(this->ID);
	bonus->propagator = std::make_shared<CPropagatorNodeType>(BonusNodeType::BATTLE_WIDE);
	bonus->duration = BonusDuration::PERMANENT;
	this->addNewBonus(bonus);
}

void CGMagi::initObj(IGameRandomizer & gameRandomizer)
{
	if (ID == Obj::EYE_OF_MAGI)
		blockVisit = true;
}

void CGMagi::onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const
{
	if (ID == Obj::HUT_OF_MAGI)
	{
		h->showInfoDialog(gameEvents, 61);

		std::vector<const CGObjectInstance *> eyes;

		for (const auto & object : cb->gameState().getMap().getObjects<CGMagi>())
		{
			if (object->ID == Obj::EYE_OF_MAGI && object->subID == this->subID)
				eyes.push_back(object);
		}

		if (!eyes.empty())
		{
			CenterView cv;
			cv.player = h->tempOwner;
			cv.focusTime = 2000;

			FoWChange fw;
			fw.player = h->tempOwner;
			fw.mode = ETileVisibility::REVEALED;
			fw.waitForDialogs = true;

			for(const auto & eye : eyes)
			{
				cb->getTilesInRange (fw.tiles, eye->visitablePos(), 10, ETileVisibility::HIDDEN, h->tempOwner);
				gameEvents.sendAndApply(fw);
				cv.pos = eye->visitablePos();

				gameEvents.sendAndApply(cv);
			}
			cv.pos = h->visitablePos();
			cv.focusTime = 0;
			gameEvents.sendAndApply(cv);
		}
	}
	else if (ID == Obj::EYE_OF_MAGI)
	{
		h->showInfoDialog(gameEvents, 48);
	}
}

CGBoat::CGBoat(IGameInfoCallback * cb)
	: CGObjectInstance(cb)
	, CBonusSystemNode(BonusNodeType::BOAT)
{
	direction = 4;
	layer = EPathfindingLayer::SAIL;
}

bool CGBoat::isCoastVisitable() const
{
	return true;
}

void CGBoat::setBoardedHero(const CGHeroInstance * hero)
{
	if (hero)
	{
		boardedHeroID = hero->id;
		lastHeroID = hero->id;
	}
	else
		boardedHeroID = ObjectInstanceID();
}

const CGHeroInstance * CGBoat::getBoardedHero() const
{
	if (boardedHeroID.hasValue())
		return cb->getHero(boardedHeroID);
	else
		return nullptr;
}

const BoatMovementAnimation & CGBoat::getMovementAnimation() const
{
	return dynamic_cast<const BoatInstanceConstructor &>(getObjectHandler()).getMovementAnimation();
}

AudioPath CGBoat::getMovementSound() const
{
	return dynamic_cast<const BoatInstanceConstructor &>(getObjectHandler()).getMovementSound();
}

void CGSirens::initObj(IGameRandomizer & gameRandomizer)
{
	blockVisit = true;
}

MetaString CGSirens::getHoverText(const CGHeroInstance * hero) const
{
	MetaString result = getObjectName();
	result.appendRawString(" ");
	result.append(visitedTxt(hero->hasBonusFrom(BonusSource::OBJECT_TYPE, BonusSourceID(ID))));
	return result;
}

void CGSirens::onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const
{
	InfoWindow iw;
	iw.player = h->tempOwner;
	if(h->hasBonusFrom(BonusSource::OBJECT_TYPE, BonusSourceID(ID))) //has already visited Sirens
	{
		iw.type = EInfoWindowMode::AUTO;
		iw.text.appendTextID("core.advevent.133");
	}
	else
	{
		giveDummyBonus(gameEvents, h->id, BonusDuration::ONE_BATTLE);
		TExpType xp = 0;

		for (auto i = h->Slots().begin(); i != h->Slots().end(); i++)
		{
			// 1-sized stacks are not affected by sirens
			if (i->second->getCount() == 1)
				continue;

			// tested H3 behavior: 30% (rounded up) of stack drowns
			TQuantity drown = std::ceil(i->second->getCount() * 0.3);

			if(drown)
			{
				gameEvents.changeStackCount(StackLocation(h->id, i->first), -drown, ChangeValueMode::RELATIVE);
				xp += drown * i->second->getType()->getMaxHealth();
			}
		}

		if(xp)
		{
			xp = h->calculateXp(static_cast<int>(xp));
			iw.text.appendTextID("core.advevent.132");
			iw.text.replaceNumber(static_cast<int>(xp));
			gameEvents.giveExperience(h, xp);
		}
		else
		{
			iw.text.appendTextID("core.advevent.134");
		}
	}
	gameEvents.showInfoDialog(&iw);
}

void CGShipyard::getOutOffsets( std::vector<int3> &offsets ) const
{
	// H J L K I
	// A x S x B
	// C E G F D
	offsets = {
		{-2, 0,  0}, // A
		{+2, 0,  0}, // B
		{-2, 1,  0}, // C
		{+2, 1,  0}, // D
		{-1, 1,  0}, // E
		{+1, 1,  0}, // F
		{0,  1,  0}, // G
		{-2, -1, 0}, // H
		{+2, -1, 0}, // I
		{-1, -1, 0}, // G
		{+1, -1, 0}, // K
		{0,  -1, 0}, // L
	};
}

const IObjectInterface * CGShipyard::getObject() const
{
	return this;
}

void CGShipyard::onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const
{
	if(cb->getPlayerRelations(tempOwner, h->tempOwner) == PlayerRelations::ENEMIES)
		gameEvents.setOwner(this, h->tempOwner);

	if(shipyardStatus() != IBoatGenerator::GOOD)
	{
		InfoWindow iw;
		iw.type = EInfoWindowMode::AUTO;
		iw.player = tempOwner;
		getProblemText(iw.text, h);
		gameEvents.showInfoDialog(&iw);
	}
	else
	{
		gameEvents.showObjectWindow(this, EOpenWindowMode::SHIPYARD_WINDOW, h, false);
	}
}

void CGShipyard::serializeJsonOptions(JsonSerializeFormat& handler)
{
	serializeJsonOwner(handler);
}

BoatId CGShipyard::getBoatType() const
{
	return createdBoat;
}

AnimationPath CGShipyard::getKingdomOverviewImage() const
{
	const auto * ourHandler = dynamic_cast<const ShipyardInstanceConstructor *>(&getObjectHandler());
	return ourHandler ? ourHandler->getKingdomOverviewImage() : AnimationPath{};
}

std::string CGShipyard::getShipyardDialogTitleTextID() const
{
	return dynamic_cast<const BoatInstanceConstructor &>(LIBRARY->objtypeh->getHandlerFor(Obj::BOAT, getBoatType())).getShipyardDialogTitleTextID();
}

std::string CGShipyard::getShipyardBuildButtonTooltipTextID() const
{
	return dynamic_cast<const BoatInstanceConstructor &>(LIBRARY->objtypeh->getHandlerFor(Obj::BOAT, getBoatType())).getShipyardBuildButtonTooltipTextID();
}

std::string CGShipyard::getShipyardCancelButtonTooltipTextID() const
{
	return dynamic_cast<const BoatInstanceConstructor &>(LIBRARY->objtypeh->getHandlerFor(Obj::BOAT, getBoatType())).getShipyardCancelButtonTooltipTextID();
}

EPathfindingLayer CGShipyard::getBoatLayer() const
{
	return dynamic_cast<const BoatInstanceConstructor &>(LIBRARY->objtypeh->getHandlerFor(Obj::BOAT, getBoatType())).getLayer();
}

const IOwnableObject * CGShipyard::asOwnable() const
{
	return this;
}

ResourceSet CGShipyard::dailyIncome() const
{
	return {};
}

std::vector<CreatureID> CGShipyard::providedCreatures() const
{
	return {};
}

void CGDenOfthieves::onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const
{
	gameEvents.showObjectWindow(this, EOpenWindowMode::THIEVES_GUILD, h, false);
}

void CGObelisk::onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const
{
	InfoWindow iw;
	iw.type = EInfoWindowMode::AUTO;
	iw.player = h->tempOwner;
	const TeamState *ts = cb->getPlayerTeam(h->tempOwner);
	assert(ts);
	TeamID team = ts->id;

	if(!wasVisited(team))
	{
		iw.text.appendTextID("core.advevent.96");
		gameEvents.sendAndApply(iw);

		// increment general visited obelisks counter
		gameEvents.setObjPropertyID(id, ObjProperty::OBELISK_VISITED, team);
		gameEvents.showObjectWindow(this, EOpenWindowMode::PUZZLE_MAP, h, false);

		// mark that particular obelisk as visited for all players in the team
		for(const auto & color : ts->players)
		{
			gameEvents.setObjPropertyID(id, ObjProperty::VISITED, color);
		}
	}
	else
	{
		iw.text.appendTextID("core.advevent.97");
		gameEvents.sendAndApply(iw);
	}

}

void CGObelisk::initObj(IGameRandomizer & gameRandomizer)
{
	cb->gameState().getMap().obeliskCount++;
}

MetaString CGObelisk::getHoverText(PlayerColor player) const
{
	MetaString result = getObjectName();
	result.appendRawString(" ");
	result.append(visitedTxt(wasVisited(player)));
	return result;
}

MetaString CGObelisk::getObjectDescription(PlayerColor player) const
{
	return visitedTxt(wasVisited(player));
}

void CGObelisk::setPropertyDer(ObjProperty what, ObjPropertyID identifier)
{
	switch(what)
	{
		case ObjProperty::OBELISK_VISITED:
			{
				auto progress = ++cb->gameState().getMap().obelisksVisited[identifier.as<TeamID>()];
				logGlobal->debug("Player %d: obelisk progress %d / %d", identifier.getNum(), static_cast<int>(progress) , static_cast<int>(cb->gameState().getMap().obeliskCount));

				if(progress > cb->gameState().getMap().obeliskCount)
				{
					logGlobal->error("Visited %d of %d", static_cast<int>(progress), cb->gameState().getMap().obeliskCount);
					throw std::runtime_error("Player visited " + std::to_string(progress) + " obelisks out of " + std::to_string(cb->gameState().getMap().obeliskCount) + " present on map!");
				}

				break;
			}
		default:
			CTeamVisited::setPropertyDer(what, identifier);
			break;
	}
}

void HillFort::onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const
{
	gameEvents.showObjectWindow(this, EOpenWindowMode::HILL_FORT_WINDOW, h, false);
}

void HillFort::fillUpgradeInfo(UpgradeInfo & info, const CStackInstance &stack) const
{
	int32_t level = stack.getType()->getLevel();
	int32_t index = std::clamp<int32_t>(level - 1, 0, upgradeCostPercentage.size() - 1);

	int costModifier = upgradeCostPercentage[index];

	for(const auto & nid : stack.getCreature()->upgrades)
	{
		info.addUpgrade(nid, stack.getType(), costModifier);
	}
}

MetaString HillFort::getPopupText(PlayerColor player) const
{
	MetaString message = MetaString::createFromRawString("{%s}\r\n\r\n%s");

	message.replaceTextID(getObjectNameTextID());
	message.replaceTextID(getDescriptionToolTip());

	return message;
}

MetaString HillFort::getPopupText(const CGHeroInstance * hero) const
{
	return getPopupText(hero->getOwner());
}


std::string HillFort::getDescriptionToolTip() const
{
	return TextIdentifier(getObjectHandler().getBaseTextID(), "description").get();
}

std::string HillFort::getUnavailableUpgradeMessage() const
{
	assert(getObjectHandler().getModScope() != "core");
	return TextIdentifier(getObjectHandler().getBaseTextID(), "unavailableUpgradeMessage").get();
}
