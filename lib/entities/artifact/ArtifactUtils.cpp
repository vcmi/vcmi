/*
 * ArtifactUtils.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "ArtifactUtils.h"

#include "ArtBearer.h"
#include "CArtifact.h"
#include "CArtifactFittingSet.h"


#include "../../IGameSettings.h"
#include "../../GameLibrary.h"
#include "../../modding/IdentifierStorage.h"
#include "../../modding/ModScope.h"
#include "../../mapObjects/CGHeroInstance.h"
#include "../../texts/CGeneralTextHandler.h"

#include <vcmi/spells/Spell.h>

DLL_LINKAGE bool ArtifactUtils::checkIfSlotValid(const CArtifactSet & artSet, const ArtifactPosition & slot)
{
	if(artSet.bearerType() == ArtBearer::HERO)
	{
		if(isSlotEquipment(slot) || isSlotBackpack(slot) || slot == ArtifactPosition::TRANSITION_POS)
			return true;
	}
	else if(artSet.bearerType() == ArtBearer::ALTAR)
	{
		if(isSlotBackpack(slot))
			return true;
	}
	else if(artSet.bearerType() == ArtBearer::COMMANDER)
	{
		if(vstd::contains(commanderSlots(), slot))
			return true;
	}
	else if(artSet.bearerType() == ArtBearer::CREATURE)
	{
		if(slot == ArtifactPosition::CREATURE_SLOT)
			return true;
	}
	return false;
}

DLL_LINKAGE ArtifactPosition ArtifactUtils::getArtAnyPosition(const CArtifactSet * target, const ArtifactID & aid)
{
	if(auto targetSlot = getArtEquippedPosition(target, aid); targetSlot != ArtifactPosition::PRE_FIRST)
		return targetSlot;
	return getArtBackpackPosition(target, aid);
}

DLL_LINKAGE ArtifactPosition ArtifactUtils::getArtEquippedPosition(const CArtifactSet * target, const ArtifactID & aid)
{
	const auto * art = aid.toArtifact();
	for(const auto & slot : art->getPossibleSlots().at(target->bearerType()))
	{
		if(art->canBePutAt(target, slot))
			return slot;
	}
	return ArtifactPosition::PRE_FIRST;
}

DLL_LINKAGE ArtifactPosition ArtifactUtils::getArtBackpackPosition(const CArtifactSet * target, const ArtifactID & aid)
{
	const auto * art = aid.toArtifact();
	if(target->bearerType() == ArtBearer::HERO)
		if(art->canBePutAt(target, ArtifactPosition::BACKPACK_START))
		{
			return ArtifactPosition::BACKPACK_START + target->artifactsInBackpack.size();
		}
	return ArtifactPosition::PRE_FIRST;
}

DLL_LINKAGE const std::vector<ArtifactPosition> & ArtifactUtils::unmovableSlots()
{
	static const std::vector<ArtifactPosition> positions =
	{
		ArtifactPosition::SPELLBOOK,
		ArtifactPosition::MACH4
	};

	return positions;
}

DLL_LINKAGE const std::vector<ArtifactPosition> & ArtifactUtils::commonWornSlots()
{
	static const std::vector<ArtifactPosition> positions =
	{
		ArtifactPosition::HEAD,
		ArtifactPosition::SHOULDERS,
		ArtifactPosition::NECK,
		ArtifactPosition::RIGHT_HAND,
		ArtifactPosition::LEFT_HAND,
		ArtifactPosition::TORSO,
		ArtifactPosition::RIGHT_RING,
		ArtifactPosition::LEFT_RING,
		ArtifactPosition::FEET,
		ArtifactPosition::MISC1,
		ArtifactPosition::MISC2,
		ArtifactPosition::MISC3,
		ArtifactPosition::MISC4,
		ArtifactPosition::MISC5,
	};

	return positions;
}

DLL_LINKAGE const std::vector<ArtifactPosition> & ArtifactUtils::allWornSlots()
{
	static const std::vector<ArtifactPosition> positions =
	{
		ArtifactPosition::HEAD,
		ArtifactPosition::SHOULDERS,
		ArtifactPosition::NECK,
		ArtifactPosition::RIGHT_HAND,
		ArtifactPosition::LEFT_HAND,
		ArtifactPosition::TORSO,
		ArtifactPosition::RIGHT_RING,
		ArtifactPosition::LEFT_RING,
		ArtifactPosition::FEET,
		ArtifactPosition::MISC1,
		ArtifactPosition::MISC2,
		ArtifactPosition::MISC3,
		ArtifactPosition::MISC4,
		ArtifactPosition::MISC5,
		ArtifactPosition::MACH1,
		ArtifactPosition::MACH2,
		ArtifactPosition::MACH3,
		ArtifactPosition::MACH4,
		ArtifactPosition::SPELLBOOK
	};

	return positions;
}

DLL_LINKAGE const std::vector<ArtifactPosition> & ArtifactUtils::commanderSlots()
{
	static const std::vector<ArtifactPosition> positions =
	{
		ArtifactPosition::COMMANDER1,
		ArtifactPosition::COMMANDER2,
		ArtifactPosition::COMMANDER3,
		ArtifactPosition::COMMANDER4,
		ArtifactPosition::COMMANDER5,
		ArtifactPosition::COMMANDER6,
		ArtifactPosition::COMMANDER7,
		ArtifactPosition::COMMANDER8,
		ArtifactPosition::COMMANDER9
	};

	return positions;
}

DLL_LINKAGE bool ArtifactUtils::isArtRemovable(const std::pair<ArtifactPosition, ArtSlotInfo> & slot)
{
	return slot.second.getArt()
		&& !slot.second.locked
		&& !vstd::contains(unmovableSlots(), slot.first);
}

DLL_LINKAGE bool ArtifactUtils::checkSpellbookIsNeeded(const CGHeroInstance * heroPtr, const ArtifactID & artID, const ArtifactPosition & slot)
{
	const auto * artifact = artID.toArtifact();

	if(artifact
		&& artifact->hasBonusOfType(BonusType::GRANTS_SPELLBOOK)
		&& vstd::contains(ArtifactUtils::commonWornSlots(), slot))
	{
		if(heroPtr && !heroPtr->hasSpellbook())
		{
			return true;
		}
	}
	return false;
}

DLL_LINKAGE bool ArtifactUtils::isSlotBackpack(const ArtifactPosition & slot)
{
	return slot >= ArtifactPosition::BACKPACK_START;
}

DLL_LINKAGE bool ArtifactUtils::isSlotEquipment(const ArtifactPosition & slot)
{
	return slot < ArtifactPosition::BACKPACK_START && slot >= ArtifactPosition(0);
}

DLL_LINKAGE bool ArtifactUtils::isBackpackFreeSlots(const CArtifactSet * target, const size_t reqSlots)
{
	if(target->bearerType() == ArtBearer::HERO)
	{
		const auto backpackCap = LIBRARY->engineSettings()->getInteger(EGameSettings::HEROES_BACKPACK_CAP);
		if(backpackCap < 0)
			return true;
		else
			return target->artifactsInBackpack.size() + reqSlots <= backpackCap;
	}
	else
		return false;
}

DLL_LINKAGE std::optional<ArtifactUtils::ArtifactEquipPlan> ArtifactUtils::getArtifactEquipPlan(const CArtifactSet & target, const CArtifactInstance & artifact, const ArtifactPosition & slot)
{
	if(target.bearerType() != ArtBearer::HERO || !ArtifactUtils::isSlotEquipment(slot))
		return std::nullopt;

	CArtifactFittingSet fittingSet(target);
	std::vector<ArtifactPosition> removableSlots;

	for(const auto & wornArtifact : target.artifactsWorn)
		if(ArtifactUtils::isArtRemovable(wornArtifact))
			removableSlots.push_back(wornArtifact.first);

	for(const auto & removableSlot : removableSlots)
		fittingSet.removeArtifact(removableSlot);

	if(!artifact.canBePutAt(&fittingSet, slot))
		return std::nullopt;

	ArtifactEquipPlan result;
	result.occupiedSlots.push_back(slot);
	const auto placement = fittingSet.putArtifact(slot, &artifact);

	for(const auto & placedPart : placement)
		if(ArtifactUtils::isSlotEquipment(placedPart.second))
			result.occupiedSlots.push_back(placedPart.second);

	vstd::removeDuplicates(result.occupiedSlots);
	for(const auto & occupiedSlot : result.occupiedSlots)
	{
		const auto * slotInfo = target.getSlot(occupiedSlot);
		if(!slotInfo || !slotInfo->getArt())
			continue;

		ArtifactPosition displacedSlot = occupiedSlot;
		if(slotInfo->locked)
		{
			displacedSlot = ArtifactPosition::PRE_FIRST;
			for(const auto & wornArtifact : target.artifactsWorn)
				if(!wornArtifact.second.locked && wornArtifact.second.getArt()->isPart(slotInfo->getArt()))
				{
					displacedSlot = wornArtifact.first;
					break;
				}
		}

		if(displacedSlot == ArtifactPosition::PRE_FIRST)
			return std::nullopt;

		const auto displacedArtifact = target.artifactsWorn.find(displacedSlot);
		if(displacedArtifact == target.artifactsWorn.end() || !ArtifactUtils::isArtRemovable(*displacedArtifact) || displacedArtifact->second.getArt()->getType()->isBig())
			return std::nullopt;

		result.displacedArtifactSlots.push_back(displacedSlot);
	}

	vstd::removeDuplicates(result.displacedArtifactSlots);
	if(!result.displacedArtifactSlots.empty() && !ArtifactUtils::isBackpackFreeSlots(&target, result.displacedArtifactSlots.size()))
		return std::nullopt;

	result.requiresBulkMove = !result.displacedArtifactSlots.empty() && artifact.getType()->hasParts();
	for(const auto & displacedSlot : result.displacedArtifactSlots)
		result.requiresBulkMove |= target.getArt(displacedSlot)->getType()->hasParts();

	return result;
}

DLL_LINKAGE bool ArtifactUtils::isCombinationDisabled(const IGameSettings & settings, const ArtifactID & combinedArtifact)
{
	for(const auto & entry : settings.getValue(EGameSettings::ARTIFACTS_DISABLED_COMBINATIONS).Vector())
		if(LIBRARY->identifiers()->getIdentifier(ModScope::scopeGame(), "artifact", entry.String(), true) == combinedArtifact.getNum())
			return true;
	return false;
}

DLL_LINKAGE std::vector<const CArtifact*> ArtifactUtils::assemblyPossibilities(
	const IGameSettings & settings, const CArtifactSet * artSet, const ArtifactID & aid, const bool onlyEquiped)
{
	std::vector<const CArtifact*> arts;
	const auto * art = aid.toArtifact();
	if(art->isCombined() && !art->isFused())
		return arts;

	for(const auto combinedArt : art->getPartOf())
	{
		assert(combinedArt->isCombined());
		if(isCombinationDisabled(settings, combinedArt->getId()))
			continue;

		if(vstd::contains_if(combinedArt->getConstituents(), [](const CArtifact * part)
		{
			return part->isCombined() && !part->isFused();
		}))
			continue;

		bool possible = true;
		CArtifactFittingSet fittingSet(*artSet);
		for(const auto part : combinedArt->getConstituents()) // check if all constituents are available
		{
			const auto slot = fittingSet.getArtPos(part->getId(), onlyEquiped, false);
			if(slot == ArtifactPosition::PRE_FIRST)
			{
				possible = false;
				break;
			}
			fittingSet.lockSlot(slot);
		}
		if(possible)
			arts.push_back(combinedArt);
	}
	return arts;
}

DLL_LINKAGE void ArtifactUtils::insertScrrollSpellName(std::string & description, const SpellID & sid)
{
	std::string replacement = sid.getNum() >= 0 ? sid.toEntity(LIBRARY)->getNameTranslated()
												: LIBRARY->generaltexth->translate("artifact.core.spellScroll.spellName.default");
	const static std::string placeholder = "[spell name]";

	MetaString text = MetaString::createFromRawString(description);

	if (replacement.empty())
		text.replaceTokenRawString(placeholder + " ", replacement);	// in most languages if replacement is empty we need to remove additional space after placeholder

	text.replaceTokenRawString(placeholder, replacement);

	description = text.toString(LIBRARY->staticTexts());
}
