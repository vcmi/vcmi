/*
 * Unit.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "Unit.h"

#include "../CCreatureHandler.h"
#include "../GameLibrary.h"
#include "../IGameSettings.h"
#include "../texts/CGeneralTextHandler.h"
#include "../bonuses/BonusParameters.h"
#include "../serializer/JsonDeserializer.h"
#include "../serializer/JsonSerializer.h"

#include <vcmi/Faction.h>
#include <vcmi/FactionService.h>
#include <vcmi/spells/Spell.h>

namespace battle
{

///Unit
Unit::~Unit() = default;

int32_t Unit::unitLevel() const
{
	return creatureLevel();
}

bool Unit::isDead() const
{
	return !alive() && !isGhost();
}

bool Unit::isTurret() const
{
	return creatureIndex() == CreatureID::ARROW_TOWERS;
}

bool Unit::isCatapult() const
{
	return unitType()->warMachine == ArtifactID::CATAPULT;
}

bool Unit::isBallista() const
{
	return unitType()->warMachine == ArtifactID::BALLISTA;
}

bool Unit::isFirstAidTent() const
{
	return unitType()->warMachine == ArtifactID::FIRST_AID_TENT;
}

bool Unit::isAmmoCart() const
{
	return unitType()->warMachine == ArtifactID::AMMO_CART;
}

int32_t Unit::getAbilitySpellLevel(int32_t abilityLevel, const spells::Spell * spell) const
{
	if(spell->getLevel() == 0)
		return abilityLevel;

	// only bonuses with addInfo affect creatures: in H3 school-specific terrains and hero magic skills don't
	const auto affectsCreatures = [](const Bonus * bonus)
	{
		return bonus->parameters && bonus->parameters->toCustom<bool>();
	};
	const auto schoolLevel = [&](SpellSchool school)
	{
		return valOfBonuses(Selector::typeSubtype(BonusType::MAGIC_SCHOOL_SKILL, BonusSubtypeID(school)).And(affectsCreatures));
	};

	vstd::amax(abilityLevel, schoolLevel(SpellSchool::ANY));
	spell->forEachSchool([&](const SpellSchool & school, bool &)
	{
		vstd::amax(abilityLevel, schoolLevel(school));
	});
	return abilityLevel;
}

BattleSide Unit::controllingSide() const
{
	if(!isHypnotized())
		return unitSide();
	return unitSide() == BattleSide::ATTACKER ? BattleSide::DEFENDER : BattleSide::ATTACKER;
}

bool Unit::isAddedInBattle() const
{
	return unitSlot() == SlotID::SUMMONED_SLOT_PLACEHOLDER;
}

bool Unit::isCommander() const
{
	return unitSlot() == SlotID::COMMANDER_SLOT_PLACEHOLDER;
}


bool Unit::hasImmunity(SpellID spell) const
{
	const auto & bonuses = getBonusesOfType(BonusType::SPELL_IMMUNITY, BonusSubtypeID(spell));
	return !bonuses->empty();
}

bool Unit::hasAbsoluteImmunity(SpellID spell) const
{
	const auto & bonuses = getBonusesOfType(BonusType::SPELL_IMMUNITY, BonusSubtypeID(spell));
		for (const auto & bonus : *bonuses)
		if (bonus->parameters && bonus->parameters->toNumber() == 1)
			return true;
	return false;
}

bool Unit::isMeleeAttacker() const
{
	//exclude war machines
	if (hasBonusOfType(BonusType::SIEGE_WEAPON))
		return false;

	//TODO consider that a mod may introduce a melee war machine. Possibly a new bonus type NO_MELEE_ATTACK is needed.
	return true;
}

std::string Unit::getDescription() const
{
	boost::format fmt("Unit %d of side %d");
	fmt % unitId() % static_cast<int>(unitSide());
	return fmt.str();
}

//TODO: deduplicate these functions
const IBonusBearer* Unit::getBonusBearer() const
{
	return this;
}

const BattleHexArray & Unit::getSurroundingHexes(const BattleHex & assumedPosition) const
{
	BattleHex hex = (assumedPosition.toInt() != BattleHex::INVALID) ? assumedPosition : getPosition(); //use hypothetical position

	return getSurroundingHexes(hex, doubleWide(), unitSide());
}

const BattleHexArray & Unit::getSurroundingHexes(const BattleHex & position, bool twoHex, BattleSide side)
{
	if(!twoHex)
		return position.getNeighbouringTiles();

	return position.getNeighbouringTilesDoubleWide(side);
}

BattleHexArray Unit::getAttackableHexes(const Unit * attacker) const
{
	if (!attacker->doubleWide())
	{
		return getSurroundingHexes();
	}
	else
	{
		BattleHexArray result;

		for (const auto & attackOrigin : getSurroundingHexes())
		{
			BattleHex occupiedHex = attacker->occupiedHex(attackOrigin); 
			if (!coversPos(occupiedHex) && occupiedHex.isAvailable())
				result.insert(attackOrigin);

			BattleHex headHex = attackOrigin.cloneInDirection(attacker->headDirection());
			if (!coversPos(headHex) && headHex.isAvailable())
				result.insert(headHex);
		}
		return result;
	}
}

bool Unit::coversPos(const BattleHex & pos) const
{
	return getPosition() == pos || (doubleWide() && (occupiedHex() == pos));
}

BattleHex::EDir Unit::headDirection() const
{
	if(doubleWide())
	{
		if(unitSide() == BattleSide::ATTACKER)
			return BattleHex::EDir::RIGHT;
		else
			return BattleHex::EDir::LEFT;
	}
	else
	{
		return BattleHex::EDir::NONE;
	}
}

const BattleHexArray & Unit::getHexes() const
{
	return getHexes(getPosition(), doubleWide(), unitSide());
}

const BattleHexArray & Unit::getHexes(const BattleHex & assumedPos) const
{
	return getHexes(assumedPos, doubleWide(), unitSide());
}

BattleHexArray::ArrayOfBattleHexArrays Unit::precomputeUnitHexes(BattleSide side, bool twoHex)
{
	BattleHexArray::ArrayOfBattleHexArrays result;

	for (BattleHex assumedPos = 0; assumedPos < GameConstants::BFIELD_SIZE; ++assumedPos)
	{
		BattleHexArray hexes;
		hexes.insert(assumedPos);

		if(twoHex)
			hexes.insert(occupiedHex(assumedPos, twoHex, side));

		result[assumedPos.toInt()] = std::move(hexes);
	}

	return result;
}

const BattleHexArray & Unit::getHexes(const BattleHex & assumedPos, bool twoHex, BattleSide side)
{
	static const std::array<BattleHexArray::ArrayOfBattleHexArrays, 4> precomputed = {
		precomputeUnitHexes(BattleSide::ATTACKER, false),
		precomputeUnitHexes(BattleSide::ATTACKER, true),
		precomputeUnitHexes(BattleSide::DEFENDER, false),
		precomputeUnitHexes(BattleSide::DEFENDER, true),
	};

	static const std::array<BattleHexArray, 5> invalidHexes = {
		BattleHexArray({BattleHex( 0)}),
		BattleHexArray({BattleHex(-1)}),
		BattleHexArray({BattleHex(-2)}),
		BattleHexArray({BattleHex(-3)}),
		BattleHexArray({BattleHex(-4)})
	};

	if (assumedPos.isValid())
	{
		int index = side == BattleSide::ATTACKER ? 0 : 2;
		return precomputed[index + twoHex][assumedPos.toInt()];
	}
	else
	{
		// Towers and such
		return invalidHexes.at(-assumedPos.toInt());
	}
}

BattleHex Unit::occupiedHex() const
{
	return occupiedHex(getPosition(), doubleWide(), unitSide());
}

BattleHex Unit::occupiedHex(const BattleHex & assumedPos) const
{
	return occupiedHex(assumedPos, doubleWide(), unitSide());
}

BattleHex Unit::occupiedHex(const BattleHex & assumedPos, bool twoHex, BattleSide side)
{
	if(twoHex)
	{
		if(side == BattleSide::ATTACKER)
			return assumedPos.toInt() - 1;
		else
			return assumedPos.toInt() + 1;
	}
	else
	{
		return BattleHex::INVALID;
	}
}

void Unit::addNameReplacement(MetaString & text) const
{
	addNameReplacement(text, getCount());
}

void Unit::addNameReplacement(MetaString & text, TQuantity count) const
{
	text.replaceName(creatureId(), count);
}

MetaString Unit::formatGeneralMessage(const int32_t baseTextId) const
{
	const int32_t textId = LIBRARY->generaltexth->pluralText(baseTextId, getCount());

	MetaString text;
	text.appendLocalString(EMetaText::GENERAL_TXT, textId);
	text.replaceName(creatureId(), getCount());

	return text;
}

int Unit::getRawSurrenderCost() const
{
	//we pay for army-slot stacks and, unless disabled, for war machines (ballista, ammo cart, first aid tent);
	//summoned creatures and the free siege catapult are not paid for
	//temporarily resurrected creatures (e.g. by First Aid Tent or a temporary resurrection spell) will vanish after combat and must not be paid for
	bool payForWarMachines = LIBRARY->engineSettings()->getBoolean(EGameSettings::COMBAT_SURRENDER_COST_INCLUDES_WAR_MACHINES);
	if(unitSlot().validSlot() || (payForWarMachines && unitSlot() == SlotID::WAR_MACHINES_SLOT && !isCatapult()))
	{
		int32_t permanentCount = getCount() - getResurrected();
		vstd::amax(permanentCount, 0);
		return creatureCost() * permanentCount;
	}
	else
		return 0;
}

///UnitInfo
void UnitInfo::serializeJson(JsonSerializeFormat & handler)
{
	handler.serializeInt("count", count);
	handler.serializeId("type", type, CreatureID(CreatureID::NONE));
	handler.serializeInt("side", side);
	si16 positionValue = position.toInt();
	handler.serializeInt("position", positionValue);
	position = positionValue;
	handler.serializeBool("summoned", summoned);
}

void UnitInfo::save(JsonNode & data)
{
	data.clear();
	JsonSerializer ser(nullptr, data);
	serializeJson(ser);
}

void UnitInfo::load(uint32_t id_, const JsonNode & data)
{
	id = id_;
	InstantIdentifierResolver resolver(*LIBRARY->identifiers());
	JsonDeserializer deser(nullptr, resolver, data);
	serializeJson(deser);
}

}
