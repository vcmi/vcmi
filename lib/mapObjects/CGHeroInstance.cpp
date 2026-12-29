/*
 * CGHeroInstance.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "CGHeroInstance.h"

#include <vcmi/ServerCallback.h>
#include <vcmi/spells/Spell.h>
#include <vstd/RNG.h>

#include "../callback/IGameInfoCallback.h"
#include "../callback/IGameEventCallback.h"
#include "../callback/IGameRandomizer.h"
#include "../callback/EditorCallback.h"
#include "../texts/CGeneralTextHandler.h"
#include "../BattleFieldHandler.h"
#include "../TerrainHandler.h"
#include "../RoadHandler.h"
#include "../IGameSettings.h"
#include "../CSoundBase.h"
#include "../CSkillHandler.h"
#include "../gameState/CGameState.h"
#include "../gameState/UpgradeInfo.h"
#include "../CCreatureHandler.h"
#include "../CPlayerState.h"
#include "../mapping/CMap.h"
#include "../StartInfo.h"
#include "../GameSettings.h"
#include "CGTownInstance.h"
#include "../entities/artifact/ArtifactUtils.h"
#include "../entities/artifact/CArtifact.h"
#include "../entities/faction/CTownHandler.h"
#include "../entities/hero/CHeroHandler.h"
#include "../entities/hero/CHeroClass.h"
#include "../entities/ResourceTypeHandler.h"
#include "../battle/BattleInfo.h"
#include "../battle/CBattleInfoEssentials.h"
#include "../bonuses/BonusParameters.h"
#include "../campaign/CampaignState.h"
#include "../json/JsonBonus.h"
#include "../pathfinder/TurnInfo.h"
#include "../serializer/JsonSerializeFormat.h"
#include "../spells/CSpell.h"
#include "../mapObjectConstructors/AObjectTypeHandler.h"
#include "../mapObjectConstructors/CObjectClassesHandler.h"
#include "MiscObjects.h"
#include "../modding/ModScope.h"
#include "../networkPacks/PacksForClient.h"
#include "../networkPacks/PacksForClientBattle.h"
#include "../constants/StringConstants.h"
#include "../battle/Unit.h"
#include "CConfigHandler.h"

const ui32 CGHeroInstance::NO_PATROLLING = std::numeric_limits<ui32>::max();

void CGHeroPlaceholder::serializeJsonOptions(JsonSerializeFormat & handler)
{
	serializeJsonOwner(handler);
	
	bool isHeroType = heroType.has_value();
	handler.serializeBool("placeholderType", isHeroType, false);
	
	if(!handler.saving)
	{
		if(isHeroType)
			heroType = HeroTypeID::NONE;
		else
			powerRank = 0;
	}
	
	if(isHeroType)
		handler.serializeId("heroType", heroType.value(), HeroTypeID::NONE);
	else
		handler.serializeInt("powerRank", powerRank.value());

	if(!handler.saving || !startingArmy.empty())
		handler.enterArray("startingArmy").serializeStruct(startingArmy);
	handler.serializeIdArray("startingArtifacts", startingArtifacts);
	handler.serializeIdArray("startingScrolls", startingScrolls);
}

void CGHeroPlaceholder::giveStartingItems(CGHeroInstance & hero) const
{
	// starting army replaces entire army that hero had in previous scenario, while artifacts are added to transferred ones
	if(!startingArmy.empty())
		hero.clearSlots();

	for(size_t i = 0; i < startingArmy.size(); ++i)
		if(startingArmy[i].getId().hasValue() && startingArmy[i].getCount() > 0)
			hero.setCreature(SlotID(i), startingArmy[i].getId(), startingArmy[i].getCount());

	const auto giveArtifact = [&](const ArtifactID & artifact, const SpellID & scrollSpell)
	{
		if(!cb->gameState().giveHeroArtifact(&hero, artifact, scrollSpell))
			logGlobal->error("Cannot give starting artifact %s to hero %s - no free slots!", ArtifactID::encode(artifact.getNum()), hero.getHeroTypeName());
	};

	for(const auto & artifact : startingArtifacts)
		giveArtifact(artifact, SpellID::NONE);
	for(const auto & spell : startingScrolls)
		giveArtifact(ArtifactID::SPELL_SCROLL, spell);
}

FactionID CGHeroInstance::getFactionID() const
{
	return getHeroClass()->faction;
}

const IBonusBearer* CGHeroInstance::getBonusBearer() const
{
	return this;
}

bool CGHeroInstance::isNativeTerrain(TerrainId terrain) const
{
	for(const auto & stack : stacks)
		if(!stack.second->isNativeTerrain(terrain))
			return false;
	return true;
}

bool CGHeroInstance::isCoastVisitable() const
{
	return true;
}

bool CGHeroInstance::isBlockedVisitable() const
{
	return true;
}

BattleField CGHeroInstance::getBattlefield() const
{
	return BattleField::NONE;
}

ui8 CGHeroInstance::getSecSkillLevel(const SecondarySkill & skill) const
{
	for(const auto & elem : secSkills)
		if(elem.first == skill)
			return elem.second;
	return 0;
}

void CGHeroInstance::setSecSkillLevel(const SecondarySkill & which, int val, ChangeValueMode mode)
{
	int currentLevel = getSecSkillLevel(which);
	int newLevel = mode == ChangeValueMode::ABSOLUTE ? val : currentLevel + val;
	int newLevelClamped = std::clamp<int>(newLevel, MasteryLevel::NONE, MasteryLevel::EXPERT);

	if (currentLevel == newLevelClamped)
		return; // no change

	if (newLevelClamped == 0) // skill removal
	{
		vstd::erase_if(secSkills,  [which](const std::pair<SecondarySkill, ui8>& pair) { return pair.first == which; });
	}
	else if(currentLevel == 0) // gained new skill
	{
		// Explicitly set skills are mutually exclusive with the (NONE, -1) "use hero type
		// default skills" marker. Leaving the marker in place makes the hero serialize as
		// having default skills, silently discarding every skill set here - see
		// serializeJsonOptions().
		vstd::erase_if(secSkills, [](const std::pair<SecondarySkill, ui8> & pair) { return pair.first == SecondarySkill::NONE; });
		secSkills.emplace_back(which, newLevelClamped);
	}
	else
	{
		for (auto & elem : secSkills)
		{
			if(elem.first == which)
				elem.second = newLevelClamped;
		}
	}

	if(newLevelClamped > currentLevel && which.hasValue() && which.toSkill()->offerCooldown > 0)
		secSkillsGainedAtLevel[which] = level;

	updateSkillBonus(which, newLevelClamped);
}

int3 CGHeroInstance::convertToVisitablePos(const int3 & position) const
{
	return position - getVisitableOffset();
}

int3 CGHeroInstance::convertFromVisitablePos(const int3 & position) const
{
	return position + getVisitableOffset();
}

bool CGHeroInstance::canLearnSkill() const
{
	return secSkills.size() < cb->getSettings().getInteger(EGameSettings::HEROES_SKILL_PER_HERO);
}

bool CGHeroInstance::canLearnSkill(const SecondarySkill & which) const
{
	return cb->isAllowed(which) && canLearnSkillIgnoringBans(which);
}

bool CGHeroInstance::canLearnSkillOnLevelUp(const SecondarySkill & which) const
{
	// Birth of a Barbarian replaces the map's ban list with a fixed one for Yog's level-ups
	if (isCampaignYog())
		return !isSkillBannedOnLevelUp(which) && canLearnSkillIgnoringBans(which);
	return canLearnSkill(which);
}

bool CGHeroInstance::isSkillBannedOnLevelUp(const SecondarySkill & which) const
{
	static const std::set<SecondarySkill> yogBannedSkills = {
		SecondarySkill::WISDOM, SecondarySkill::MYSTICISM,
		SecondarySkill::EAGLE_EYE, SecondarySkill::NECROMANCY, SecondarySkill::FIRE_MAGIC,
		SecondarySkill::AIR_MAGIC, SecondarySkill::WATER_MAGIC, SecondarySkill::EARTH_MAGIC,
		SecondarySkill::SCHOLAR, SecondarySkill::INTELLIGENCE, SecondarySkill::SORCERY
	};

	return isCampaignYog() && yogBannedSkills.count(which);
}

bool CGHeroInstance::canLearnSkillIgnoringBans(const SecondarySkill & which) const
{
	if ( !canLearnSkill())
		return false;

	if (getSecSkillLevel(which) > 0)
		return false;

	if (getHeroClass()->secSkillProbability.count(which) == 0)
		return false;

	if (getHeroClass()->secSkillProbability.at(which) == 0)
		return false;

	return true;
}

int CGHeroInstance::movementPointsRemaining() const
{
	return movement;
}

void CGHeroInstance::setMovementPoints(int points)
{
	if(getBonusBearer()->hasBonusOfType(BonusType::UNLIMITED_MOVEMENT))
		movement = 1000000;
	else
		movement = std::max(0, points);
}

int CGHeroInstance::movementPointsLimit() const
{
	auto layer = inBoat() ? getBoat()->layer : EPathfindingLayer::LAND;
	return getTurnInfo(0)->getMaxMovePoints(layer);
}

static int getMovementSpeed(const CStackInstance & stack)
{
	// artifact speed bonuses (e.g. Ring of the Wayfarer) only apply in battle
	// so do general hero specialties (e.g. Sir Mullich), only creature-specific specialties have effect on adventure map
	static const CSelector selector = Selector::type()(BonusType::STACKS_SPEED)
		.And(Selector::sourceTypeSel(BonusSource::ARTIFACT).Not())
		.And(Selector::sourceTypeSel(BonusSource::ARTIFACT_INSTANCE).Not())
		.And([](const Bonus * bonus)
		{
			return bonus->source != BonusSource::HERO_SPECIAL || bonus->limiter != nullptr;
		});

	return stack.valOfBonuses(selector, "type_STACKS_SPEED_noArtifactsNoGeneralSpecialty");
}

int CGHeroInstance::getLowestCreatureSpeed() const
{
	if(stacksCount() != 0)
	{
		int minimalSpeed = std::numeric_limits<int>::max();
		for(const auto & slot : Slots())
			minimalSpeed = std::min(minimalSpeed, getMovementSpeed(*slot.second));

		return minimalSpeed;
	}
	else
	{
		if(commander && commander->alive)
			return getMovementSpeed(*commander);
	}

	return 10;
}

std::unique_ptr<TurnInfo> CGHeroInstance::getTurnInfo(int days) const
{
	return std::make_unique<TurnInfo>(turnInfoCache.get(), this, days);
}

int CGHeroInstance::movementPointsLimitCached(const EPathfindingLayer & layer, const TurnInfo * ti) const
{
	if (layer == EPathfindingLayer::LAND)
		return ti->getMovePointsLimitLand();
	else if (layer == EPathfindingLayer::SAIL)
		return ti->getMovePointsLimitWater();
	else if (layer == EPathfindingLayer::AVIATE)
		return ti->getMovePointsLimitAir();
	else
	{
		logGlobal->error("CGHeroInstance::movementPointsLimitCached: invalid layer %d", static_cast<int>(layer));
		return ti->getMovePointsLimitLand();
	}
}

CGHeroInstance::CGHeroInstance(IGameInfoCallback * cb)
	: CArmedInstance(cb, BonusNodeType::HERO, false),
	CArtifactSet(cb),
	tacticFormationEnabled(true),
	inTownGarrison(false),
	moveDir(4),
	mana(UNINITIALIZED_MANA),
	movement(UNINITIALIZED_MOVEMENT),
	level(1),
	exp(UNINITIALIZED_EXPERIENCE),
	gender(EHeroGender::DEFAULT),
	primarySkills(this),
	magicSchoolMastery(this),
	turnInfoCache(std::make_unique<TurnInfoCache>(this)),
	manaPerKnowledgeCached(this, Selector::type()(BonusType::MANA_PER_KNOWLEDGE_PERCENTAGE))
{
	ID = Obj::HERO;
	secSkills.emplace_back(SecondarySkill::NONE, -1);
}

PlayerColor CGHeroInstance::getOwner() const
{
	return tempOwner;
}

const CHeroClass * CGHeroInstance::getHeroClass() const
{
	return getHeroType()->getHeroClass();
}

HeroClassID CGHeroInstance::getHeroClassID() const
{
	auto heroType = getHeroTypeID();
	if (heroType.hasValue())
		return getHeroType()->getHeroClass()->getId();
	else
		return HeroClassID();
}

const CHero * CGHeroInstance::getHeroType() const
{
	return getHeroTypeID().toHeroType();
}

HeroTypeID CGHeroInstance::getHeroTypeID() const
{
	if (ID == Obj::RANDOM_HERO)
		return HeroTypeID::NONE;
	return HeroTypeID(getObjTypeIndex().getNum());
}

void CGHeroInstance::setHeroType(HeroTypeID heroType)
{
	subID = heroType;
}

bool CGHeroInstance::isGarrisoned() const
{
	return inTownGarrison;
}

const CGTownInstance * CGHeroInstance::getVisitedTown() const
{
	if (!visitedTown.hasValue())
		return nullptr;

	return cb->getTown(visitedTown);
}

CGTownInstance * CGHeroInstance::getVisitedTown()
{
	if (!visitedTown.hasValue())
		return nullptr;

	return dynamic_cast<CGTownInstance*>(cb->gameState().getObjInstance(visitedTown));
}

void CGHeroInstance::setVisitedTown(const CGTownInstance * town, bool garrisoned)
{
	if (town)
		visitedTown = town->id;
	else
		visitedTown = {};

	inTownGarrison = garrisoned;
}

const CCommanderInstance * CGHeroInstance::getCommander() const
{
	return commander.get();
}

CCommanderInstance * CGHeroInstance::getCommander()
{
	return commander.get();
}

void CGHeroInstance::initObj(IGameRandomizer & gameRandomizer)
{
	if (ID == Obj::HERO)
		updateAppearance();
}

void CGHeroInstance::initHero(IGameRandomizer & gameRandomizer, const HeroTypeID & SUBID, bool isFake)
{
	subID = SUBID.getNum();
	initHero(gameRandomizer, isFake);
}

const AObjectTypeHandler & CGHeroInstance::getObjectHandler() const
{
	if (ID == Obj::HERO)
		return LIBRARY->objtypeh->getHandlerFor(ID, getHeroClass()->getIndex());
	else // prison or random hero
		return LIBRARY->objtypeh->getHandlerFor(ID, 0);
}

void CGHeroInstance::updateAppearance()
{
	auto & handler = LIBRARY->objtypeh->getHandlerFor(Obj::HERO, getHeroClass()->getIndex());
	auto terrain = cb->getTile(visitablePos())->getTerrainID();
	auto app = handler.getOverride(terrain, this);
	if (app)
		appearance = app;
}

void CGHeroInstance::initHero(IGameRandomizer & gameRandomizer, bool isFake)
{
	assert(validTypes(true));
	
	if (gender == EHeroGender::DEFAULT)
		gender = getHeroType()->gender;

	if (ID == Obj::HERO)
	{
		auto & handler = LIBRARY->objtypeh->getHandlerFor(Obj::HERO, getHeroClass()->getIndex());
		appearance = handler.getTemplates().front();
	}

	if(!vstd::contains(spells, SpellID::PRESET))
	{
		// hero starts with default spells
		for(const auto & spellID : getHeroType()->spells)
			spells.insert(spellID);
	}
	else //remove placeholder
		spells -= SpellID::PRESET;

	if(!vstd::contains(spells, SpellID::SPELLBOOK_PRESET))
	{
		// hero starts with default spellbook presence status
		if(!getArt(ArtifactPosition::SPELLBOOK) && getHeroType()->haveSpellBook	&& !isFake)
		{
			auto artifact = cb->gameState().createArtifact(ArtifactID::SPELLBOOK);
			putArtifact(ArtifactPosition::SPELLBOOK, artifact);
		}
	}
	else
		spells -= SpellID::SPELLBOOK_PRESET;

	if(!isFake)
	{
		for(const auto & slot : ArtifactUtils::commonWornSlots())
		{
			const auto * artifact = getArt(slot);
			if(artifact && ArtifactUtils::checkSpellbookIsNeeded(this, artifact->getTypeId(), slot))
			{
				auto spellbook = cb->gameState().createArtifact(ArtifactID::SPELLBOOK);
				putArtifact(ArtifactPosition::SPELLBOOK, spellbook);
				break;
			}
		}
	}

	if(!getArt(ArtifactPosition::MACH4) && !isFake)
	{
		auto artifact = cb->gameState().createArtifact(ArtifactID::CATAPULT);
		putArtifact(ArtifactPosition::MACH4, artifact); //everyone has a catapult
	}

	if(!hasBonusFrom(BonusSource::HERO_BASE_SKILL))
	{
		for(int g=0; g<GameConstants::PRIMARY_SKILLS; ++g)
		{
			pushPrimSkill(static_cast<PrimarySkill>(g), getHeroClass()->primarySkillInitial[g]);
		}
	}
	if(secSkills.size() == 1 && secSkills[0] == std::pair<SecondarySkill,ui8>(SecondarySkill::NONE, -1)) //set secondary skills to default
		secSkills = getHeroType()->secSkillsInit;

	setFormation(EArmyFormation::LOOSE);
	if (!stacksCount()) //standard army//initial army
	{
		initArmy(gameRandomizer.getDefault());
	}
	assert(validTypes());

	if (patrol.patrolling)
		patrol.initialPos = visitablePos();

	// starting skills count as gained at the starting level
	for(const auto & skill : secSkills)
		if(skill.first != SecondarySkill::NONE && skill.first.toSkill()->offerCooldown > 0)
			secSkillsGainedAtLevel[skill.first] = level;

	if(mapLevel.has_value())
	{
		initializeMapSpecifiedLevel(gameRandomizer);
	}
	else if(exp == UNINITIALIZED_EXPERIENCE)
	{
		initExp(gameRandomizer.getDefault());

		// starting skills that grant levels add their experience, but the level-up itself happens on next experience gain
		int grantedLevels = 0;
		for(const auto & [skill, mastery] : secSkills)
			if(skill != SecondarySkill::NONE && skill.toSkill()->grantsLevelUp())
				grantedLevels += mastery;
		exp += experienceToGainLevels(grantedLevels);
	}
	else
	{
		levelUpAutomatically(gameRandomizer);
	}

	// load base hero bonuses, TODO: per-map loading of base hero bonuses
	// must be done separately from global bonuses since recruitable heroes in taverns 
	// are not attached to global bonus node but need access to some global bonuses
	// e.g. MANA_PER_KNOWLEDGE_PERCENTAGE for correct preview and initial state after recruit	for(const auto & ob : LIBRARY->modh->heroBaseBonuses)
	// or MOVEMENT to compute initial movement before recruiting is finished
	const JsonNode & baseBonuses = cb->getSettings().getValue(EGameSettings::BONUSES_PER_HERO);
	InstantIdentifierResolver resolver(*LIBRARY->identifiers());
	for(const auto & b : baseBonuses.Struct())
	{
		auto bonus = JsonUtils::parseBonus(b.second, resolver);
		bonus->source = BonusSource::HERO_BASE_SKILL;
		bonus->sid = BonusSourceID(id);
		bonus->duration = BonusDuration::PERMANENT;
		addNewBonus(bonus);
	}

	if (cb->getSettings().getBoolean(EGameSettings::MODULE_COMMANDERS) && !commander && getHeroClass()->commander.hasValue())
	{
		commander = std::make_unique<CCommanderInstance>(cb, getHeroClass()->commander);
		commander->setArmy(getArmy()); //TODO: separate function for setting commanders
		commander->giveTotalStackExperience(exp); //after our exp is set
		const ui32 automaticLevelLimit = std::min(level, cb->getHeroLevelLimit());
		while(commander->level < automaticLevelLimit)
			commander->levelUpAutomatically(gameRandomizer.getDefault());
		vstd::amax(commander->level, level);
	}

	//copy active (probably growing) bonuses from hero prototype to hero object
	for(const std::shared_ptr<Bonus> & b : getHeroType()->specialty)
		addNewBonus(b);

	//initialize bonuses
	recreateSecondarySkillsBonuses();

	movement = movementPointsLimit();
	mana = manaLimit(); //after all bonuses are taken into account, make sure this line is the last one
}

void CGHeroInstance::initArmy(vstd::RNG & rand, IArmyDescriptor * dst)
{
	if(!dst)
		dst = this;

	int warMachinesGiven = 0;

	auto stacksCountChances = cb->getSettings().getVector(EGameSettings::HEROES_STARTING_STACKS_CHANCES);
	int stacksCountInitRandomNumber = rand.nextInt(1, 100);

	// campaign Yog is a wizard hero type, but his army comes from the original barbarian Yog
	const CHero * armyTemplate = isCampaignYog() ? HeroTypeID(HeroTypeID::decode("yog")).toHeroType() : getHeroType();
	size_t maxStacksCount = std::min(stacksCountChances.size(), armyTemplate->initialArmy.size());

	for(int stackNo=0; stackNo < maxStacksCount; stackNo++)
	{
		if (stacksCountInitRandomNumber > stacksCountChances[stackNo])
			continue;

		auto & stack = armyTemplate->initialArmy[stackNo];

		int count = rand.nextInt(stack.minAmount, stack.maxAmount);

		if(stack.creature == CreatureID::NONE)
		{
			logGlobal->error("Hero %s has invalid creature in initial army", getNameTextID());
			continue;
		}

		const CCreature * creature = stack.creature.toCreature();

		if(creature->warMachine != ArtifactID::NONE) //war machine
		{
			warMachinesGiven++;
			if(dst != this)
				continue;

			ArtifactID aid = creature->warMachine;
			const CArtifact * art = aid.toArtifact();

			if(art != nullptr && !art->getPossibleSlots().at(ArtBearer::HERO).empty())
			{
				//TODO: should we try another possible slots?
				ArtifactPosition slot = art->getPossibleSlots().at(ArtBearer::HERO).front();

				if(!getArt(slot))
				{
					auto artifact = cb->gameState().createArtifact(aid);
					putArtifact(slot, artifact);
				}
				else
					logGlobal->warn("Hero %s already has artifact at %d, omitting giving artifact %d", getNameTextID(), slot.toEnum(), aid.toEnum());
			}
			else
			{
				logGlobal->error("Hero %s has invalid war machine in initial army", getNameTextID());
			}
		}
		else
		{
			dst->setCreature(SlotID(stackNo-warMachinesGiven), stack.creature, count);
		}
	}
}

CGHeroInstance::~CGHeroInstance() = default;

bool CGHeroInstance::needsLastStack() const
{
	return true;
}

bool CGHeroInstance::canRecruitWarMachine(const ArtifactID & warMachine) const
{
	return warMachine != ArtifactID::CATAPULT && !hasArt(warMachine);
}

void CGHeroInstance::onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const
{
	if(h == this) return; //exclude potential self-visiting

	if (ID == Obj::HERO)
	{
		if( cb->getPlayerRelations(tempOwner, h->tempOwner) != PlayerRelations::ENEMIES)
		{
			//exchange
			gameEvents.heroExchange(h->id, id);
		}
		else //battle
		{
			if(getVisitedTown()) //we're in town
				getVisitedTown()->onHeroVisit(gameEvents, h); //town will handle attacking
			else
				gameEvents.startBattle(h,	this);
		}
	}
	else if(ID == Obj::PRISON)
	{
		if (cb->getHeroCount(h->tempOwner, false) < cb->getSettings().getInteger(EGameSettings::HEROES_PER_PLAYER_ON_MAP_CAP))//free hero slot
		{
			//update hero parameters
			SetMovePoints smp;
			smp.hid = id;

			gameEvents.setManaPoints(id, manaLimit());

			ObjectInstanceID boatId;
			const auto boatPos = visitablePos();
			if (cb->getTile(boatPos)->isWater())
			{
				if (!inBoat())
				{
					//Create a new boat for hero
					gameEvents.createBoat(boatPos, getBoatType(), h->getOwner());
					boatId = cb->getTopObj(boatPos)->id;
				}
			}
			smp.val = movementPointsLimit();
			gameEvents.giveHero(id, h->tempOwner, boatId); //recreates def and adds hero to player
			gameEvents.setObjPropertyID(id, ObjProperty::ID, Obj(Obj::HERO)); //set ID to 34 AFTER hero gets correct flag color
			gameEvents.setMovePoints (&smp);

			h->showInfoDialog(gameEvents, 102);
		}
		else //already 8 wandering heroes
		{
			h->showInfoDialog(gameEvents, 103);
		}
	}
}

MetaString CGHeroInstance::getObjectName() const
{
	if(ID == Obj::PRISON)
		return MetaString::createFromTextID(getObjectNameTextID());

	MetaString hoverName;
	hoverName.appendTextID("core.genrltxt.15");
	hoverName.replaceTextID(getNameTextID());
	hoverName.replaceTextID(getClassNameTextID());
	return hoverName;
}

MetaString CGHeroInstance::getHoverText(PlayerColor player) const
{
	MetaString hoverText = CArmedInstance::getHoverText(player);
	hoverText.append(getMovementPointsTextIfOwner(player));
	return hoverText;
}

MetaString CGHeroInstance::getMovementPointsTextIfOwner(PlayerColor player) const
{
	MetaString output;
	if(player == getOwner())
	{
		output.appendRawString(" ");
		output.appendTextID("vcmi.adventureMap.movementPointsHeroInfo");
		output.replaceTokenNumber("%POINTS", movementPointsLimit());
		output.replaceTokenNumber("%REMAINING", movementPointsRemaining());
	}

	return output;
}

MetaString CGHeroInstance::getExperienceDescription() const
{
	if(!canGainExperience())
	{
		MetaString text = MetaString::createFromTextID("core.genrltxt.1"); //can gain no more XP
		text.replaceTextID(getNameTextID());
		return text;
	}

	MetaString text = MetaString::createFromTextID("core.genrltxt.2");
	text.replaceNumber(level);
	text.replaceNumber(LIBRARY->heroh->reqExp(level + 1));
	text.replaceNumber(exp);
	return text;
}

ui8 CGHeroInstance::maxlevelsToMagicSchool() const
{
	return getHeroClass()->isMagicHero() ? 3 : 4;
}
ui8 CGHeroInstance::maxlevelsToWisdom() const
{
	return getHeroClass()->isMagicHero() ? 3 : 6;
}

void CGHeroInstance::pickRandomObject(IGameRandomizer & gameRandomizer)
{
	assert(ID == Obj::HERO || ID == Obj::PRISON || ID == Obj::RANDOM_HERO);

	if (ID == Obj::RANDOM_HERO)
	{
		auto & gameState = cb->gameState();
		auto selectedHero = gameState.pickNextHeroType(gameRandomizer.getDefault(), getOwner());

		ID = Obj::HERO;
		subID = selectedHero;
		if(const auto predefined = gameState.getMap().tryTakeFromHeroPool(selectedHero))
			adoptPredefinedSettings(gameState.getMap(), *predefined);
		randomizeArmy(getHeroClass()->faction);
	}

	auto oldSubID = subID;

	// to find object handler we must use heroClass->id
	// after setType subID used to store unique hero identify id. Check issue 2277 for details
	// exclude prisons which should use appearance as set in map, via map editor or RMG
	if (ID != Obj::PRISON)
		setType(ID, getHeroClass()->getIndex());

	this->subID = oldSubID;
}

void CGHeroInstance::adoptPredefinedSettings(CMap & map, CGHeroInstance & predefined)
{
	if(exp == UNINITIALIZED_EXPERIENCE)
		exp = predefined.exp;
	if(!mapLevel)
		mapLevel = predefined.mapLevel;
	if(gender == EHeroGender::DEFAULT)
		gender = predefined.gender;
	if(biographyCustomTextId.empty())
		biographyCustomTextId = predefined.biographyCustomTextId;
	if(secSkills.size() == 1 && secSkills.front().first == SecondarySkill::NONE)
		secSkills = predefined.secSkills;

	if(!hasBonusFrom(BonusSource::HERO_BASE_SKILL) && predefined.hasBonusFrom(BonusSource::HERO_BASE_SKILL))
	{
		for(const auto & skill : PrimarySkill::ALL_SKILLS())
			pushPrimSkill(skill, predefined.getBasePrimarySkillValue(skill));
	}

	const bool hasOwnArtifacts = vstd::contains(spells, SpellID::SPELLBOOK_PRESET) || !artifactsWorn.empty() || !artifactsInBackpack.empty();
	const bool hasOwnSpells = vstd::contains(spells, SpellID::PRESET);

	if(!hasOwnArtifacts)
	{
		std::vector<ArtifactPosition> wornSlots;
		for(const auto & [slot, info] : predefined.artifactsWorn)
		{
			if(!info.locked)
				wornSlots.push_back(slot);
		}

		for(const auto & slot : wornSlots)
			map.moveArtifactInstance(predefined, slot, *this, slot);

		while(!predefined.artifactsInBackpack.empty())
			map.moveArtifactInstance(predefined, ArtifactPosition::BACKPACK_START, *this, ArtifactPosition::BACKPACK_START + artifactsInBackpack.size());
	}

	for(const auto & spell : predefined.spells)
	{
		if(spell == SpellID::SPELLBOOK_PRESET ? !hasOwnArtifacts : !hasOwnSpells)
			spells.insert(spell);
	}
}

void CGHeroInstance::recreateSecondarySkillsBonuses()
{
	auto secondarySkillsBonuses = getBonusesFrom(BonusSource::SECONDARY_SKILL);
	for(const auto & bonus : *secondarySkillsBonuses)
		removeBonus(bonus);

	for(const auto & skill_info : secSkills)
		if(skill_info.second > 0)
			updateSkillBonus(SecondarySkill(skill_info.first), skill_info.second);
}

void CGHeroInstance::updateSkillBonus(const SecondarySkill & which, int val)
{
	removeBonuses(Selector::source(BonusSource::SECONDARY_SKILL, BonusSourceID(which)));

	if(val > 0)
	{
		auto skillBonus = (*LIBRARY->skillh)[which]->at(val).effects;
		for(const auto& b : skillBonus)
			addNewBonus(std::make_shared<Bonus>(*b));
	}
}

void CGHeroInstance::setPropertyDer(ObjProperty what, ObjPropertyID identifier)
{
	if(what == ObjProperty::PRIMARY_STACK_COUNT)
		setStackCount(SlotID(0), identifier.getNum());
}

int CGHeroInstance::getPrimSkillLevel(PrimarySkill id) const
{
	return primarySkills.getSkill(id);
}

double CGHeroInstance::getFightingStrength() const
{
	const auto & skillValues = primarySkills.getSkills();
	return sqrt((1.0 + 0.05*skillValues[PrimarySkill::ATTACK.getNum()]) * (1.0 + 0.05*skillValues[PrimarySkill::DEFENSE.getNum()]));
}

double CGHeroInstance::getMagicStrength() const
{
	const auto & skillValues = primarySkills.getSkills();
	if (!hasSpellbook())
		return 1;
	bool atLeastOneCombatSpell = false;
	for (auto spell : spells)
	{
		if (spell.toSpell()->isCombat())
		{
			atLeastOneCombatSpell = true;
			break;
		}
	}
	if (!atLeastOneCombatSpell)
		return 1;
	return sqrt((1.0 + 0.05*skillValues[PrimarySkill::KNOWLEDGE.getNum()] * mana / manaLimit()) * (1.0 + 0.05*skillValues[PrimarySkill::SPELL_POWER.getNum()] * mana / manaLimit()));
}

double CGHeroInstance::getHeroStrength() const
{
	return getFightingStrength() * getMagicStrength();
}

uint64_t CGHeroInstance::getValueForDiplomacy() const
{
	// H3 formula for hero strength when considering diplomacy skill
	uint64_t armyStrength = getArmyStrengthPerceivedByOthers();
	double heroStrength = sqrt(
		(1.0 + 0.05 * getPrimSkillLevel(PrimarySkill::ATTACK)) *
		(1.0 + 0.05 * getPrimSkillLevel(PrimarySkill::DEFENSE))
		);

	return heroStrength * armyStrength;
}

uint64_t CGHeroInstance::getArmyStrengthPerceivedByOthers() const
{
	uint64_t armyStrength = getArmyStrength();

	// artifacts such as Diplomat's Cloak make hero army look stronger or weaker than it is
	for(const auto matchingBonuses = getBonusesOfType(BonusType::DIPLOMACY_ARMY_STRENGTH_MULTIPLIER); const auto & bonus : *matchingBonuses)
		armyStrength = armyStrength * bonus->val / 100;

	return armyStrength;
}

bool CGHeroInstance::compareCampaignValue(const CGHeroInstance * left, const CGHeroInstance * right)
{
	// https://heroes.thelazy.net/index.php/Power_rating

	uint32_t leftLevel = left->level;
	uint64_t leftExperience = left->exp;
	uint32_t leftPrimary = left->getPrimSkillLevel(PrimarySkill::ATTACK) + left->getPrimSkillLevel(PrimarySkill::DEFENSE) + left->getPrimSkillLevel(PrimarySkill::SPELL_POWER) + left->getPrimSkillLevel(PrimarySkill::KNOWLEDGE);
	uint32_t leftPrimaryAndLevel = leftPrimary + leftLevel;

	uint32_t rightLevel = right->level;
	uint64_t rightExperience = right->exp;
	uint32_t rightPrimary = right->getPrimSkillLevel(PrimarySkill::ATTACK) + right->getPrimSkillLevel(PrimarySkill::DEFENSE) + right->getPrimSkillLevel(PrimarySkill::SPELL_POWER) + right->getPrimSkillLevel(PrimarySkill::KNOWLEDGE);
	uint32_t rightPrimaryAndLevel = rightPrimary + rightLevel;

	if (leftPrimaryAndLevel != rightPrimaryAndLevel)
		return leftPrimaryAndLevel > rightPrimaryAndLevel;

	if (leftLevel != rightLevel)
		return leftLevel > rightLevel;

	if (leftExperience != rightExperience)
		return leftExperience > rightExperience;

	return left->getHeroTypeID() > right->getHeroTypeID();
}

ui64 CGHeroInstance::estimateHeroCombatValue() const
{
	return static_cast<ui64>(getHeroStrength() * estimateCombatValue());
}

bool CGHeroInstance::canGainExperience() const
{
	return !cannotGainExperience && level < cb->getHeroLevelLimit();
}

TExpType CGHeroInstance::calculateXp(TExpType exp) const
{
	return static_cast<TExpType>(exp * (valOfBonuses(BonusType::HERO_EXPERIENCE_GAIN_PERCENT)) / 100.0);
}

int32_t CGHeroInstance::getCasterUnitId() const
{
	return id.getNum();
}

int32_t CGHeroInstance::getSpellSchoolLevel(const spells::Spell * spell, SpellSchool * outSelectedSchool) const
{
	int32_t skill = -1; //skill level

	spell->forEachSchool([&, this](const SpellSchool & cnf, bool & stop)
	{
		int32_t thisSchool = magicSchoolMastery.getMastery(cnf); //FIXME: Bonus shouldn't be additive (Witchking Artifacts : Crown of Skies)
		if(thisSchool > skill)
		{
			skill = thisSchool;
			if(outSelectedSchool)
				*outSelectedSchool = cnf;
		}
	});

	vstd::amax(skill, magicSchoolMastery.getMastery(SpellSchool::ANY)); //any school bonus
	vstd::amax(skill, valOfBonuses(BonusType::SPELL, BonusSubtypeID(spell->getId()))); //given by artifact or other effect

	vstd::amax(skill, 0); //in case we don't know any school
	vstd::amin(skill, 3);
	return skill;
}

int64_t CGHeroInstance::getSpellBonus(const spells::Spell * spell, int64_t base, const battle::Unit * affectedStack) const
{
	//applying sorcery secondary skill

	if(spell->isMagical())
		base = static_cast<int64_t>(base * (valOfBonuses(BonusType::SPELL_DAMAGE, BonusSubtypeID(SpellSchool::ANY))) / 100.0);

	base = static_cast<int64_t>(base * (100 + valOfBonuses(BonusType::SPECIFIC_SPELL_DAMAGE, BonusSubtypeID(spell->getId()))) / 100.0);

	int maxSchoolBonus = 0;

	spell->forEachSchool([&maxSchoolBonus, this](const SpellSchool & cnf, bool & stop)
	{
		vstd::amax(maxSchoolBonus, valOfBonuses(BonusType::SPELL_DAMAGE, BonusSubtypeID(cnf)));
	});

	base = static_cast<int64_t>(base * (100 + maxSchoolBonus) / 100.0);

	if(affectedStack) //Hero specials like Solmyr, Deemer
	{
		const int targetLevel = affectedStack->creatureLevel();
		const int assumedLevel = std::max(targetLevel, 1);
		int spellLevPercent = 0;

		// legacy: value is pre-multiplied by hero level (TIMES_HERO_LEVEL), so rounding is multiply-first; kept unchanged for compatibility
		spellLevPercent += valOfBonuses(BonusType::SPECIAL_SPELL_LEV, BonusSubtypeID(spell->getId())) / assumedLevel;

		// scaling specialty: raw percent per step with H3-correct divide-first rounding; treat level-0 units (war machines) as level 1
		spellLevPercent += valOfBonuses(BonusType::SPECIAL_SPELL_SCALING, BonusSubtypeID(spell->getId())) * (level / assumedLevel);

		base = static_cast<int64_t>(base * static_cast<double>(100 + spellLevPercent) / 100.0);
	}

	return base;
}

int64_t CGHeroInstance::getSpecificSpellBonus(const spells::Spell * spell, int64_t base) const
{
	base = static_cast<int64_t>(base * (100 + valOfBonuses(BonusType::SPECIFIC_SPELL_DAMAGE, BonusSubtypeID(spell->getId()))) / 100.0);
	return base;
}

int32_t CGHeroInstance::getEffectLevel(const spells::Spell * spell) const
{
	return getSpellSchoolLevel(spell);
}

int32_t CGHeroInstance::getEffectPower(const spells::Spell * spell) const
{
	return getPrimSkillLevel(PrimarySkill::SPELL_POWER);
}

int32_t CGHeroInstance::getEnchantPower(const spells::Spell * spell) const
{
	int32_t spellpower = getPrimSkillLevel(PrimarySkill::SPELL_POWER);
	int32_t durationCommon = valOfBonuses(BonusType::SPELL_DURATION, BonusSubtypeID());
	int32_t durationSpecific = valOfBonuses(BonusType::SPELL_DURATION, BonusSubtypeID(spell->getId()));

	return spellpower + durationCommon + durationSpecific;
}

int64_t CGHeroInstance::getEffectValue(const spells::Spell * spell) const
{
	return 0;
}

int64_t CGHeroInstance::getEffectRange(const spells::Spell * spell) const
{
	return 0;
}

PlayerColor CGHeroInstance::getCasterOwner() const
{
	return tempOwner;
}

std::string CGHeroInstance::getCasterNameTextID() const
{
	return getNameTextID();
}

void CGHeroInstance::getCastDescription(const spells::Spell * spell, const battle::Units & attacked, MetaString & text) const
{
	const bool singleTarget = attacked.size() == 1;
	const int textIndex = singleTarget ? 195 : 196;

	text.appendLocalString(EMetaText::GENERAL_TXT, textIndex);
	text.replaceTextID(getCasterNameTextID());
	text.replaceName(spell->getId());
	if(singleTarget)
		attacked.at(0)->addNameReplacement(text, 2);
}

const CGHeroInstance * CGHeroInstance::getHeroCaster() const
{
	return this;
}

void CGHeroInstance::spendMana(ServerCallback * server, const int spellCost) const
{
	if(spellCost != 0)
	{
		SetMana sm;
		sm.mode = ChangeValueMode::RELATIVE;
		sm.hid = id;
		sm.val = -spellCost;

		server->apply(sm);
	}
}

static bool castableWithoutSpellbook(const Bonus & spellBonus)
{
	return spellBonus.parameters && spellBonus.parameters->toCustom<bool>();
}

/// H3 checks for spellbook only in combat, so adventure spells from artifacts such as scrolls work without it
static bool bonusSpellsNeedSpellbook(const CGHeroInstance & hero, const spells::Spell * spell)
{
	return !spell->isAdventure() || !hero.cb->getSettings().getBoolean(EGameSettings::SPELLS_H3_BUG_ADVENTURE_SPELLS_WITHOUT_SPELLBOOK);
}

bool CGHeroInstance::canCastSpells() const
{
	if(hasSpellbook())
		return true;

	return std::ranges::any_of(*getBonusesOfType(BonusType::SPELL), [](const auto & bonus){ return castableWithoutSpellbook(*bonus); });
}

bool CGHeroInstance::canCastAdventureSpells() const
{
	if(canCastSpells())
		return true;

	if(!cb->getSettings().getBoolean(EGameSettings::SPELLS_H3_BUG_ADVENTURE_SPELLS_WITHOUT_SPELLBOOK))
		return false;

	return hasBonusOfType(BonusType::SPELL) || hasBonusOfType(BonusType::SPELLS_OF_SCHOOL) || hasBonusOfType(BonusType::SPELLS_OF_LEVEL);
}

bool CGHeroInstance::canCastThisSpell(const spells::Spell * spell) const
{
	const bool inSpellBook = spellbookContainsSpell(spell->getId()) && hasSpellbook();

	if(spell->isSpecial())
	{
		const bool spellbook = hasSpellbook() || !bonusSpellsNeedSpellbook(*this, spell);
		return std::ranges::any_of(*getBonusesOfType(BonusType::SPELL, spell->getId()), [spellbook](const auto & bonus){ return spellbook || castableWithoutSpellbook(*bonus); });
	}
	else if(!cb->isAllowed(spell->getId()))
	{
		if(inSpellBook)
		{
			//hero has this spell in spellbook
			//it is normal if set in map editor, but trace it to possible debug of magic guild
			logGlobal->trace("Banned spell %s in spellbook.", spell->getNameTextID());
		}
	}
	return !getSourcesForSpell(spell->getId()).empty();
}

bool CGHeroInstance::isSpellLevelBlocked(const spells::Spell * spell) const
{
	const auto levelLimits = getBonusesOfType(BonusType::BLOCK_MAGIC_ABOVE);
	return !levelLimits->empty() && spell->getLevel() > levelLimits->totalValue();
}

bool CGHeroInstance::isSpellLevelBlockedOn(const spells::Spell * spell, BattleField terrain) const
{
	// bonuses of the special terrain the hero stands on now are replaced by the bonuses of the given terrain
	BonusList levelLimits;
	for(const auto matchingBonuses = getBonusesOfType(BonusType::BLOCK_MAGIC_ABOVE); const auto & bonus : *matchingBonuses)
		if(bonus->source != BonusSource::TERRAIN_OVERLAY)
			levelLimits.push_back(bonus);

	if(terrain != BattleField::NONE)
		for(const auto & bonus : terrain.getInfo()->bonuses)
			if(bonus->type == BonusType::BLOCK_MAGIC_ABOVE)
				levelLimits.push_back(bonus);

	return !levelLimits.empty() && spell->getLevel() > levelLimits.totalValue();
}

bool CGHeroInstance::canLearnSpell(const spells::Spell * spell, bool allowBanned) const
{
	if(!hasSpellbook())
		return false;

	if(spell->getLevel() > maxSpellLevel()) //not enough wisdom
		return false;

	if(vstd::contains(spells, spell->getId()))//already known
		return false;

	if(spell->isSpecial())
	{
		logGlobal->warn("Hero %s try to learn special spell %s", nodeName(), spell->getNameTextID());
		return false;//special spells can not be learned
	}

	if(spell->isCreatureAbility())
	{
		logGlobal->warn("Hero %s try to learn creature spell %s", nodeName(), spell->getNameTextID());
		return false;//creature abilities can not be learned
	}

	if(!allowBanned && !cb->isAllowed(spell->getId()))
	{
		logGlobal->warn("Hero %s try to learn banned spell %s", nodeName(), spell->getNameTextID());
		return false;//banned spells should not be learned
	}

	return true;
}

/**
 * Calculates what creatures and how many to be raised from a battle.
 * @param battleResult The results of the battle.
 * @return Returns a pair with the first value indicating the ID of the creature
 * type and second value the amount. Both values are returned as -1 if necromancy
 * could not be applied.
 */
