/*
* MarketInstanceConstructor.cpp, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/
#include "StdInc.h"
#include "MarketInstanceConstructor.h"

#include "../GameLibrary.h"
#include "../callback/IGameRandomizer.h"
#include "../constants/StringConstants.h"
#include "../json/JsonRandom.h"
#include "../json/JsonUtils.h"
#include "../modding/LibraryLoadContext.h"
#include "../texts/CGeneralTextHandler.h"
#include "../texts/TextIdentifier.h"

#include <vstd/RNG.h>

void MarketInstanceConstructor::initTypeData(LibraryLoadContext & context, const JsonNode & input)
{
	if (context.validation != EContentValidation::OFF)
		context.validator.validate(input, "vcmi:market", getJsonKey());

	if (!input["description"].isNull())
	{
		std::string description = input["description"].String();
		if (!description.empty() && description.at(0) == '@')
		{
			descriptionTextID = description.substr(1);
		}
		else
		{
			descriptionTextID = TextIdentifier(getBaseTextID(), "description").get();
			context.lib.generaltexth->registerString( input.getModScope(), descriptionTextID, input["description"]);
		}
	}

	if (!input["speech"].isNull())
	{
		std::string speech = input["speech"].String();
		if (!speech.empty() && speech.at(0) == '@')
		{
			speechTextID = speech.substr(1);
		}
		else
		{
			speechTextID = TextIdentifier(getBaseTextID(), "speech").get();
			context.lib.generaltexth->registerString( input.getModScope(), speechTextID, input["speech"]);
		}
	}

	for(auto & element : input["modes"].Vector())
	{
		if(MappedKeys::MARKET_NAMES_TO_TYPES.count(element.String()))
			marketModes.insert(MappedKeys::MARKET_NAMES_TO_TYPES.at(element.String()));
	}

	marketEfficiency = input["efficiency"].isNull() ? 5 : input["efficiency"].Integer();
	exchangeEffectiveness = input["effectiveness"].Float();
	predefinedOffer = input["offer"];
	skillUpgrades = input["allowSkillUpgrades"].Bool();

	for(const auto & element : input["resources"].Vector())
	{
		context.resolver.requestIdentifier("resource", element, [this](si32 identifier)
		{
			tradeableResources.emplace_back(identifier);
		});
	}
}

bool MarketInstanceConstructor::hasDescription() const
{
	return !descriptionTextID.empty();
}

std::string MarketInstanceConstructor::getDescriptionTextID() const
{
	return descriptionTextID;
}

std::shared_ptr<CGMarket> MarketInstanceConstructor::createObject(IGameInfoCallback * cb) const
{
	if(marketModes.size() == 1)
	{
		switch(*marketModes.begin())
		{
			case EMarketMode::ARTIFACT_RESOURCE:
			case EMarketMode::RESOURCE_ARTIFACT:
				return std::make_shared<CGBlackMarket>(cb);

			case EMarketMode::RESOURCE_SKILL:
				return std::make_shared<CGUniversity>(cb);
		}
	}
	return std::make_shared<CGMarket>(cb);
}

const std::set<EMarketMode> & MarketInstanceConstructor::availableModes() const
{
	return marketModes;
}

void MarketInstanceConstructor::randomizeObject(CGMarket * object, IGameRandomizer & gameRandomizer) const
{
	JsonRandom randomizer(object->cb, gameRandomizer);
	JsonRandom::Variables emptyVariables;

	auto * university = dynamic_cast<CGUniversity *>(object);
	if(!university)
		return;

	if(university->possibleSkills.empty())
	{
		for(const auto & skill : randomizer.loadSecondaries(predefinedOffer, emptyVariables))
			university->skills.push_back(skill.first);
		return;
	}

	std::vector<SecondarySkill> pool(university->possibleSkills.begin(), university->possibleSkills.end());

	// As in HotA, fixed skills, such as Navigation of Seafaring Academy, are always offered
	// Remaining ones are rolled only from skills set by the map, even if they are banned on this map
	for(const auto & entry : predefinedOffer.Vector())
	{
		if(!entry.isString())
			continue;
		SecondarySkill skill = randomizer.loadSecondary(entry, emptyVariables);
		university->skills.push_back(skill);
		vstd::erase(pool, skill);
	}

	RandomGeneratorUtil::randomShuffle(pool, gameRandomizer.getDefault());
	for(const auto & skill : pool)
		if(university->skills.size() < predefinedOffer.Vector().size())
			university->skills.push_back(skill);
}

std::string MarketInstanceConstructor::getSpeechTranslated() const
{
	assert(marketModes.count(EMarketMode::RESOURCE_SKILL));
	return LIBRARY->generaltexth->translate(speechTextID);
}

int MarketInstanceConstructor::getMarketEfficiency() const
{
	return marketEfficiency;
}

const std::vector<GameResID> & MarketInstanceConstructor::getTradeableResources() const
{
	return tradeableResources;
}

double MarketInstanceConstructor::getMarketExchangeEffectiveness() const
{
	return exchangeEffectiveness;
}

bool MarketInstanceConstructor::allowsSkillUpgrades() const
{
	return skillUpgrades;
}
