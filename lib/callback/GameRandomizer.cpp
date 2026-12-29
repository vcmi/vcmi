/*
 * GameRandomizer.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "GameRandomizer.h"

#include "IGameInfoCallback.h"

#include "../CRandomGenerator.h"
#include "../GameLibrary.h"
#include "../CCreatureHandler.h"
#include "../CSkillHandler.h"
#include "../IGameSettings.h"
#include "../entities/artifact/CArtHandler.h"
#include "../entities/artifact/EArtifactClass.h"
#include "../entities/hero/CHeroClass.h"
#include "../mapObjects/CGHeroInstance.h"
#include "mapObjectConstructors/CObjectClassesHandler.h"

bool RandomizationBias::roll(vstd::RNG & generator, int successChance, int totalWeight, int biasValue)
{
	assert(successChance > 0);
	assert(totalWeight >= successChance);

	int failChance = totalWeight - successChance;
	int newRoll = generator.nextInt(1, totalWeight);
	// accumulated bias is stored as premultiplied to avoid precision loss on division
	// so multiply everything else in equation to compensate
	// precision loss is small, and generally insignificant, but better to play it safe
	bool success = newRoll * totalWeight - accumulatedBias <= successChance * totalWeight;
	if(success)
		accumulatedBias -= failChance * biasValue;
	else
		accumulatedBias += successChance * biasValue;

	return success;
}

RandomGeneratorWithBias::RandomGeneratorWithBias(int seed)
	: generator(seed)
{
}

bool RandomGeneratorWithBias::roll(int successChance, int totalWeight, int biasValue)
{
	return bias.roll(generator, successChance, totalWeight, biasValue);
}

GameRandomizer::GameRandomizer(const IGameInfoCallback & gameInfo)
	: gameInfo(gameInfo)
{
}

GameRandomizer::~GameRandomizer() = default;


bool GameRandomizer::rollMoraleLuck(std::map<ObjectInstanceID, RandomGeneratorWithBias> & seeds, ObjectInstanceID actor, int moraleLuckValue, EGameSettings biasValueSetting, EGameSettings diceSizeSetting, EGameSettings chanceVectorSetting)
{
	assert(moraleLuckValue > 0);
	auto chanceVector = gameInfo.getSettings().getVector(chanceVectorSetting);
	int diceSize = gameInfo.getSettings().getInteger(diceSizeSetting);
	int biasValue = gameInfo.getSettings().getInteger(biasValueSetting);
	size_t chanceIndex = std::min<size_t>(chanceVector.size(), moraleLuckValue) - 1; // array index, so 0-indexed

	if(!seeds.count(actor))
		seeds.try_emplace(actor, getDefault().nextInt());

	if(chanceVector.empty())
		return false;

	return seeds.at(actor).roll(chanceVector[chanceIndex], diceSize, biasValue);
}

bool GameRandomizer::rollGoodMorale(ObjectInstanceID actor, int moraleValue)
{
	return rollMoraleLuck(goodMoraleSeed, actor, moraleValue, EGameSettings::COMBAT_MORALE_BIAS, EGameSettings::COMBAT_MORALE_DICE_SIZE, EGameSettings::COMBAT_GOOD_MORALE_CHANCE);
}

bool GameRandomizer::rollBadMorale(ObjectInstanceID actor, int moraleValue)
{
	return rollMoraleLuck(badMoraleSeed, actor, moraleValue, EGameSettings::COMBAT_MORALE_BIAS, EGameSettings::COMBAT_MORALE_DICE_SIZE, EGameSettings::COMBAT_BAD_MORALE_CHANCE);
}

bool GameRandomizer::rollGoodLuck(ObjectInstanceID actor, int luckValue)
{
	return rollMoraleLuck(goodLuckSeed, actor, luckValue, EGameSettings::COMBAT_LUCK_BIAS, EGameSettings::COMBAT_LUCK_DICE_SIZE, EGameSettings::COMBAT_GOOD_LUCK_CHANCE);
}

bool GameRandomizer::rollBadLuck(ObjectInstanceID actor, int luckValue)
{
	return rollMoraleLuck(badLuckSeed, actor, luckValue, EGameSettings::COMBAT_LUCK_BIAS, EGameSettings::COMBAT_LUCK_DICE_SIZE, EGameSettings::COMBAT_BAD_LUCK_CHANCE);
}

bool GameRandomizer::rollCombatAbility(ObjectInstanceID actor, int percentageChance)
{
	if(!combatAbilitySeed.count(actor))
		combatAbilitySeed.try_emplace(actor, getDefault().nextInt());

	if(percentageChance <= 0)
		return false;

	if(percentageChance >= 100)
		return true;

	int biasValue = gameInfo.getSettings().getInteger(EGameSettings::COMBAT_ABILITY_BIAS);

	return combatAbilitySeed.at(actor).roll(percentageChance, 100, biasValue);
}

std::vector<const CCreature *> GameRandomizer::getRandomizableCreatures(std::optional<int> tier) const
{
	std::vector<const CCreature *> allowed;
	const auto knownMonsters = LIBRARY->objtypeh->knownSubObjects(Obj::MONSTER);
	for(const auto & creatureID : LIBRARY->creh->getDefaultAllowed())
	{
		const auto * creaturePtr = creatureID.toCreature();
		if(creaturePtr->excludeFromRandomization)
			continue;

		if(!knownMonsters.contains(creatureID.getNum()))
			continue;

		if(!tier || creaturePtr->getLevel() == *tier)
			allowed.push_back(creaturePtr);
	}

	if(allowed.empty())
		throw std::runtime_error("Cannot pick a random creature!");

	return allowed;
}

CreatureID GameRandomizer::rollCreature()
{
	const auto allowed = getRandomizableCreatures(std::nullopt);
	return (*RandomGeneratorUtil::nextItem(allowed, getDefault()))->getId();
}

CreatureID GameRandomizer::rollCreature(int tier)
{
	const auto allowed = getRandomizableCreatures(tier);
	return (*RandomGeneratorUtil::nextItem(allowed, getDefault()))->getId();
}

CreatureID GameRandomizer::rollCreatureForAIValue(std::optional<int> tier, int64_t totalAIValue, bool preferUsualSize)
{
	const int64_t maxAmount = gameInfo.getSettings().getInteger(EGameSettings::CREATURES_WEEKLY_GROWTH_CAP);
	const auto allowed = getRandomizableCreatures(tier);

	std::vector<const CCreature *> suitable;
	std::vector<const CCreature *> usualSize;
	for(const auto * creature : allowed)
	{
		const int64_t amount = totalAIValue / std::max(1, creature->getAIValue());
		if(amount < 1 || amount > maxAmount)
			continue;

		suitable.push_back(creature);
		if(amount >= (creature->getAdvMapAmountMin() + creature->getAdvMapAmountMax()) / 2)
			usualSize.push_back(creature);
	}

	if(preferUsualSize && !usualSize.empty())
		return (*RandomGeneratorUtil::nextItem(usualSize, getDefault()))->getId();

	if(!suitable.empty())
		return (*RandomGeneratorUtil::nextItem(suitable, getDefault()))->getId();

	// value is not enough even for the weakest creature, or too high even for the strongest one
	const auto [weakest, strongest] = std::ranges::minmax_element(allowed, {}, &CCreature::getAIValue);
	return totalAIValue < (*weakest)->getAIValue() ? (*weakest)->getId() : (*strongest)->getId();
}

ArtifactID GameRandomizer::rollArtifact()
{
	std::set<ArtifactID> potentialPicks;

	for(const auto & artifactID : LIBRARY->arth->getDefaultAllowed())
	{
		if(!LIBRARY->arth->legalArtifact(artifactID))
			continue;

		if(!gameInfo.isAllowed(artifactID))
			continue;

		potentialPicks.insert(artifactID);
	}

	// Grail can't be banned, so it is the last resort for maps that ban every artifact
	if(potentialPicks.empty())
	{
		logGlobal->error("Failed to find any allowed artifact! Using Grail instead");
		return ArtifactID::GRAIL;
	}

	return rollArtifact(potentialPicks);
}

ArtifactID GameRandomizer::rollArtifact(EArtifactClass type)
{
	std::set<ArtifactID> potentialPicks;

	for(const auto & artifactID : LIBRARY->arth->getDefaultAllowed())
	{
		if(!LIBRARY->arth->legalArtifact(artifactID))
			continue;

		if(!gameInfo.isAllowed(artifactID))
			continue;

		const auto * artifact = artifactID.toArtifact();

		if(type != artifact->aClass)
			continue;

		potentialPicks.insert(artifactID);
	}

	return rollArtifact(potentialPicks);
}

ArtifactID GameRandomizer::rollArtifact(std::set<ArtifactID> potentialPicks)
{
	// FIXME: investigate how such cases are handled by H3 - some heavily customized user-made maps likely rely on H3 behavior
	if(potentialPicks.empty())
	{
		logGlobal->warn("Failed to find artifact that matches requested parameters! Picking artifact of any class instead");
		return rollArtifact();
	}

	// Find how many times least used artifacts were picked by randomizer
	int leastUsedTimes = std::numeric_limits<int>::max();
	for(const auto & artifact : potentialPicks)
		if(allocatedArtifacts[artifact] < leastUsedTimes)
			leastUsedTimes = allocatedArtifacts[artifact];

	// Pick all artifacts that were used least number of times
	std::set<ArtifactID> preferredPicks;
	for(const auto & artifact : potentialPicks)
		if(allocatedArtifacts[artifact] == leastUsedTimes)
			preferredPicks.insert(artifact);

	assert(!preferredPicks.empty());

	ArtifactID artID = *RandomGeneratorUtil::nextItem(preferredPicks, getDefault());
	allocatedArtifacts[artID] += 1; // record +1 more usage
	return artID;
}

std::vector<ArtifactID> GameRandomizer::rollMarketArtifactSet(const std::vector<ArtifactID> & fixed)
{
	static constexpr std::array slotClasses = {
		EArtifactClass::ART_TREASURE,
		EArtifactClass::ART_TREASURE,
		EArtifactClass::ART_TREASURE,
		EArtifactClass::ART_MINOR,
		EArtifactClass::ART_MINOR,
		EArtifactClass::ART_MINOR,
		EArtifactClass::ART_MAJOR
	};

	std::vector<ArtifactID> result = fixed;
	result.resize(slotClasses.size(), ArtifactID::NONE);

	// fixed artifacts count as already used, so that random slots avoid them
	for(const auto & artifact : result)
		if(artifact.hasValue())
			allocatedArtifacts[artifact] += 1;

	for(size_t i = 0; i < slotClasses.size(); ++i)
		if(!result[i].hasValue())
			result[i] = rollArtifact(slotClasses[i]);

	return result;
}

vstd::RNG & GameRandomizer::getDefault()
{
	return globalRandomNumberGenerator;
}

void GameRandomizer::setSeed(int newSeed)
{
	globalRandomNumberGenerator.setSeed(newSeed);
}

PrimarySkill GameRandomizer::rollPrimarySkillForLevelup(const CGHeroInstance * hero)
{
	if(!heroSkillSeed.count(hero->getHeroTypeID()))
		heroSkillSeed.try_emplace(hero->getHeroTypeID(), getDefault().nextInt());

	// Yog is a Wizard-class hero, but Birth of a Barbarian levels him up with Barbarian odds
	const bool isYog = hero->isCampaignYog();
	const auto * heroClass = isYog ? HeroClassID(HeroClassID::decode("barbarian")).toHeroClass() : hero->getHeroClass();

	const bool isLowLevelHero = hero->level < GameConstants::HERO_HIGH_LEVEL;
	const auto & skillChances = isLowLevelHero ? heroClass->primarySkillLowLevel : heroClass->primarySkillHighLevel;
	auto & heroRng = heroSkillSeed.at(hero->getHeroTypeID());

	if(isYog)
	{
		// Yog can only receive Attack or Defence on level-up
		std::vector<int> yogChances = {skillChances[0], skillChances[1]};
		return static_cast<PrimarySkill>(RandomGeneratorUtil::nextItemWeighted(yogChances, heroRng.seed));
	}
	return static_cast<PrimarySkill>(RandomGeneratorUtil::nextItemWeighted(skillChances, heroRng.seed));
}

SecondarySkill GameRandomizer::rollSecondarySkillForLevelup(const CGHeroInstance * hero, const std::set<SecondarySkill> & options)
{
	if(!heroSkillSeed.count(hero->getHeroTypeID()))
		heroSkillSeed.try_emplace(hero->getHeroTypeID(), getDefault().nextInt());

	auto & heroRng = heroSkillSeed.at(hero->getHeroTypeID());

	auto getObligatorySkills = [&options](bool magicSchools)
	{
		std::set<SecondarySkill> obligatory;
		for(const auto option : options)
			if(magicSchools ? option.toSkill()->isSpellSchool() : option.toSkill()->isWisdom())
				obligatory.insert(option); //Always return all obligatory skills

		return obligatory;
	};

	std::set<SecondarySkill> wisdomList = getObligatorySkills(false);
	std::set<SecondarySkill> schoolList = getObligatorySkills(true);

	bool wantsWisdom = heroRng.wisdomCounter >= hero->maxlevelsToWisdom();
	bool wantsSchool = heroRng.magicSchoolCounter >= hero->maxlevelsToMagicSchool();
	bool selectWisdom = wantsWisdom && !wisdomList.empty();
	bool selectSchool = !selectWisdom && wantsSchool && !schoolList.empty();

	std::set<SecondarySkill> actualCandidates;

	if(selectWisdom)
		actualCandidates = wisdomList;
	else if(selectSchool)
		actualCandidates = schoolList;
	else
		actualCandidates = options;

	assert(!actualCandidates.empty());

	std::vector<int> weights;
	std::vector<SecondarySkill> skills;

	for(const auto & possible : actualCandidates)
	{
		skills.push_back(possible);
		if(hero->getHeroClass()->secSkillProbability.count(possible) != 0 && !hero->isSkillBannedOnLevelUp(possible))
		{
			int weight = hero->getHeroClass()->secSkillProbability.at(possible);
			weights.push_back(std::max(1, weight));
		}
		else
			weights.push_back(1); // H3 behavior - banned skills have minimal (1) chance to be picked
	}

	int selectedIndex = RandomGeneratorUtil::nextItemWeighted(weights, heroRng.seed);
	SecondarySkill selectedSkill = skills.at(selectedIndex);

	if((*LIBRARY->skillh)[selectedSkill]->isWisdom())
		heroRng.wisdomCounter = 0;
	if((*LIBRARY->skillh)[selectedSkill]->isSpellSchool())
		heroRng.magicSchoolCounter = 0;

	return selectedSkill;
}

std::vector<SecondarySkill> GameRandomizer::rollSecondarySkills(const CGHeroInstance * hero)
{
	auto & heroRng = heroSkillSeed.at(hero->getHeroTypeID());

	//deterministic secondary skills
	++heroRng.magicSchoolCounter;
	++heroRng.wisdomCounter;

	std::set<SecondarySkill> basicAndAdv;
	std::set<SecondarySkill> none;
	std::vector<SecondarySkill>	skills;

	if (hero->canLearnSkill())
	{
		for(int i = 0; i < LIBRARY->skillh->size(); i++)
			if (hero->canLearnSkillOnLevelUp(SecondarySkill(i)))
				none.insert(SecondarySkill(i));
	}

	for(const auto & elem : hero->secSkills)
	{
		if(elem.second < MasteryLevel::EXPERT)
			basicAndAdv.insert(elem.first);
		none.erase(elem.first);
	}

	int maxUpgradedSkills = hero->cb->getSettings().getInteger(EGameSettings::LEVEL_UP_UPGRADED_SKILLS_AMOUNT);
	int maxTotalSkills = hero->cb->getSettings().getInteger(EGameSettings::LEVEL_UP_TOTAL_SKILLS_AMOUNT);
	int newSkillsAvailable = none.size();
	int upgradedSkillsToSelect = std::max(maxUpgradedSkills, maxTotalSkills - newSkillsAvailable);

	// skills on offer cooldown are offered only if nothing else can be upgraded
	std::set<SecondarySkill> withheld;
	for(const auto & skill : basicAndAdv)
	{
		auto gainedAt = hero->secSkillsGainedAtLevel.find(skill);
		if(gainedAt != hero->secSkillsGainedAtLevel.end() && hero->level < gainedAt->second + static_cast<ui32>(skill.toSkill()->offerCooldown))
			withheld.insert(skill);
	}

	while (skills.size() < upgradedSkillsToSelect && !basicAndAdv.empty())
	{
		std::set<SecondarySkill> candidates;
		for(const auto & skill : basicAndAdv)
			if(!withheld.count(skill))
				candidates.insert(skill);

		if(candidates.empty())
			candidates = basicAndAdv;

		skills.push_back(rollSecondarySkillForLevelup(hero, candidates));
		basicAndAdv.erase(skills.back());
	}

	while (skills.size() < maxTotalSkills && !none.empty())
	{
		skills.push_back(rollSecondarySkillForLevelup(hero, none));
		none.erase(skills.back());
	}
	return skills;
}