CStackBasicDescriptor CGHeroInstance::calculateNecromancy (const BattleResult &battleResult) const
{
	TConstBonusListPtr improvedNecromancy = getBonusesOfType(BonusType::IMPROVED_NECROMANCY);

	// need skill or cloak of undead king - lesser artifacts don't work without skill
	if (improvedNecromancy->empty())
		return CStackBasicDescriptor();

	bool hasRaisedUnitsBonus = hasBonusOfType(BonusType::UNDEAD_RAISE_PERCENTAGE);
	int raisedUnitsPercentage = std::clamp(valOfBonuses(BonusType::UNDEAD_RAISE_PERCENTAGE), 0, 100);
	if(raisedUnitsPercentage == 0 && !hasRaisedUnitsBonus)
		return CStackBasicDescriptor();

	const std::map<CreatureID,si32> &casualties = battleResult.casualties[CBattleInfoEssentials::otherSide(battleResult.winner)];
	if(casualties.empty())
		return CStackBasicDescriptor();

	// figure out what to raise - pick strongest creature meeting requirements
	int necromancerPower = improvedNecromancy->totalValue();

	// filter out bonuses that can not be used - e.g. hero has necromancy from a temporary source,
	// but his necromancy power is not enough for any of the available raise types
	std::vector<std::shared_ptr<Bonus>> availableBonuses;
	for(const std::shared_ptr<Bonus> & bonus : *improvedNecromancy)
	{
		// addInfo[0] = required necromancy skill
		// MOD COMPATIBILITY: Bonus::convertAddInfo stored multi-element legacy addInfo
		// as std::vector<int32_t> regardless of bonus type; saves taken with that bug
		// keep the wrong variant after re-save. Fall back to the first vector element.
		int requiredSkill = 0;
		if(bonus->parameters)
		{
			try
			{
				requiredSkill = bonus->parameters->toNumber();
			}
			catch(const std::runtime_error &)
			{
				const auto & vec = bonus->parameters->toVector();
				if(!vec.empty())
					requiredSkill = vec.front();
			}
		}
		if(bonus->parameters && requiredSkill > necromancerPower)
			continue;

		if(!bonus->subtype.as<CreatureID>().hasValue())
			continue;

		availableBonuses.push_back(bonus);
	}

	// nothing to raise - skip necromancy entirely
	if(availableBonuses.empty())
		return CStackBasicDescriptor();

	// pick best bonus available
	CreatureID bestCreature = CreatureID::NONE;
	for(const std::shared_ptr<Bonus> & newPick : availableBonuses)
	{
		CreatureID newCreature = newPick->subtype.as<CreatureID>();

		if(!bestCreature.hasValue())
		{
			bestCreature = newCreature;
		}
		else
		{
			auto quality = [](CreatureID pick) -> std::tuple<int, int>
			{
				const auto * c = pick.toCreature();
				return std::tuple<int, int> {c->getLevel(), static_cast<int>(c->getFullRecruitCost().marketValue())};
			};
			if(quality(bestCreature) < quality(newCreature))
				bestCreature = newCreature;
		}
	}

	assert(bestCreature != CreatureID::NONE);
	CreatureID selectedCreature = bestCreature;

	// raise upgraded creature (at 2/3 rate) if no space available otherwise
	if(getSlotFor(selectedCreature) == SlotID())
	{
		for (const auto & slot : Slots())
		{
			if (slot.second->getCreature()->isUpgradeOf(selectedCreature))
			{
				selectedCreature = slot.second->getCreatureID();
				break;
			}
		}
	}

	// calculate number of creatures raised - killed units contribute proportionally to their health, up to health of raised creature
	const double raisedUnitHealth = selectedCreature.toCreature()->getMaxHealth();
	double raisedUnits = 0;
	for(const auto & casualty : casualties)
	{
		const CCreature * c = casualty.first.toCreature();
		double raisedFromCasualty = std::min(c->getMaxHealth() / raisedUnitHealth, 1.0) * casualty.second * raisedUnitsPercentage;

		if (bestCreature != selectedCreature)
			raisedUnits += raisedFromCasualty * 2 / 3 / 100;
		else
			raisedUnits += raisedFromCasualty / 100;
	}

	return CStackBasicDescriptor(selectedCreature, std::max(static_cast<int>(raisedUnits), 1));
}

