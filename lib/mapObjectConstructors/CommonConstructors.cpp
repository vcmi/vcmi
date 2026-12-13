/*
* CommonConstructors.cpp, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/
#include "StdInc.h"
#include "CommonConstructors.h"

#include "../json/JsonRandom.h"
#include "../constants/StringConstants.h"
#include "../GameLibrary.h"

#include "../callback/IGameInfoCallback.h"
#include "../entities/faction/CTownHandler.h"
#include "../entities/hero/CHeroClass.h"
#include "../entities/hero/CHeroClassHandler.h"
#include "../entities/ResourceTypeHandler.h"
#include "../mapObjects/CGHeroInstance.h"
#include "../mapObjects/CGTownInstance.h"
#include "../mapObjects/MiscObjects.h"
#include "../mapObjects/ObjectTemplate.h"
#include "../mapping/TerrainTile.h"
#include "../modding/LibraryLoadContext.h"
#include "../modding/IdentifierStorage.h"
#include "../texts/TextIdentifier.h"
#include "../texts/CGeneralTextHandler.h"

bool CObstacleConstructor::isStaticObject() const
{
	return true;
}

bool CreatureInstanceConstructor::hasNameTextID() const
{
	return true;
}

std::string CreatureInstanceConstructor::getNameTextID() const
{
	return LIBRARY->creatures()->getByIndex(getSubIndex())->getNamePluralTextID();
}

void ResourceInstanceConstructor::initTypeData(LibraryLoadContext & context, const JsonNode & input)
{
	config = input;

	resourceType = GameResID::GOLD; //set up fallback
	context.resolver.requestIdentifierIfNotNull("resource", input["resource"], [&](si32 index)
	{
		resourceType = GameResID(index);
	});
}

bool ResourceInstanceConstructor::hasNameTextID() const
{
	return true;
}

std::string ResourceInstanceConstructor::getNameTextID() const
{
	return resourceType.toResource()->getNameTextID();
}

GameResID ResourceInstanceConstructor::getResourceType() const
{
	return resourceType;
}

int ResourceInstanceConstructor::getAmountMultiplier() const
{
	if (config["amountMultiplier"].isNull())
		return 1;
	return config["amountMultiplier"].Integer();
}

void ResourceInstanceConstructor::randomizeObject(CGResource * object, IGameRandomizer & gameRandomizer) const
{
	if (object->amount != CGResource::RANDOM_AMOUNT)
		return;

	JsonRandom randomizer(object->cb, gameRandomizer);
	JsonRandom::Variables dummy;

	if (!config["amounts"].isNull())
		object->amount = randomizer.loadValue(config["amounts"], dummy, 0) * getAmountMultiplier();
	else
		object->amount = 5 * getAmountMultiplier();
}

void MineInstanceConstructor::initTypeData(LibraryLoadContext & context, const JsonNode & input)
{
	config = input;

	resourceType = GameResID::NONE; //set up fallback
	context.resolver.requestIdentifierIfNotNull("resource", input["resource"], [&](si32 index)
	{
		resourceType = GameResID(index);
	});
	defaultQuantity = !config["defaultQuantity"].isNull() ? config["defaultQuantity"].Integer() : 1;

	if(!config["name"].isNull())
	{
		const std::string name = config["name"].String();
		if(!name.empty() && name.front() == '@')
			nameTextID = name.substr(1);
		else
		{
			nameTextID = TextIdentifier(getBaseTextID(), "name").get();
			context.lib.generaltexth->registerString(config.getModScope(), nameTextID, config["name"]);
		}
	}

	if(!config["description"].isNull())
	{
		const std::string description = config["description"].String();
		if(!description.empty() && description.front() == '@')
			descriptionTextID = description.substr(1);
		else
		{
			descriptionTextID = TextIdentifier(getBaseTextID(), "description").get();
			context.lib.generaltexth->registerString(config.getModScope(), descriptionTextID, config["description"]);
		}
	}

	guards = config["guards"];

	auto loadAdventureMessageTextID = [&](const JsonNode & inputNode, const std::string & key) -> std::string
	{
		if(inputNode.isNull())
			return {};

		if(inputNode.isNumber())
			return TextIdentifier("core.advevent", inputNode.Integer()).get();

		const std::string message = inputNode.String();
		if(!message.empty() && message.front() == '@')
			return message.substr(1);

		const std::string textID = TextIdentifier(getBaseTextID(), key).get();
		context.lib.generaltexth->registerString(config.getModScope(), textID, inputNode);
		return textID;
	};

	onGuardedMessageTextID = loadAdventureMessageTextID(config["onGuardedMessage"], "onGuardedMessage");
	ownedGuardedMessageTextID = loadAdventureMessageTextID(config["ownedGuardedMessage"], "ownedGuardedMessage");
	onCaptureMessageTextID = loadAdventureMessageTextID(config["onCaptureMessage"], "onCaptureMessage");

	kingdomOverviewImage = AnimationPath::fromJson(config["kingdomOverviewImage"]);
}

GameResID MineInstanceConstructor::getResourceType() const
{
	return resourceType;
}

ui32 MineInstanceConstructor::getDefaultQuantity() const
{
	return defaultQuantity;
}

std::string MineInstanceConstructor::getNameTextID() const
{
	return nameTextID;
}

std::string MineInstanceConstructor::getDescriptionTextID() const
{
	return descriptionTextID;
}

std::string MineInstanceConstructor::getOnGuardedMessageTextID() const
{
	return onGuardedMessageTextID;
}

std::string MineInstanceConstructor::getOwnedGuardedMessageTextID() const
{
	return ownedGuardedMessageTextID;
}

std::string MineInstanceConstructor::getOnCaptureMessageTextID() const
{
	return onCaptureMessageTextID;
}

AnimationPath MineInstanceConstructor::getKingdomOverviewImage() const
{
	return kingdomOverviewImage;
}

std::vector<CStackBasicDescriptor> MineInstanceConstructor::getGuards(IGameInfoCallback * cb, IGameRandomizer & gameRandomizer) const
{
	JsonRandom randomizer(cb, gameRandomizer);
	JsonRandom::Variables emptyVariables;
	return randomizer.loadCreatures(guards, emptyVariables);
}

void CTownInstanceConstructor::initTypeData(LibraryLoadContext & context, const JsonNode & input)
{
	context.resolver.requestIdentifier("faction", input["faction"], [&](si32 index)
	{
		faction = (*context.lib.townh)[index];
	});

	filtersJson = input["filters"];

	// change scope of "filters" to scope of object that is being loaded
	// since this filters require to resolve building ID's
	filtersJson.setModScope(input["faction"].getModScope());
}

void CTownInstanceConstructor::afterLoadFinalization(LibraryLoadContext & context)
{
	assert(faction);
	for(const auto & entry : filtersJson.Struct())
	{
		filters[entry.first] = LogicalExpression<BuildingID>(entry.second, [this, &context](const JsonNode & node)
		{
			return BuildingID(context.lib.identifiers()->getIdentifier("building." + faction->getJsonKey(), node.Vector()[0]).value_or(-1));
		});
	}
}

bool CTownInstanceConstructor::objectFilter(const CGObjectInstance * object, std::shared_ptr<const ObjectTemplate> templ) const
{
	const auto * town = dynamic_cast<const CGTownInstance *>(object);

	auto buildTest = [&](const BuildingID & id)
	{
		return town->hasBuilt(id);
	};

	return filters.count(templ->stringID) != 0 && filters.at(templ->stringID).test(buildTest);
}

void CTownInstanceConstructor::initializeObject(CGTownInstance * obj) const
{
	obj->tempOwner = PlayerColor::NEUTRAL;
}

void CTownInstanceConstructor::randomizeObject(CGTownInstance * object, IGameRandomizer & gameRandomizer) const
{
	auto templ = getOverride(object->cb->getTile(object->pos)->getTerrainID(), object);
	if(templ)
		object->appearance = templ;
}

bool CTownInstanceConstructor::hasNameTextID() const
{
	return true;
}

std::string CTownInstanceConstructor::getNameTextID() const
{
	return faction->getNameTextID();
}

void CHeroInstanceConstructor::initTypeData(LibraryLoadContext & context, const JsonNode & input)
{
	context.resolver.requestIdentifier(
		"heroClass",
		input["heroClass"],
		[&](si32 index) { heroClass = (*context.lib.heroclassesh)[index]; });

	for (const auto & [name, config] : input["filters"].Struct())
	{
		HeroFilter filter;
		filter.allowFemale =  config["female"].Bool();
		filter.allowMale =  config["male"].Bool();
		filters[name] = filter;

		if (!config["hero"].isNull())
		{
			context.resolver.requestIdentifier( "hero", config["hero"], [this, templateName = name](si32 index) {
				filters.at(templateName).fixedHero = HeroTypeID(index);
			});
		}
	}
}

std::shared_ptr<const ObjectTemplate> CHeroInstanceConstructor::getOverride(TerrainId terrainType, const CGObjectInstance * object) const
{
	const auto * hero = dynamic_cast<const CGHeroInstance *>(object);

	std::vector<std::shared_ptr<const ObjectTemplate>> allTemplates = getTemplates();
	std::shared_ptr<const ObjectTemplate> candidateFullMatch;
	std::shared_ptr<const ObjectTemplate> candidateGenderMatch;
	std::shared_ptr<const ObjectTemplate> candidateBase;

	assert(hero->gender != EHeroGender::DEFAULT);

	for (const auto & templ : allTemplates)
	{
		if (filters.count(templ->stringID))
		{
			const auto & filter = filters.at(templ->stringID);
			if (filter.fixedHero.hasValue())
			{
				if (filter.fixedHero == hero->getHeroTypeID())
					candidateFullMatch = templ;
			}
			else if (filter.allowMale)
			{
				if (hero->gender == EHeroGender::MALE)
					candidateGenderMatch = templ;
			}
			else if (filter.allowFemale)
			{
				if (hero->gender == EHeroGender::FEMALE)
					candidateGenderMatch = templ;
			}
			else
			{
				candidateBase = templ;
			}
		}
		else
		{
			candidateBase = templ;
		}
	}

	if (candidateFullMatch)
		return candidateFullMatch;

	if (candidateGenderMatch)
		return candidateGenderMatch;

	return candidateBase;
}

void CHeroInstanceConstructor::randomizeObject(CGHeroInstance * object, IGameRandomizer & gameRandomizer) const
{

}

bool CHeroInstanceConstructor::hasNameTextID() const
{
	return true;
}

std::string CHeroInstanceConstructor::getNameTextID() const
{
	return heroClass->getNameTextID();
}

void BoatInstanceConstructor::initTypeData(LibraryLoadContext & context, const JsonNode & input)
{
	layer = EPathfindingLayer::SAIL;
	int pos = vstd::find_pos(NPathfindingLayer::names, input["layer"].String());
	if(pos != -1)
		layer = EPathfindingLayer(pos);
	else
		logMod->error("Unknown layer %s found in boat!", input["layer"].String());

	cost.resolveFromJson(input["cost"], context.resolver);

	onboardAssaultAllowed = input["onboardAssaultAllowed"].Bool();
	onboardVisitAllowed = input["onboardVisitAllowed"].Bool();
	actualAnimation = AnimationPath::fromJson(input["actualAnimation"]);
	previewAnimation = AnimationPath::fromJson(input["previewAnimation"]);
	previewBackground = ImagePath::fromJson(input["previewBackground"]);
	overlayAnimation = AnimationPath::fromJson(input["overlayAnimation"]);
	const auto & movementSounds = input["sounds"]["move"].Vector();
	if(!movementSounds.empty())
		movementSound = AudioPath::fromJson(movementSounds.front());
	for(int i = 0; i < flagAnimations.size() && i < input["flagAnimations"].Vector().size(); ++i)
		flagAnimations[i] = AnimationPath::fromJson(input["flagAnimations"].Vector()[i]);

	const auto loadAnimationRange = [](const JsonNode & node)
	{
		BoatAnimationRange result;
		if(node.Vector().size() == 2)
		{
			result.first = node.Vector()[0].Integer();
			result.last = node.Vector()[1].Integer();
		}
		return result;
	};

	const auto & movement = input["movementAnimation"];
	movementAnimation.low = loadAnimationRange(movement["low"]);
	movementAnimation.ascending = loadAnimationRange(movement["ascending"]);
	movementAnimation.high = loadAnimationRange(movement["high"]);
	movementAnimation.descending = loadAnimationRange(movement["descending"]);
	movementAnimation.verticalOffset = movement["verticalOffset"].Integer();
	bonuses = JsonRandom::loadBonuses(input["bonuses"], context);

	auto loadTextID = [&](const std::string & key) -> std::string
	{
		const std::string text = input[key].String();
		if(!text.empty() && text.front() == '@')
			return text.substr(1);

		const std::string textID = TextIdentifier(getBaseTextID(), key).get();
		context.lib.generaltexth->registerString(input.getModScope(), textID, input[key]);
		return textID;
	};

	if(!input["name"].isNull())
		nameTextID = loadTextID("name");
	dialogTitleTextID = loadTextID("dialogTitle");
	buildButtonTooltipTextID = loadTextID("buildButtonTooltip");
	cancelButtonTooltipTextID = loadTextID("cancelButtonTooltip");
}

bool BoatInstanceConstructor::hasNameTextID() const
{
	return !nameTextID.empty();
}

std::string BoatInstanceConstructor::getNameTextID() const
{
	return nameTextID;
}

void BoatInstanceConstructor::initializeObject(CGBoat * boat) const
{
	boat->layer = layer;
	boat->actualAnimation = actualAnimation;
	boat->overlayAnimation = overlayAnimation;
	boat->flagAnimations = flagAnimations;
	boat->onboardAssaultAllowed = onboardAssaultAllowed;
	boat->onboardVisitAllowed = onboardVisitAllowed;
	for(auto & b : bonuses)
		boat->addNewBonus(b);
}

AnimationPath BoatInstanceConstructor::getBoatAnimationName() const
{
	return previewAnimation.empty() ? actualAnimation : previewAnimation;
}

size_t BoatInstanceConstructor::getBoatAnimationGroup() const
{
	return previewAnimation.empty() ? 7 : 0;
}

ImagePath BoatInstanceConstructor::getShipyardPreviewBackground() const
{
	return previewBackground;
}

const ResourceSet & BoatInstanceConstructor::getBoatCost() const
{
	return cost;
}

EPathfindingLayer BoatInstanceConstructor::getLayer() const
{
	return layer;
}

const BoatMovementAnimation & BoatInstanceConstructor::getMovementAnimation() const
{
	return movementAnimation;
}

AudioPath BoatInstanceConstructor::getMovementSound() const
{
	return movementSound;
}

std::string BoatInstanceConstructor::getShipyardDialogTitleTextID() const
{
	return dialogTitleTextID;
}

std::string BoatInstanceConstructor::getShipyardBuildButtonTooltipTextID() const
{
	return buildButtonTooltipTextID;
}

std::string BoatInstanceConstructor::getShipyardCancelButtonTooltipTextID() const
{
	return cancelButtonTooltipTextID;
}
