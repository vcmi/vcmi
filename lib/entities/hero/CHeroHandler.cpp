/*
 * CHeroHandler.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "CHeroHandler.h"

#include "CHero.h"
#include "CHeroClassHandler.h"

#include "../../GameLibrary.h"
#include "../../constants/StringConstants.h"
#include "../../CCreatureHandler.h"
#include "../../IGameSettings.h"
#include "../../bonuses/BonusParameters.h"
#include "../../bonuses/Limiters.h"
#include "../../bonuses/Updaters.h"
#include "../../json/JsonBonus.h"
#include "../../json/JsonUtils.h"
#include "../../modding/LibraryLoadContext.h"
#include "../../CSkillHandler.h"
#include "../../ExceptionsCommon.h"
#include "../../spells/CSpellHandler.h"
#include "../../texts/CGeneralTextHandler.h"
#include "../../texts/CLegacyConfigParser.h"

CHeroHandler::~CHeroHandler() = default;

CHeroHandler::CHeroHandler()
{
	loadExperience();
}

const std::vector<std::string> & CHeroHandler::getTypeNames() const
{
	static const std::vector<std::string> typeNames = { "hero" };
	return typeNames;
}

std::shared_ptr<CHero> CHeroHandler::loadFromJson(LibraryLoadContext & context, const std::string & scope, const JsonNode & node, const std::string & identifier, size_t index)
{
	assert(identifier.find(':') == std::string::npos);
	assert(!scope.empty());

	auto hero = std::make_shared<CHero>();
	hero->ID = HeroTypeID(index);
	hero->identifier = identifier;
	hero->modScope = scope;
	hero->gender = node["female"].Bool() ? EHeroGender::FEMALE : EHeroGender::MALE;
	hero->special = node["special"].Bool();
	//Default - both false
	hero->onlyOnWaterMap = node["onlyOnWaterMap"].Bool();
	hero->onlyOnMapWithoutWater = node["onlyOnMapWithoutWater"].Bool();

	context.lib.generaltexth->registerString(scope, hero->getNameTextID(), node["texts"]["name"]);
	context.lib.generaltexth->registerString(scope, hero->getBiographyTextID(), node["texts"]["biography"]);
	context.lib.generaltexth->registerString(scope, hero->getSpecialtyNameTextID(), node["texts"]["specialty"]["name"]);
	context.lib.generaltexth->registerString(scope, hero->getSpecialtyTooltipTextID(), node["texts"]["specialty"]["tooltip"]);
	context.lib.generaltexth->registerString(scope, hero->getSpecialtyDescriptionTextID(), node["texts"]["specialty"]["description"]);

	hero->iconSpecSmall = node["images"]["specialtySmall"].String();
	hero->iconSpecLarge = node["images"]["specialtyLarge"].String();
	hero->portraitSmall = node["images"]["small"].String();
	hero->portraitLarge = node["images"]["large"].String();
	hero->battleImage = AnimationPath::fromJson(node["battleImage"]);

	loadHeroArmy(context, hero.get(), node);
	loadHeroSkills(context, hero.get(), node);
	loadHeroSpecialty(context, hero.get(), node);

	context.resolver.requestIdentifier("heroClass", node["class"],
	[hero, &context](si32 classID)
	{
		hero->heroClass = (*context.lib.heroclassesh)[classID];
	});

	return hero;
}

void CHeroHandler::loadHeroArmy(LibraryLoadContext & context, CHero * hero, const JsonNode & node) const
{
	assert(node["army"].Vector().size() <= 3); // anything bigger is useless - army initialization uses up to 3 slots

	hero->initialArmy.resize(node["army"].Vector().size());

	for (size_t i=0; i< hero->initialArmy.size(); i++)
	{
		const JsonNode & source = node["army"].Vector()[i];

		hero->initialArmy[i].minAmount = static_cast<ui32>(source["min"].Float());
		hero->initialArmy[i].maxAmount = static_cast<ui32>(source["max"].Float());

		if (hero->initialArmy[i].minAmount > hero->initialArmy[i].maxAmount)
		{
			logMod->error("Hero %s has minimal army size (%d) greater than maximal size (%d)!", hero->getJsonKey(), hero->initialArmy[i].minAmount, hero->initialArmy[i].maxAmount);
			std::swap(hero->initialArmy[i].minAmount, hero->initialArmy[i].maxAmount);
		}

		context.resolver.requestIdentifier("creature", source["creature"], [=](si32 creature)
		{
			hero->initialArmy[i].creature = CreatureID(creature);
		});
	}
}

void CHeroHandler::loadHeroSkills(LibraryLoadContext & context, CHero * hero, const JsonNode & node) const
{
	for(const JsonNode &set : node["skills"].Vector())
	{
		int skillLevel = static_cast<int>(std::ranges::find(NSecondarySkill::levels, set["level"].String()) - std::begin(NSecondarySkill::levels));
		if (skillLevel < MasteryLevel::LEVELS_SIZE)
		{
			size_t currentIndex = hero->secSkillsInit.size();
			hero->secSkillsInit.emplace_back(SecondarySkill(-1), skillLevel);

			context.resolver.requestIdentifier("skill", set["skill"], [=](si32 id)
			{
				hero->secSkillsInit[currentIndex].first = SecondarySkill(id);
			});
		}
		else
		{
			logMod->error("Unknown skill level: %s", set["level"].String());
		}
	}

	// spellbook is considered present if hero have "spellbook" entry even when this is an empty set (0 spells)
	hero->haveSpellBook = !node["spellbook"].isNull();

	for(const JsonNode & spell : node["spellbook"].Vector())
	{
		context.resolver.requestIdentifier("spell", spell,
		[=, &context](si32 spellID)
		{
			// special spells can only be cast through SPELL bonus
			if(context.lib.spellh->getObjectForLoading(SpellID(spellID))->isSpecial())
				logMod->warn("Hero %s has special spell %s in spellbook", hero->getJsonKey(), spell.String());
			hero->spells.insert(SpellID(spellID));
		});
	}
}

std::vector<std::shared_ptr<Bonus>> CHeroHandler::createCreatureSpecialty(LibraryLoadContext & context, CreatureID cid, int fixedLevel, int growthPerStep) const
{
	std::vector<std::shared_ptr<Bonus>> result;
	const auto & specCreature = *(*context.lib.creh)[cid];

	if (fixedLevel == 0)
		fixedLevel = specCreature.getLevel();

	if (fixedLevel == 0)
	{
		fixedLevel = 5;
		logMod->warn("Creature '%s' of level 0 has hero with generic specialty! Please specify level explicitly or give creature non-zero level", specCreature.getJsonKey());
	}

	if (growthPerStep == 0)
		growthPerStep = context.lib.engineSettings()->getInteger(EGameSettings::HEROES_SPECIALTY_CREATURE_GROWTH);

	// add a fixed +1 to stack initiative
	if(context.lib.engineSettings()->getBoolean(EGameSettings::MODULE_INITIATIVE))
	{
		auto bonus = std::make_shared<Bonus>();
		bonus->limiter.reset(new CCreatureTypeLimiter(specCreature, true));
		bonus->type = BonusType::STACKS_INITIATIVE;
		bonus->val = 1;
		result.push_back(bonus);
	}

	// add a fixed +1 to stacks speed
	{
		auto bonus = std::make_shared<Bonus>();
		bonus->limiter.reset(new CCreatureTypeLimiter(specCreature, true));
		bonus->type = BonusType::STACKS_SPEED;
		bonus->val = 1;
		result.push_back(bonus);
	}

	for (const auto & skill : { PrimarySkill::ATTACK, PrimarySkill::DEFENSE})
	{
		auto bonus = std::make_shared<Bonus>();
		bonus->type = BonusType::PRIMARY_SKILL;
		bonus->subtype = BonusSubtypeID(skill);
		bonus->val = growthPerStep;
		bonus->valType = BonusValueType::PERCENT_TO_TARGET_TYPE;
		bonus->targetSourceType = BonusSource::CREATURE_ABILITY;
		bonus->limiter.reset(new CCreatureTypeLimiter(specCreature, true));
		bonus->updater.reset(new TimesHeroLevelUpdater(fixedLevel));
		result.push_back(bonus);
	}
	return result;
}

std::vector<std::shared_ptr<Bonus>> CHeroHandler::createSecondarySkillSpecialty(LibraryLoadContext & context, SecondarySkill skillID, int growthPerStep) const
{
	std::vector<std::shared_ptr<Bonus>> result;
	const auto * skill = (*context.lib.skillh)[skillID];

	if (skill->specialtyTargetBonuses.empty())
		logMod->warn("Skill '%s' does not supports generic specialties!", skill->getJsonKey());

	if (growthPerStep == 0)
		growthPerStep = context.lib.engineSettings()->getInteger(EGameSettings::HEROES_SPECIALTY_SECONDARY_SKILL_GROWTH);

	// parsed for each hero instead of copied from the skill: identifiers of a parsed bonus are resolved later and would be missing from a copy
	for (const auto & bonusNode : skill->specialtyTargetBonuses)
	{
		auto bonus = JsonUtils::parseBonus(bonusNode, context);
		bonus->val = growthPerStep;
		if (bonus->propagator != nullptr)
			bonus->addPropagationUpdater(std::make_shared<TimesHeroLevelUpdater>());
		else
			bonus->addUpdater(std::make_shared<TimesHeroLevelUpdater>());
		bonus->valType = BonusValueType::PERCENT_TO_TARGET_TYPE;
		bonus->targetSourceType = BonusSource::SECONDARY_SKILL;
		bonus->targetSourceID = skill->getId(); //only amplify bonuses granted by this skill
		result.push_back(bonus);
	}

	return result;
}

std::vector<std::shared_ptr<Bonus>> CHeroHandler::createSpellScalingSpecialty(LibraryLoadContext & context, SpellID spellID, int growthPerStep) const
{
	if (growthPerStep == 0)
		growthPerStep = context.lib.engineSettings()->getInteger(EGameSettings::HEROES_SPECIALTY_SPELL_SCALING);

	auto bonus = std::make_shared<Bonus>();
	bonus->type = BonusType::SPECIAL_SPELL_SCALING;
	bonus->subtype = BonusSubtypeID(spellID);
	bonus->val = growthPerStep;
	return { bonus };
}

std::vector<std::shared_ptr<Bonus>> CHeroHandler::createSpellFixedSpecialty(SpellID spellID, const std::vector<int32_t> & values) const
{
	auto bonus = std::make_shared<Bonus>();
	bonus->type = BonusType::SPECIAL_PECULIAR_ENCHANT;
	bonus->subtype = BonusSubtypeID(spellID);
	// empty -> legacy per-tier bracket; otherwise explicit per-tier values
	if (!values.empty())
		bonus->parameters = std::make_shared<BonusParameters>(values);
	return { bonus };
}

void CHeroHandler::beforeValidate(JsonNode & object)
{
	//handle "base" specialty info
	JsonNode & specialtyNode = object["specialty"];
	if(specialtyNode.getType() == JsonNode::JsonType::DATA_STRUCT)
	{
		if(specialtyNode.Struct().count("base") != 0)
		{
			const JsonNode & base = specialtyNode["base"];
			if(specialtyNode["bonuses"].isNull())
			{
				logMod->warn("specialty has base without bonuses");
			}
			else
			{
				JsonMap & bonuses = specialtyNode["bonuses"].Struct();
				for(std::pair<std::string, JsonNode> keyValue : bonuses)
					JsonUtils::inherit(bonuses[keyValue.first], base);
			}
			specialtyNode.Struct().erase("base");
		}
	}
}

void CHeroHandler::loadHeroSpecialty(LibraryLoadContext & context, CHero * hero, const JsonNode & node) const
{
	auto prepSpec = [=](std::shared_ptr<Bonus> bonus)
	{
		bonus->duration = BonusDuration::PERMANENT;
		bonus->source = BonusSource::HERO_SPECIAL;
		bonus->sid = BonusSourceID(hero->getId());
		return bonus;
	};

	//new format, using bonus system
	const JsonNode & specialtyNode = node["specialty"];
	if(specialtyNode.getType() != JsonNode::JsonType::DATA_STRUCT)
	{
		logMod->error("Unsupported speciality format for hero %s!", hero->getJsonKey());
		return;
	}

	//creature specialty - alias for simplicity
	if(!specialtyNode["creature"].isNull())
	{
		const JsonNode & creatureNode = specialtyNode["creature"];
		int targetLevel = specialtyNode["creatureLevel"].Integer();
		int stepSize = specialtyNode["stepSize"].Integer();

		context.resolver.requestIdentifier("creature", creatureNode, [&context, this, hero, prepSpec, targetLevel, stepSize](si32 creature)
		{
			for (const auto & bonus : createCreatureSpecialty(context, CreatureID(creature), targetLevel, stepSize))
				hero->specialty.push_back(prepSpec(bonus));
		});
	}

	//secondary skill specialty - alias for simplicity
	if(!specialtyNode["secondary"].isNull())
	{
		const JsonNode & skillNode = specialtyNode["secondary"];
		int stepSize = specialtyNode["stepSize"].Integer();

		context.resolver.requestIdentifier("secondarySkill", skillNode, [&context, this, hero, prepSpec, stepSize](si32 skill)
		{
			for (const auto & bonus : createSecondarySkillSpecialty(context, SecondarySkill(skill), stepSize))
				hero->specialty.push_back(prepSpec(bonus));
		});
	}

	//damage/heal spell specialty - alias for simplicity
	if(!specialtyNode["spellScalingPercentage"].isNull())
	{
		const JsonNode & spellNode = specialtyNode["spellScalingPercentage"];
		int val = specialtyNode["spellScalingVal"].Integer();

		context.resolver.requestIdentifier("spell", spellNode, [&context, this, hero, prepSpec, val](si32 spell)
		{
			for (const auto & bonus : createSpellScalingSpecialty(context, SpellID(spell), val))
				hero->specialty.push_back(prepSpec(bonus));
		});
	}

	//fixed buff/debuff spell specialty - alias for simplicity
	if(!specialtyNode["spellFixedAdditive"].isNull())
	{
		const JsonNode & spellNode = specialtyNode["spellFixedAdditive"];
		std::vector<int32_t> values;
		for(const auto & entry : specialtyNode["spellFixedValues"].Vector())
			values.push_back(static_cast<int32_t>(entry.Integer()));

		context.resolver.requestIdentifier("spell", spellNode, [this, hero, prepSpec, values](si32 spell)
		{
			for (const auto & bonus : createSpellFixedSpecialty(SpellID(spell), values))
				hero->specialty.push_back(prepSpec(bonus));
		});
	}

	for(const auto & keyValue : specialtyNode["bonuses"].Struct())
		hero->specialty.push_back(prepSpec(JsonUtils::parseBonus(keyValue.second, context, hero->getSpecialtyBonusTextID(keyValue.first))));
}

void CHeroHandler::loadExperience()
{
	expPerLevel.push_back(0);
	expPerLevel.push_back(1000);
	expPerLevel.push_back(2000);
	expPerLevel.push_back(3200);
	expPerLevel.push_back(4600);
	expPerLevel.push_back(6200);
	expPerLevel.push_back(8000);
	expPerLevel.push_back(10000);
	expPerLevel.push_back(12200);
	expPerLevel.push_back(14700);
	expPerLevel.push_back(17500);
	expPerLevel.push_back(20600);
	expPerLevel.push_back(24320);
	expPerLevel.push_back(28784);
	expPerLevel.push_back(34140);

	for (;;)
	{
		auto i = expPerLevel.size() - 1;
		auto currExp = expPerLevel[i];
		auto prevExp = expPerLevel[i-1];
		auto prevDiff = currExp - prevExp;
		auto nextDiff = prevDiff + prevDiff / 5;
		auto maxExp = std::numeric_limits<decltype(currExp)>::max();

		if (currExp > maxExp - nextDiff)
			break; // overflow point reached

		expPerLevel.push_back (currExp + nextDiff);
	}
}

/// convert h3-style ID (e.g. Gobin Wolf Rider) to vcmi (e.g. goblinWolfRider)
static std::string genRefName(std::string input)
{
	boost::algorithm::replace_all(input, " ", ""); //remove spaces
	input[0] = std::tolower(input[0]); // to camelCase
	return input;
}

std::vector<JsonNode> CHeroHandler::loadLegacyData(LibraryLoadContext & context)
{
	size_t dataSize = context.lib.engineSettings()->getInteger(EGameSettings::TEXTS_HERO);

	objects.resize(dataSize);
	std::vector<JsonNode> h3Data;
	h3Data.reserve(dataSize);

	CLegacyConfigParser specParser(TextPath::builtin("DATA/HEROSPEC.TXT"), *context.lib.modh, CLegacyConfigParser::EFormat::SPREADSHEET);
	CLegacyConfigParser bioParser(TextPath::builtin("DATA/HEROBIOS.TXT"), *context.lib.modh, CLegacyConfigParser::EFormat::TEXT);
	CLegacyConfigParser parser(TextPath::builtin("DATA/HOTRAITS.TXT"), *context.lib.modh, CLegacyConfigParser::EFormat::SPREADSHEET);

	parser.endLine(); //ignore header
	parser.endLine();

	specParser.endLine(); //ignore header
	specParser.endLine();

	for (int i=0; i<GameConstants::HEROES_QUANTITY; i++)
	{
		JsonNode heroData;

		heroData["texts"]["name"].String() = parser.readString();
		heroData["texts"]["biography"].String() = bioParser.readString();
		heroData["texts"]["specialty"]["name"].String() = specParser.readString();
		heroData["texts"]["specialty"]["tooltip"].String() = specParser.readString();
		heroData["texts"]["specialty"]["description"].String() = specParser.readString();

		for(int x=0;x<3;x++)
		{
			JsonNode armySlot;
			armySlot["min"].Float() = parser.readNumber();
			armySlot["max"].Float() = parser.readNumber();
			armySlot["creature"].String() = genRefName(parser.readString());

			heroData["army"].Vector().push_back(armySlot);
		}
		parser.endLine();
		specParser.endLine();
		bioParser.endLine();

		h3Data.push_back(heroData);
	}
	return h3Data;
}

void CHeroHandler::loadObject(LibraryLoadContext & context, const std::string & scope, const std::string & name, const JsonNode & data)
{
	size_t index = objects.size();
	static const int specialFramesCount = 2; // reserved for 2 special frames
	auto object = loadFromJson(context, scope, data, name, index);
	object->imageIndex = static_cast<si32>(index) + specialFramesCount;

	objects.emplace_back(object);

	registerObject(context, scope, "hero", name, data, object->getIndex());
}

void CHeroHandler::loadObject(LibraryLoadContext & context, const std::string & scope, const std::string & name, const JsonNode & data, size_t index)
{
	auto object = loadFromJson(context, scope, data, name, index);
	object->imageIndex = static_cast<si32>(index);

	assert(objects[index] == nullptr); // ensure that this id was not loaded before
	objects[index] = object;

	registerObject(context, scope, "hero", name, data, object->getIndex());
}

ui32 CHeroHandler::level (TExpType experience) const
{
	return static_cast<ui32>(std::ranges::upper_bound(expPerLevel, experience) - std::begin(expPerLevel));
}

TExpType CHeroHandler::reqExp (ui32 level) const
{
	if(!level)
		return 0;

	if (level <= expPerLevel.size())
	{
		return expPerLevel[level-1];
	}
	else
	{
		logGlobal->warn("A hero has reached unsupported amount of experience");
		return expPerLevel[expPerLevel.size()-1];
	}
}

ui32 CHeroHandler::maxSupportedLevel() const
{
	return expPerLevel.size();
}

const std::set<HeroTypeID> & CHeroHandler::getDefaultAllowed() const
{
	return defaultAllowed;
}

void CHeroHandler::afterLoadFinalization(LibraryLoadContext & context)
{
	for(const auto & hero : objects)
	{
		// unresolved class only logs an error, but code everywhere expects every hero to have a class
		if (hero && !hero->heroClass)
			throw ModLoadingException(hero->getModScope(), "hero " + hero->getJsonKey() + " has no valid hero class!");

		if (hero && !hero->special)
			defaultAllowed.insert(hero->getId());
	}
}