int CGHeroInstance::getSightRadius() const
{
	int baseValue = LIBRARY->engineSettings()->getInteger(EGameSettings::HEROES_BASE_SCOUNTING_RANGE);
	return applyBonuses(BonusType::SIGHT_RADIUS, baseValue);
}

si32 CGHeroInstance::manaRegain() const
{
	int percentageRegeneration = valOfBonuses(BonusType::MANA_PERCENTAGE_REGENERATION);
	int regeneratedByPercentage = manaLimit() * percentageRegeneration / 100;
	int regeneratedByValue = valOfBonuses(BonusType::MANA_REGENERATION);

	return std::max(regeneratedByValue, regeneratedByPercentage);
}

si32 CGHeroInstance::getManaNewTurn() const
{
	if(getVisitedTown() && getVisitedTown()->hasBuilt(BuildingID::MAGES_GUILD_1))
	{
		//if hero starts turn in town with mage guild - restore all mana
		return std::max(mana, manaLimit());
	}
	si32 res = mana + manaRegain();
	res = std::min(res, manaLimit());
	res = std::max(res, mana);
	res = std::max(res, 0);
	return res;
}

// /**
//  * Places an artifact in hero's backpack. If it's a big artifact equips it
//  * or discards it if it cannot be equipped.
//  */
// void CGHeroInstance::giveArtifact (ui32 aid) //use only for fixed artifacts
// {
// 	CArtifact * const artifact = (*LIBRARY->arth)[aid]; //pointer to constant object
// 	CArtifactInstance *ai = CArtifactInstance::createNewArtifactInstance(artifact);
// 	ai->putAt(this, ai->firstAvailableSlot(this));
// }

