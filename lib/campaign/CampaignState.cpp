/*
 * CCampaignHandler.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "CampaignState.h"

#include "../Point.h"
#include "../filesystem/ResourcePath.h"
#include "../GameLibrary.h"
#include "../texts/CGeneralTextHandler.h"
#include "../mapping/CMapService.h"
#include "../mapping/CMapInfo.h"
#include "../mapping/CMap.h"
#include "../modding/ModScope.h"
#include "../mapping/MapFormatSettings.h"
#include "../mapObjects/CGHeroInstance.h"
#include "../serializer/JsonDeserializer.h"
#include "../serializer/JsonSerializer.h"
#include "../json/JsonUtils.h"

void CampaignScenario::loadPreconditionRegions(ui32 regions)
{
	for (int i=0; i<32; i++) //for each bit in region. h3c however can only hold up to 16
	{
		if ( (1 << i) & regions)
			preconditionRegions.insert(static_cast<CampaignScenarioID>(i));
	}
}

bool CampaignHeader::playerSelectedDifficulty() const
{
	return difficultyChosenByPlayer;
}

CampaignVersion CampaignHeader::getFormat() const
{
	return version;
}

std::string CampaignHeader::getDescriptionTranslated(const ITranslator * translator) const
{
	return description.toString(translator);
}

const MetaString & CampaignHeader::getName() const
{
	return name;
}

std::string CampaignHeader::getNameTranslated(const ITranslator * translator) const
{
	return name.toString(translator);
}

const MetaString & CampaignHeader::getAuthor() const
{
	return author;
}

const MetaString & CampaignHeader::getAuthorContact() const
{
	return authorContact;
}

const MetaString & CampaignHeader::getCampaignVersion() const
{
	return campaignVersion;
}

time_t CampaignHeader::getCreationDateTime() const
{
	return creationDateTime;
}

std::string CampaignHeader::getFilename() const
{
	return filename;
}

std::string CampaignHeader::getModName() const
{
	return modName;
}

std::string CampaignHeader::getEncoding() const
{
	return encoding;
}

AudioPath CampaignHeader::getMusic() const
{
	return music;
}

ImagePath CampaignHeader::getLoadingBackground() const
{
	return loadingBackground;
}

ImagePath CampaignHeader::getVideoRim() const
{
	return videoRim;
}

VideoPath CampaignHeader::getIntroVideo() const
{
	return introVideo;
}

VideoPath CampaignHeader::getOutroVideo() const
{
	return outroVideo;
}

const CampaignRegions & CampaignHeader::getRegions() const
{
	return campaignRegions;
}

const std::shared_ptr<TextLocalizationContainer> & CampaignHeader::getTexts() const
{
	return textContainer;
}

CampaignState::CampaignState(std::shared_ptr<const Campaign> campaign)
	: campaign(std::move(campaign))
{
}

const Campaign & CampaignState::getCampaign() const
{
	return *campaign;
}

const std::shared_ptr<const Campaign> & CampaignState::getCampaignPtr() const
{
	return campaign;
}

void CampaignState::setCampaign(std::shared_ptr<const Campaign> value)
{
	campaign = std::move(value);
}

bool CampaignState::isConquered(CampaignScenarioID whichScenario) const
{
	return vstd::contains(mapsConquered, whichScenario);
}

bool CampaignState::isAvailable(CampaignScenarioID whichScenario) const
{
	const auto & whichScenarioData = campaign->scenario(whichScenario);

	//check for void scenraio
	if (!whichScenarioData.isNotVoid())
	{
		return false;
	}

	if (vstd::contains(mapsConquered, whichScenario))
	{
		return false;
	}
	//check preconditioned regions
	for (auto const & it : whichScenarioData.preconditionRegions)
	{
		if (!vstd::contains(mapsConquered, it))
			return false;
	}
	return true;
}

bool CampaignScenario::isNotVoid() const
{
	return !mapName.empty();
}

std::set<HeroTypeID> CampaignState::getReservedHeroes() const
{
	std::set<HeroTypeID> result;

	for (auto const & scenarioID : campaign->allScenarios())
	{
		if (isConquered(scenarioID))
			continue;

		auto header = campaign->getMapHeader(scenarioID);

		result.insert(header->reservedCampaignHeroes.begin(), header->reservedCampaignHeroes.end());
	}

	return result;
}

std::shared_ptr<CGHeroInstance> CampaignState::strongestHero(CampaignScenarioID scenarioId, const PlayerColor & owner) const
{
	std::function<bool(const JsonNode & node)> isOwned = [&](const JsonNode & node)
	{
		auto h = CampaignState::crossoverDeserialize(node, nullptr);
		bool result = h->tempOwner == owner;
		return result;
	};
	auto ownedHeroes = getHeroesByPower(scenarioId) | std::views::filter(isOwned);

	if (ownedHeroes.empty())
		return nullptr;

	return CampaignState::crossoverDeserialize(ownedHeroes.front(), nullptr);
}

/// Returns heroes that can be instantiated as hero placeholders by power
const std::vector<JsonNode> & CampaignState::getHeroesByPower(CampaignScenarioID scenarioId) const
{
	static const std::vector<JsonNode> emptyVector;

	if (scenarioHeroPool.count(scenarioId))
		return scenarioHeroPool.at(scenarioId);

	return emptyVector;
}

/// Returns hero for instantiation as placeholder by type
/// May return empty JsonNode if such hero was not found
const JsonNode & CampaignState::getHeroByType(HeroTypeID heroID) const
{
	static const JsonNode emptyNode;

	if (!getReservedHeroes().count(heroID))
		return emptyNode;

	if (!globalHeroPool.count(heroID))
		return emptyNode;

	return globalHeroPool.at(heroID);
}

void CampaignState::setCurrentMapAsConquered(std::vector<CGHeroInstance *> heroes)
{
	std::ranges::sort(heroes, [](const CGHeroInstance * a, const CGHeroInstance * b)
	{
		return CGHeroInstance::compareCampaignValue(a, b);
	});

	logGlobal->info("Scenario %d of campaign %s has been completed", currentMap->getNum(), campaign->getFilename());

	mapsConquered.push_back(*currentMap);
	auto reservedHeroes = getReservedHeroes();

	for (auto * hero : heroes)
	{
		JsonNode node = CampaignState::crossoverSerialize(hero);

		if (reservedHeroes.count(hero->getHeroTypeID()))
		{
			logGlobal->info("Hero crossover: %d (%s) exported to global pool", hero->getHeroTypeID(), hero->getNameTextID());
			globalHeroPool[hero->getHeroTypeID()] = node;
		}
		else
		{
			logGlobal->info("Hero crossover: %d (%s) exported to scenario pool", hero->getHeroTypeID(), hero->getNameTextID());
			scenarioHeroPool[*currentMap].push_back(node);
		}
	}
}

void CampaignState::savePersistentVariables(const CMap & map)
{
	for(const auto & declaration : map.scriptVariableDefinitions)
		if(declaration.persistInCampaign)
			persistentScriptVariables.set(ModScope::scopeMap(), declaration.name, map.getScriptVariables().get(ModScope::scopeMap(), declaration.name));
}

void CampaignState::seedPersistentVariables(CMap & map) const
{
	for(const auto & declaration : map.scriptVariableDefinitions)
		if(declaration.importFromPreviousScenario && persistentScriptVariables.has(ModScope::scopeMap(), declaration.name))
			map.getScriptVariables().set(ModScope::scopeMap(), declaration.name, persistentScriptVariables.get(ModScope::scopeMap(), declaration.name));
}

std::optional<CampaignBonus> CampaignState::getBonus(CampaignScenarioID which) const
{
	auto bonuses = campaign->scenario(which).travelOptions.bonusesToChoose;
	assert(chosenCampaignBonuses.count(which) || bonuses.empty());

	if(bonuses.empty())
		return std::optional<CampaignBonus>();

	if (!getBonusID(which))
		return std::optional<CampaignBonus>();

	return bonuses[getBonusID(which).value()];
}

std::optional<ui8> CampaignState::getBonusID(CampaignScenarioID which) const
{
	if (!chosenCampaignBonuses.count(which))
		return std::nullopt;

	return chosenCampaignBonuses.at(which);
}

std::string Campaign::getScenarioMapName(CampaignScenarioID scenarioId) const
{
	std::string scenarioName = getFilename().substr(0, getFilename().find('.'));
	boost::to_lower(scenarioName);
	return scenarioName + ':' + std::to_string(scenarioId.getNum());
}

std::unique_ptr<CMap> Campaign::getMap(CampaignScenarioID scenarioId, IGameInfoCallback * cb) const
{
	if(!mapPieces.count(scenarioId))
		return nullptr;

	CMapService mapService;
	const auto & mapContent = mapPieces.at(scenarioId);
	return mapService.loadMap(mapContent.data(), mapContent.size(), getScenarioMapName(scenarioId), getModName(), getEncoding(), cb);
}

std::unique_ptr<CMapHeader> Campaign::getMapHeader(CampaignScenarioID scenarioId) const
{
	if(!mapPieces.count(scenarioId))
		throw std::runtime_error("Campaign " + getFilename() + " has no map for scenario " + std::to_string(scenarioId.getNum()));

	CMapService mapService;
	const auto & mapContent = mapPieces.at(scenarioId);
	return mapService.loadMapHeader(mapContent.data(), mapContent.size(), getScenarioMapName(scenarioId), getModName(), getEncoding());
}

std::shared_ptr<CMapInfo> Campaign::getMapInfo(CampaignScenarioID scenarioId) const
{
	auto mapInfo = std::make_shared<CMapInfo>();
	mapInfo->fileURI = getFilename();
	mapInfo->mapHeader = getMapHeader(scenarioId);
	return mapInfo;
}

std::unique_ptr<CMap> CampaignState::getCurrentMap(IGameInfoCallback * cb)
{
	auto result = campaign->getMap(currentMap.value(), cb);
	if(!result)
		throw std::runtime_error("Campaign " + campaign->getFilename() + " has no map for scenario " + std::to_string(currentMap->getNum()));

	// the loaded map is handed over to the caller, but its texts stay resolvable for the whole campaign
	mapTranslations[*currentMap] = result->texts;
	return result;
}

JsonNode CampaignState::crossoverSerialize(CGHeroInstance * hero)
{
	JsonNode node;
	JsonSerializer handler(nullptr, node);
	hero->serializeJsonOptions(handler);
	node.setModScope(ModScope::scopeGame());
	logGlobal->info(node.toString());
	return node;
}

std::shared_ptr<CGHeroInstance> CampaignState::crossoverDeserialize(const JsonNode & node, CMap * map)
{
	InstantIdentifierResolver resolver(*LIBRARY->identifiers());
	JsonDeserializer handler(nullptr, resolver, const_cast<JsonNode&>(node));
	auto hero = std::make_shared<CGHeroInstance>(map ? map->cb : nullptr);
	hero->ID = Obj::HERO;
	hero->serializeJsonOptions(handler);
	if (map)
	{
		hero->serializeJsonArtifacts(handler, "artifacts", map);
	}
	return hero;
}

void CampaignState::setCurrentMap(CampaignScenarioID which)
{
	assert(campaign->scenario(which).isNotVoid());

	currentMap = which;
}

void CampaignState::setCurrentMapBonus(ui8 which)
{
	chosenCampaignBonuses[*currentMap] = which;
}

std::optional<CampaignScenarioID> CampaignState::currentScenario() const
{
	return currentMap;
}

std::time_t CampaignState::getStartTime() const
{
	return startTime;
}

void CampaignState::setStartTime(std::time_t value)
{
	startTime = value;
}

const std::string & CampaignState::getSaveDirectory() const
{
	return saveDirectory;
}

void CampaignState::setSaveDirectory(const std::string & value)
{
	saveDirectory = value;
}

std::optional<CampaignScenarioID> CampaignState::lastScenario() const
{
	if (mapsConquered.empty())
		return std::nullopt;
	return mapsConquered.back();
}

std::set<CampaignScenarioID> CampaignState::conqueredScenarios() const
{
	std::set<CampaignScenarioID> result;
	result.insert(mapsConquered.begin(), mapsConquered.end());
	return result;
}

std::set<CampaignScenarioID> Campaign::allScenarios() const
{
	std::set<CampaignScenarioID> result;

	for (auto const & entry : scenarios)
	{
		if (entry.second.isNotVoid())
			result.insert(entry.first);
	}

	return result;
}

void Campaign::overrideCampaign()
{
	const JsonNode & overrides = LIBRARY->mapFormat->campaignOverrides(filename);

	if(!overrides["regions"].isNull())
		campaignRegions = CampaignRegions(overrides["regions"]);
	if (!overrides["scenarioCount"].isNull())
		numberOfScenarios = overrides["scenarioCount"].Integer();
	if(!overrides["loadingBackground"].isNull())
		loadingBackground = ImagePath::builtin(overrides["loadingBackground"].String());
	if(!overrides["videoRim"].isNull())
		videoRim = ImagePath::builtin(overrides["videoRim"].String());
	if(!overrides["introVideo"].isNull())
		introVideo = VideoPath::builtin(overrides["introVideo"].String());
	if(!overrides["outroVideo"].isNull())
		outroVideo = VideoPath::builtin(overrides["outroVideo"].String());
	if(!overrides["heroGemSorceress"].isNull())
		gemSorceressID = HeroTypeID(*LIBRARY->identifiersHandler->getIdentifier("hero", overrides["heroGemSorceress"]));
	if(!overrides["heroYogWizard"].isNull())
		yogWizardID = HeroTypeID(*LIBRARY->identifiersHandler->getIdentifier("hero", overrides["heroYogWizard"]));
	if(!overrides["heroMutareDrake"].isNull())
		mutareDrakeID = HeroTypeID(*LIBRARY->identifiersHandler->getIdentifier("hero", overrides["heroMutareDrake"]));

	restrictGarrisonsAI	= overrides["restrictedGarrisonsForAI"].Bool();
}

void Campaign::overrideCampaignScenarios()
{
	const JsonNode & overrides = LIBRARY->mapFormat->campaignOverrides(filename);

	if(!overrides["scenarios"].isNull())
	{
		auto sc = overrides["scenarios"].Vector();
		for(int i = 0; i < sc.size(); i++)
		{
			auto it = scenarios.begin();
			std::advance(it, i);
			if(!sc.at(i)["voiceProlog"].isNull())
				it->second.prolog.prologVoice = AudioPath::builtin(sc.at(i)["voiceProlog"].String());
			if(!sc.at(i)["voiceEpilog"].isNull())
				it->second.epilog.prologVoice = AudioPath::builtin(sc.at(i)["voiceEpilog"].String());
			if(!sc.at(i)["heroArmageddonsBladeBearer"].isNull())
				it->second.armageddonsBladeBearer = HeroTypeID(*LIBRARY->identifiersHandler->getIdentifier("hero", sc.at(i)["heroArmageddonsBladeBearer"]));
			if(!sc.at(i)["heroCarriedOverFromEnemy"].isNull())
				it->second.enemyHeroCarriedOver = HeroTypeID(*LIBRARY->identifiersHandler->getIdentifier("hero", sc.at(i)["heroCarriedOverFromEnemy"]));
		}
	}
}

int Campaign::scenariosCount() const
{
	return allScenarios().size();
}

const CampaignScenario & Campaign::scenario(CampaignScenarioID which) const
{
	assert(scenarios.count(which));
	assert(scenarios.at(which).isNotVoid());

	return scenarios.at(which);
}

bool CampaignState::isCampaignFinished() const
{
	// campaign with a scenario whose preconditions can not be met would otherwise never be finished
	return std::ranges::none_of(campaign->allScenarios(), [this](CampaignScenarioID scenarioID){ return isAvailable(scenarioID); });
}

HeroTypeID CampaignHeader::getYogWizardID() const
{
	return yogWizardID;
}
HeroTypeID CampaignHeader::getMutareDrakeID() const
{
	return mutareDrakeID;
}
HeroTypeID CampaignHeader::getGemSorceressID() const
{
	return gemSorceressID;
}
bool CampaignHeader::restrictedGarrisonsForAI() const
{
	return restrictGarrisonsAI;
}
