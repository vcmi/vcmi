/*
 * IGameRandomizer.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../constants/EntityIdentifiers.h"

class CGHeroInstance;

enum class EArtifactClass;

namespace vstd
{
class RNG;
}

/// Provides source of random rolls for game entities
/// Instance of this interface only exists on server
class DLL_LINKAGE IGameRandomizer : boost::noncopyable
{
public:
	virtual ~IGameRandomizer() = default;

	virtual ArtifactID rollArtifact() = 0;
	virtual ArtifactID rollArtifact(EArtifactClass type) = 0;
	virtual ArtifactID rollArtifact(std::set<ArtifactID> filtered) = 0;

	/// Counts artifact placed without a roll as used once. Least used artifacts are rolled first
	virtual void markArtifactUsed(const ArtifactID & artifact) = 0;

	/// Rolls artifacts of Black Market. Artifacts from fixed set are kept, its missing and NONE entries are random
	virtual std::vector<ArtifactID> rollMarketArtifactSet(const std::vector<ArtifactID> & fixed) = 0;

	virtual CreatureID rollCreature() = 0;
	virtual CreatureID rollCreature(int tier) = 0;
	/// Rolls creature for a stack with provided total AI value
	/// If requested, avoids creatures for which such stack would be smaller than their usual size on adventure map
	virtual CreatureID rollCreatureForAIValue(std::optional<int> tier, int64_t totalAIValue, bool preferUsualSize) = 0;

	virtual PrimarySkill rollPrimarySkillForLevelup(const CGHeroInstance * hero) = 0;
	virtual SecondarySkill rollSecondarySkillForLevelup(const CGHeroInstance * hero, const std::set<SecondarySkill> & candidates) = 0;
	virtual std::vector<SecondarySkill> rollSecondarySkills(const CGHeroInstance * hero) = 0;

	virtual vstd::RNG & getDefault() = 0;
};