BoatId CGHeroInstance::getBoatType() const
{
	return BoatId(LIBRARY->townh->getById(getHeroClass()->faction)->getBoatType());
}

EPathfindingLayer CGHeroInstance::getBoatLayer() const
{
	return EPathfindingLayer::SAIL;
}

void CGHeroInstance::getOutOffsets(std::vector<int3> &offsets) const
{
	offsets = {
		{0, -1, 0},
		{+1, -1, 0},
		{+1, 0, 0},
		{+1, +1, 0},
		{0, +1, 0},
		{-1, +1, 0},
		{-1, 0, 0},
		{-1, -1, 0},
	};
}

const IObjectInterface * CGHeroInstance::getObject() const
{
	return this;
}

int32_t CGHeroInstance::getSpellCost(const spells::Spell * sp) const
{
	return sp->getCost(getSpellSchoolLevel(sp));
}

void CGHeroInstance::pushPrimSkill( PrimarySkill which, int val )
{
	auto sel = Selector::typeSubtype(BonusType::PRIMARY_SKILL, BonusSubtypeID(which))
		.And(Selector::sourceType()(BonusSource::HERO_BASE_SKILL));

	removeBonuses(sel);
	addNewBonus(std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::PRIMARY_SKILL, BonusSource::HERO_BASE_SKILL, val, BonusSourceID(id), BonusSubtypeID(which)));
}

