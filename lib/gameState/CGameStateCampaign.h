/*
 * CGameStateCampaign.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../GameConstants.h"
#include "../campaign/CampaignConstants.h"
#include "../serializer/Serializeable.h"

class CampaignBonus;
struct CampaignTravel;
class CampaignState;
class CGHeroInstance;
class CGameState;
class CMap;

namespace vstd
{
	class RNG;
}

struct CampaignHeroReplacement
{
	CampaignHeroReplacement(std::shared_ptr<CGHeroInstance> hero, const ObjectInstanceID & heroPlaceholderId);
	std::shared_ptr<CGHeroInstance> hero;
	ObjectInstanceID heroPlaceholderId;
	std::vector<ArtifactPosition> transferrableArtifacts;
};

class CGameStateCampaign : public Serializeable
{
	CGameState * gameState = nullptr;

	/// Contains list of heroes that may be available in this scenario
	/// temporary helper for game initialization, not serialized
	std::vector<CampaignHeroReplacement> campaignHeroReplacements;

	/// Returns ID of scenario from which hero placeholders should be selected
	std::optional<CampaignScenarioID> getHeroesSourceScenario() const;

	/// returns heroes and placeholders in where heroes will be put
	void generateCampaignHeroesToReplace();

	std::optional<CampaignBonus> currentBonus() const;

	/// Trims hero parameters that should not transfer between scenarios according to travelOptions flags
	void trimCrossoverHeroesParameters(vstd::RNG & randomGenerator, const CampaignState & campaignState);

	void replaceHeroesPlaceholders();
	void transferMissingArtifacts(const CampaignTravel & travelOptions);

	/// Turns Mutare into Mutare Drake when placing her as a crossover hero in Dragon's Blood scenario 4.
	/// No-op for any other hero, campaign, or scenario.
	void transformMutareIntoDrakeIfApplicable(CGHeroInstance & hero, const CampaignState & campaignState) const;
	/// Hero type that the given hero type has after transformMutareIntoDrakeIfApplicable
	HeroTypeID getTransformedHeroType(HeroTypeID heroType, const CampaignState & campaignState) const;

	void giveCampaignBonusToHero(CGHeroInstance * hero);

public:
	CGameStateCampaign();
	CGameStateCampaign(CGameState * owner);
	void setGamestate(CGameState * owner);

	void placeCampaignHeroes(vstd::RNG & randomGenerator);
	void initStartingResources();
	void initHeroes();
	void initTowns();

	bool playerHasStartingHero(PlayerColor player) const;
	std::unique_ptr<CMap> getCurrentMap();

	template <typename Handler> void serialize(Handler &h)
	{
		// no-op, but needed to auto-create this class if gamestate had it during serialization
	}
};