EAlignment CGHeroInstance::getAlignment() const
{
	return getHeroClass()->getAlignment();
}

void CGHeroInstance::initExp(vstd::RNG & rand)
{
	exp = rand.nextInt(40, 89);
}

std::string CGHeroInstance::nodeName() const
{
	return "Hero " + getNameTextID();
}

si32 CGHeroInstance::manaLimit() const
{
	return getPrimSkillLevel(PrimarySkill::KNOWLEDGE) * manaPerKnowledgeCached.getValue() / 100;
}

HeroTypeID CGHeroInstance::getPortraitSource() const
{
	if (customPortraitSource.isValid())
		return customPortraitSource;
	else
		return getHeroTypeID();
}

int32_t CGHeroInstance::getIconIndex() const
{
	return getPortraitSource().toEntity(LIBRARY)->getIconIndex();
}

std::string CGHeroInstance::getClassNameTextID() const
{
	if (isCampaignGem())
		return "core.genrltxt.735";
	return getHeroClass()->getNameTextID();
}

std::string CGHeroInstance::getNameTextID() const
{
	if (!nameCustomTextId.empty())
		return nameCustomTextId;
	if (getHeroTypeID().hasValue())
		return getHeroType()->getNameTextID();

	// FIXME: called by logging from some specialties (mods?) before type is set on deserialization
	// assert(0);
	return "";
}

std::string CGHeroInstance::getBiographyTextID() const
{
	if (!biographyCustomTextId.empty())
		return biographyCustomTextId;
	if (getHeroTypeID().hasValue())
		return getHeroType()->getBiographyTextID();
	
	return ""; //for random hero
}

CGHeroInstance::ArtPlacementMap CGHeroInstance::putArtifact(const ArtifactPosition & pos, const CArtifactInstance * art)
{
	assert(art->canBePutAt(this, pos));

	if(ArtifactUtils::isSlotEquipment(pos))
		attachToSource(*art);
	return CArtifactSet::putArtifact(pos, art);
}

void CGHeroInstance::removeArtifact(const ArtifactPosition & pos)
{
	auto art = getArt(pos);
	assert(art);

	CArtifactSet::removeArtifact(pos);
	if(ArtifactUtils::isSlotEquipment(pos))
		detachFromSource(*art);
}

bool CGHeroInstance::hasSpellbook() const
{
	return getArt(ArtifactPosition::SPELLBOOK);
}

void CGHeroInstance::addSpellToSpellbook(const SpellID & spell)
{
	spells.insert(spell);
}

void CGHeroInstance::removeSpellFromSpellbook(const SpellID & spell)
{
	spells.erase(spell);
}

bool CGHeroInstance::spellbookContainsSpell(const SpellID & spell) const
{
	return vstd::contains(spells, spell);
}

std::vector<BonusSourceID> CGHeroInstance::getSourcesForSpell(const SpellID & spellId) const
{
	std::vector<BonusSourceID> sources;
	const bool spellbook = hasSpellbook();
	const bool bonusesCastable = spellbook || !bonusSpellsNeedSpellbook(*this, spellId.toSpell());

	if(spellbook && spellbookContainsSpell(spellId))
		sources.emplace_back(getArt(ArtifactPosition::SPELLBOOK)->getId());

	for(const auto matchingBonuses = getBonusesOfType(BonusType::SPELL, spellId); const auto & bonus : *matchingBonuses)
		if(bonusesCastable || castableWithoutSpellbook(*bonus))
			sources.emplace_back(bonus->sid);

	if(!bonusesCastable)
		return sources;

	bool tomesGrantBannedSpells = cb->getSettings().getBoolean(EGameSettings::SPELLS_TOMES_GRANT_BANNED_SPELLS);

	if (tomesGrantBannedSpells || cb->isAllowed(spellId))
	{
		const auto spell = spellId.toSpell();
		spell->forEachSchool([this, &sources](const SpellSchool & cnf, bool & stop)
		{
			for(const auto matchingBonuses = getBonusesOfType(BonusType::SPELLS_OF_SCHOOL, cnf); const auto & bonus : *matchingBonuses)
				sources.emplace_back(bonus->sid);
		});

		for(const auto matchingBonuses = getBonusesOfType(BonusType::SPELLS_OF_LEVEL, BonusCustomSubtype::spellLevel(spell->getLevel())); const auto & bonus : *matchingBonuses)
			sources.emplace_back(bonus->sid);
	}

	return sources;
}

void CGHeroInstance::removeSpellbook()
{
	spells.clear();

	if(hasSpellbook())
	{
		cb->gameState().getMap().removeArtifactInstance(*this, ArtifactPosition::SPELLBOOK);
	}
}

void CGHeroInstance::removeAllSpells()
{
	spells.clear();
}

const std::set<SpellID> & CGHeroInstance::getSpellsInSpellbook() const
{
	return spells;
}

int CGHeroInstance::maxSpellLevel() const
{
	return std::min(GameConstants::SPELL_LEVELS, valOfBonuses(BonusType::MAX_LEARNABLE_SPELL_LEVEL));
}

bool CGHeroInstance::inBoat() const
{
	return boardedBoat.hasValue();
}

const CGBoat * CGHeroInstance::getBoat() const
{
	if (boardedBoat.hasValue())
		return dynamic_cast<const CGBoat*>(cb->getObjInstance(boardedBoat));
	return nullptr;
}

CGBoat * CGHeroInstance::getBoat()
{
	if (boardedBoat.hasValue())
		return dynamic_cast<CGBoat*>(cb->gameState().getObjInstance(boardedBoat));
	return nullptr;
}

void CGHeroInstance::setBoat(CGBoat* newBoat)
{
	if (newBoat)
	{
		boardedBoat = newBoat->id;
		attachTo(*newBoat);
		newBoat->setBoardedHero(this);
	}
	else if (boardedBoat.hasValue())
	{
		auto oldBoat = getBoat();
		boardedBoat = {};
		detachFrom(*oldBoat);
		oldBoat->setBoardedHero(nullptr);
	}
}

void CGHeroInstance::restoreBonusSystem(CGameState & gs)
{
	CArmedInstance::restoreBonusSystem(gs);
	artDeserializationFix(gs, this);
	if (commander)
		commander->artDeserializationFix(gs, this->commander.get());
	if (boardedBoat.hasValue())
	{
		auto boat = gs.getObjInstance(boardedBoat);
		if (boat)
			attachTo(dynamic_cast<CGBoat&>(*boat));
	}

	// battle participants are detached from special terrain until the battle ends
	const auto * battle = gs.getBattle(getOwner());
	if(!battle || (battle->getSide(BattleSide::ATTACKER).heroID != id && battle->getSide(BattleSide::DEFENDER).heroID != id))
		updateSpecialTerrain(gs);
}

void CGHeroInstance::attachToBonusSystem(CGameState & gs)
{
	CArmedInstance::attachToBonusSystem(gs);
	updateSpecialTerrain(gs);
}

void CGHeroInstance::detachFromBonusSystem(CGameState & gs)
{
	leaveSpecialTerrain(gs);
	CArmedInstance::detachFromBonusSystem(gs);
}

void CGHeroInstance::updateSpecialTerrain(CGameState & gs)
{
	// prisons are heroes too, but are not affected by terrain
	BattleField newTerrain = ID == Obj::HERO ? gs.getSpecialTerrainAt(visitablePos()) : BattleField::NONE;

	if(newTerrain == specialTerrain)
		return;

	leaveSpecialTerrain(gs);
	specialTerrain = newTerrain;
	if(specialTerrain != BattleField::NONE)
		attachTo(gs.getSpecialTerrainNode(specialTerrain));
}

void CGHeroInstance::leaveSpecialTerrain(CGameState & gs)
{
	if(specialTerrain != BattleField::NONE)
		detachFrom(gs.getSpecialTerrainNode(specialTerrain));
	specialTerrain = BattleField::NONE;
}

CBonusSystemNode & CGHeroInstance::whereShouldBeAttached(CGameState & gs)
{
	if(visitedTown.hasValue())
	{
		auto town = gs.getTown(visitedTown);
		return town->townAndVis;
	}
	else
		return CArmedInstance::whereShouldBeAttached(gs);
}

int CGHeroInstance::movementPointsAfterEmbark(int MPsBefore, int basicCost, EPathfindingLayer sourceLayer, EPathfindingLayer destinationLayer, const TurnInfo * ti) const
{
	const bool usesAirship = sourceLayer == EPathfindingLayer::AVIATE || destinationLayer == EPathfindingLayer::AVIATE;
	const bool hasFreeBoarding = ti->hasFreeShipBoarding(usesAirship ? EPathfindingLayer::AVIATE : EPathfindingLayer::SAIL);
	if(!hasFreeBoarding)
		return 0;

	const int sourceMaxMovePoints = ti->getMaxMovePoints(sourceLayer);
	const int destinationMaxMovePoints = ti->getMaxMovePoints(destinationLayer);
	const int ret = static_cast<int>((MPsBefore - basicCost) * static_cast<double>(destinationMaxMovePoints) / sourceMaxMovePoints);
	return ret;
}

EDiggingStatus CGHeroInstance::diggingStatus() const
{
	if(static_cast<int>(movement) < movementPointsLimit())
		return EDiggingStatus::LACK_OF_MOVEMENT;
	if(!ArtifactID(ArtifactID::GRAIL).toArtifact()->canBePutAt(this))
		return EDiggingStatus::BACKPACK_IS_FULL;
	return cb->getTileDigStatus(visitablePos());
}

ArtBearer CGHeroInstance::bearerType() const
{
	return ArtBearer::HERO;
}

void CGHeroInstance::setPrimarySkill(PrimarySkill primarySkill, si64 value, ChangeValueMode mode)
{
	auto skill = getLocalBonus(Selector::type()(BonusType::PRIMARY_SKILL)
		.And(Selector::subtype()(BonusSubtypeID(primarySkill)))
		.And(Selector::sourceType()(BonusSource::HERO_BASE_SKILL)));
	assert(skill);

	if(mode == ChangeValueMode::ABSOLUTE)
	{
		skill->val = static_cast<si32>(value);
	}
	else
	{
		skill->val += static_cast<si32>(value);
	}
	nodeHasChanged();
}

void CGHeroInstance::setExperience(si64 value, ChangeValueMode mode)
{
	if(mode == ChangeValueMode::ABSOLUTE)
	{
		exp = value;
	}
	else
	{
		exp += value;
	}
}

bool CGHeroInstance::gainsLevel() const
{
	return level < cb->getHeroLevelLimit() && exp >= static_cast<TExpType>(LIBRARY->heroh->reqExp(level+1));
}

TExpType CGHeroInstance::experienceToGainLevels(ui32 levels) const
{
	// with level-ups still pending, experience is already past the current level
	const ui32 currentLevel = std::max(level, LIBRARY->heroh->level(exp));
	const ui32 targetLevel = std::min(currentLevel + levels, cb->getHeroLevelLimit());
	if(targetLevel <= currentLevel)
		return 0;

	return LIBRARY->heroh->reqExp(targetLevel) - LIBRARY->heroh->reqExp(currentLevel);
}

void CGHeroInstance::levelUp()
{
	++level;
	//update specialty and other bonuses that scale with level
	nodeHasChanged();
}

void CGHeroInstance::attachCommanderToArmy()
{
	if (commander)
		commander->setArmy(this);
}

void CGHeroInstance::levelUpAutomaticallyOnce(IGameRandomizer & gameRandomizer)
{
	const auto primarySkill = gameRandomizer.rollPrimarySkillForLevelup(this);
	const auto proposedSecondarySkills = gameRandomizer.rollSecondarySkills(this);

	// level is raised before the skill is picked, as on server
	levelUp();
	setPrimarySkill(primarySkill, 1, ChangeValueMode::RELATIVE);
	if(!proposedSecondarySkills.empty())
	{
		const auto & chosenSkill = proposedSecondarySkills.front();
		setSecSkillLevel(chosenSkill, 1, ChangeValueMode::RELATIVE);
		if(chosenSkill.toSkill()->grantsLevelUp())
			exp += experienceToGainLevels(1);
	}
}

void CGHeroInstance::levelUpAutomatically(IGameRandomizer & gameRandomizer)
{
	while(gainsLevel())
		levelUpAutomaticallyOnce(gameRandomizer);
}

void CGHeroInstance::initializeMapSpecifiedLevel(IGameRandomizer & gameRandomizer)
{
	assert(mapLevel.has_value());
	assert(mapLevel->level > 0);

	const auto [targetLevel, addSkills] = *mapLevel;
	mapLevel.reset();

	if(exp == UNINITIALIZED_EXPERIENCE)
		exp = 0;

	if(addSkills && !cannotGainExperience)
	{
		const ui32 automaticLevelLimit = std::min(targetLevel, cb->getHeroLevelLimit());
		while(level < automaticLevelLimit)
			levelUpAutomaticallyOnce(gameRandomizer);
	}

	if(level < targetLevel)
	{
		level = targetLevel;
		nodeHasChanged();
	}

	// A HotA hero with cannotGainXP is a map-authored final snapshot, its experience is kept as is
	if(!cannotGainExperience && targetLevel <= LIBRARY->heroh->maxSupportedLevel())
		exp = std::max(exp, LIBRARY->heroh->reqExp(targetLevel));
}

bool CGHeroInstance::hasVisions(const CGObjectInstance * target, BonusSubtypeID subtype) const
{
	//VISIONS spell support
	const int visionsMultiplier = valOfBonuses(BonusType::VISIONS, subtype);

	int visionsRange =  visionsMultiplier * getPrimSkillLevel(PrimarySkill::SPELL_POWER);

	if (visionsMultiplier > 0)
		vstd::amax(visionsRange, 3); //minimum range is 3 tiles, but only if VISIONS bonus present

	const int distance = static_cast<int>(target->anchorPos().dist2d(visitablePos()));

	//logGlobal->debug(boost::str(boost::format("Visions: dist %d, mult %d, range %d") % distance % visionsMultiplier % visionsRange));

	return (distance < visionsRange) && (target->anchorPos().z == anchorPos().z);
}

std::string CGHeroInstance::getHeroTypeName() const
{
	if(ID == Obj::HERO || ID == Obj::PRISON)
		return getHeroType()->getJsonKey();

	return "";
}

void CGHeroInstance::afterAddToMap(CMap * map)
{
	map->heroAddedToMap(this);
}

void CGHeroInstance::afterRemoveFromMap(CMap* map)
{
	map->heroRemovedFromMap(this);
}

void CGHeroInstance::setHeroTypeName(const std::string & identifier)
{
	if(ID == Obj::HERO || ID == Obj::PRISON)
	{
		auto rawId = LIBRARY->identifiers()->getIdentifier(ModScope::scopeMap(), "hero", identifier);

		if(rawId)
			subID = rawId.value();
		else
		{
			throw std::runtime_error("Couldn't resolve hero identifier " + identifier);
		}
	}
}

void CGHeroInstance::updateFrom(const JsonNode & data)
{
	CGObjectInstance::updateFrom(data);
}

void CGHeroInstance::serializeCommonOptions(JsonSerializeFormat & handler)
{
	handler.serializeString("biography", biographyCustomTextId);
	handler.serializeInt("experience", exp, 0);

	std::optional<si64> explicitLevel;
	bool explicitLevelAddsSkills = true;

	if(mapLevel)
	{
		explicitLevel = mapLevel->level;
		explicitLevelAddsSkills = mapLevel->addSkills;
	}

	// level of an initialized hero that can not be derived from experience
	if(handler.saving && !explicitLevel && level > 1 && level != LIBRARY->heroh->level(exp))
	{
		explicitLevel = level;
		explicitLevelAddsSkills = false;
	}

	handler.serializeInt("level", explicitLevel);
	handler.serializeBool("levelAddsSkills", explicitLevelAddsSkills, true);
	handler.serializeBool("cannotGainExperience", cannotGainExperience, false);

	if(!handler.saving && explicitLevel)
	{
		if(*explicitLevel > 0 && *explicitLevel <= std::numeric_limits<ui32>::max())
		{
			mapLevel = MapHeroLevel{static_cast<ui32>(*explicitLevel), explicitLevelAddsSkills};
		}
		else
			logGlobal->warn("Hero %s: invalid level %d, ignoring", instanceName, *explicitLevel);
	}

	if(!handler.saving && !mapLevel && exp != UNINITIALIZED_EXPERIENCE) //do not gain levels if experience is not initialized
		vstd::amax(level, LIBRARY->heroh->level(exp));

	handler.serializeString("name", nameCustomTextId);
	handler.serializeInt("gender", gender, 0);
	handler.serializeId("portrait", customPortraitSource, HeroTypeID::NONE);

	//primary skills
	if(handler.saving)
	{
		const bool haveSkills = hasBonus(Selector::type()(BonusType::PRIMARY_SKILL).And(Selector::sourceType()(BonusSource::HERO_BASE_SKILL)));

		if(haveSkills)
		{
			auto primarySkills = handler.enterStruct("primarySkills");

			for(auto skill : PrimarySkill::ALL_SKILLS())
			{
				int value = valOfBonuses(Selector::typeSubtype(BonusType::PRIMARY_SKILL, BonusSubtypeID(skill)).And(Selector::sourceType()(BonusSource::HERO_BASE_SKILL)));

				handler.serializeInt(NPrimarySkill::names[skill.getNum()], value, 0);
			}
		}
	}
	else
	{
		auto primarySkills = handler.enterStruct("primarySkills");

		if(handler.getCurrent().getType() == JsonNode::JsonType::DATA_STRUCT)
		{
			for(int i = 0; i < GameConstants::PRIMARY_SKILLS; ++i)
			{
				int value = 0;
				handler.serializeInt(NPrimarySkill::names[i], value, 0);
				pushPrimSkill(static_cast<PrimarySkill>(i), value);
			}
		}
	}

	//secondary skills
	if(handler.saving)
	{
		//does hero have default skills?
		bool defaultSkills = false;
		bool normalSkills = false;
		for(const auto & p : secSkills)
		{
			if(p.first == SecondarySkill(SecondarySkill::NONE))
				defaultSkills = true;
			else
				normalSkills = true;
		}

		if(defaultSkills && normalSkills)
			logGlobal->error("Mixed default and normal secondary skills");

		//in json default skills means no field/null
		if(!defaultSkills)
		{
			//enter array here as handler initialize it
			auto secondarySkills = handler.enterArray("secondarySkills");
			secondarySkills.syncSize(secSkills, JsonNode::JsonType::DATA_VECTOR);

			for(size_t skillIndex = 0; skillIndex < secondarySkills.size(); ++skillIndex)
			{
				JsonArraySerializer inner = secondarySkills.enterArray(skillIndex);
				SecondarySkill skillId = secSkills.at(skillIndex).first;

				handler.serializeId("skill", skillId);
				std::string skillLevel = NSecondarySkill::levels.at(secSkills.at(skillIndex).second);
				handler.serializeString("level", skillLevel);
			}
		}
	}
	else
	{
		auto secondarySkills = handler.getCurrent()["secondarySkills"];

		secSkills.clear();
		if(secondarySkills.getType() == JsonNode::JsonType::DATA_NULL)
		{
			secSkills.emplace_back(SecondarySkill::NONE, -1);
		}
		else
		{
			auto addSkill = [this](const std::string & skillId, const std::string & levelId)
			{
				const int rawId = SecondarySkill::decode(skillId);
				if(rawId < 0)
				{
					logGlobal->error("Invalid secondary skill %s", skillId);
					return;
				}

				const int level = vstd::find_pos(NSecondarySkill::levels, levelId);
				if(level < 0)
				{
					logGlobal->error("Invalid secondary skill level%s", levelId);
					return;
				}

				secSkills.emplace_back(SecondarySkill(rawId), level);
			};

			if(secondarySkills.getType() == JsonNode::JsonType::DATA_VECTOR)
			{
				for(const auto & p : secondarySkills.Vector())								
				{
					auto skillMap = p.Struct();
					addSkill(skillMap["skill"].String(), skillMap["level"].String());
				}
			}
			else if(secondarySkills.getType() == JsonNode::JsonType::DATA_STRUCT)
			{
				for(const auto & p : secondarySkills.Struct())
				{
					addSkill(p.first, p.second.String());
				};
			}
		}
	}

	handler.serializeIdArray("spellBook", spells);

	if(handler.saving)
	{
		// FIXME: EditorCallback (used in map editor) has no access to GameState.
		// serializeJsonArtifacts expects non-const CMap *
		// Find some cleaner solution
		if(auto * ecb = dynamic_cast<EditorCallback *>(cb))
			CArtifactSet::serializeJsonArtifacts(handler, "artifacts", const_cast<CMap *>(ecb->getMapConstPtr()));
		else
			CArtifactSet::serializeJsonArtifacts(handler, "artifacts", &cb->gameState().getMap());
	}
}

void CGHeroInstance::serializeJsonOptions(JsonSerializeFormat & handler)
{
	serializeCommonOptions(handler);

	serializeJsonOwner(handler);

	if(ID == Obj::HERO || ID == Obj::PRISON)
	{
		std::string typeName;
		if(handler.saving)
			typeName = getHeroTypeName();
		handler.serializeString("type", typeName);
		if(!handler.saving)
			setHeroTypeName(typeName);
	}

	if(!handler.saving)
	{
		if(!appearance)
		{
			// crossoverDeserialize
			appearance = LIBRARY->objtypeh->getHandlerFor(Obj::HERO, getHeroClassID()).getTemplates().front();
		}
	}

	CArmedInstance::serializeJsonOptions(handler);

	{
		ui32 rawPatrolRadius = NO_PATROLLING;

		if(handler.saving)
		{
			rawPatrolRadius = patrol.patrolling ? patrol.patrolRadius : NO_PATROLLING;
		}

		handler.serializeInt("patrolRadius", rawPatrolRadius, NO_PATROLLING);

		if(!handler.saving)
		{
			patrol.patrolling = (rawPatrolRadius != NO_PATROLLING);
			patrol.initialPos = visitablePos();
			patrol.patrolRadius = patrol.patrolling ? rawPatrolRadius : 0;
		}
	}
}

void CGHeroInstance::serializeJsonDefinition(JsonSerializeFormat & handler)
{
	serializeCommonOptions(handler);
}

bool CGHeroInstance::isMissionCritical() const
{
	const PlayerState * owner = cb->tryGetPlayerState(getOwner());

	// approximate value of a defeat condition, with or without this hero in the player's possession
	auto const & makeFunctor = [&](bool withThisHero)
	{
		return [&, withThisHero](const EventCondition & condition)
		{
			if ((condition.condition == EventCondition::CONTROL || condition.condition == EventCondition::CONTROL_CURRENT) && condition.objectID != ObjectInstanceID::NONE)
				return withThisHero || id != condition.objectID;

			if (condition.condition == EventCondition::HAVE_ARTIFACT)
			{
				if (!owner)
					return false;

				for(const auto * hero : owner->getHeroes())
					if((withThisHero || hero != this) && hero->hasArt(condition.objectType.as<ArtifactID>()))
						return true;
				return false;
			}

			return condition.condition == EventCondition::IS_HUMAN;
		};
	};

	for(const TriggeredEvent & event : cb->getMapHeader()->triggeredEvents)
	{
		if (event.effect.type != EventEffect::DEFEAT)
			continue;

		// a defeat that already holds does not depend on this hero
		if(event.trigger.test(makeFunctor(false)) && !event.trigger.test(makeFunctor(true)))
			return true;
	}
	return false;
}

void CGHeroInstance::fillUpgradeInfo(UpgradeInfo & info, const CStackInstance & stack) const
{
	TConstBonusListPtr upgrades = stack.getBonusesOfType(BonusType::SPECIAL_UPGRADE);
	for (const auto & bonus : *upgrades)
	{
		if (bonus->parameters &&
			(bonus->subtype == BonusSubtypeID(stack.getId()) ||
			(bonus->subtype == BonusSubtypeID() && bonus->limiter)))
		{
			auto upgradeID = bonus->parameters->toCreature();
			if(upgradeID != stack.getId()) //in very specific case the upgrade is available by default (?)
				// SPECIAL_UPGRADE value adjusts the default 100% cost; clamp the final modifier to 0%.
				info.addUpgrade(upgradeID, stack.getType(), std::max(0, 100 + bonus->val));
		}
	}
}

bool CGHeroInstance::isCampaignYog() const
{
	const StartInfo *si = cb->getStartInfo();
	return si && si->campState &&si->campState->getCampaign().getYogWizardID() == getHeroTypeID();
}

bool CGHeroInstance::isCampaignGem() const
{
	const StartInfo *si = cb->getStartInfo();
	return si && si->campState &&si->campState->getCampaign().getGemSorceressID() == getHeroTypeID();
}

bool CGHeroInstance::canEquipArmageddonsBlade() const
{
	const StartInfo *si = cb->getStartInfo();
	if(!si || !si->campState || !si->campState->currentScenario())
		return true;

	HeroTypeID bearer = si->campState->getCampaign().scenario(*si->campState->currentScenario()).armageddonsBladeBearer;
	return !bearer.hasValue() || bearer == getHeroTypeID();
}

ResourceSet CGHeroInstance::dailyIncome() const
{
	ResourceSet income;

	for (GameResID k : LIBRARY->resourceTypeHandler->getAllObjects())
		income[k] += valOfBonuses(BonusType::GENERATE_RESOURCE, BonusSubtypeID(k));

	const auto & playerSettings = cb->getPlayerSettings(getOwner());
	income.applyHandicap(playerSettings->handicap.percentIncome);
	return income;
}

std::vector<CreatureID> CGHeroInstance::providedCreatures() const
{
	return {};
}

const IOwnableObject * CGHeroInstance::asOwnable() const
{
	return this;
}

int CGHeroInstance::getBasePrimarySkillValue(PrimarySkill which) const
{
	std::string cachingStr = "CGHeroInstance::getBasePrimarySkillValue" + std::to_string(which.getNum());
	auto selector = Selector::typeSubtype(BonusType::PRIMARY_SKILL, BonusSubtypeID(which)).And(Selector::sourceType()(BonusSource::HERO_BASE_SKILL));
	auto minSkillValue = LIBRARY->engineSettings()->getVectorValue(EGameSettings::HEROES_MINIMAL_PRIMARY_SKILLS, which.getNum());
	auto maxSkillValue = LIBRARY->engineSettings()->getVectorValue(EGameSettings::HEROES_MAXIMAL_PRIMARY_SKILLS, which.getNum());
	return std::clamp(valOfBonuses(selector, cachingStr), minSkillValue, std::max(minSkillValue, maxSkillValue));
}

ArtifactID CGHeroInstance::getReplacedWarMachine(ArtifactID artifactID) const
{
	const auto * currentArtifact = getArt(getWarMachineSlot(artifactID));
	return currentArtifact ? currentArtifact->getTypeId() : ArtifactID();
}

ArtifactPosition CGHeroInstance::getWarMachineSlot(ArtifactID warMachine) const
{
	const auto & possibleSlots = warMachine.toArtifact()->getPossibleSlots().at(ArtBearer::HERO);

	for(const auto & slot : possibleSlots)
		if(getArt(slot) == nullptr)
			return slot;

	return possibleSlots.front();
}

