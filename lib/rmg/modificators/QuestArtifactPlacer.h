/*
* QuestArtifactPlacer, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/

#pragma once
#include "../Zone.h"
#include "../Functions.h"
#include "../../mapObjects/ObjectTemplate.h"

#include <functional>

class QuestArtifactPlacer : public Modificator
{
public:
	MODIFICATOR(QuestArtifactPlacer);

	struct TargetZoneTiers
	{
		std::vector<TRmgTemplateZoneId> preferred; ///< accepting zones 2 steps away
		std::vector<TRmgTemplateZoneId> fallback;  ///< accepting zones 1 step away
	};

	void process() override;
	void init() override;

	/// not water, not sealed, and no questArtifact (or "all") category ban
	static bool acceptsQuestArtifacts(const Zone & zone);
	/// distances: one row of the zone placer's distance map
	static TargetZoneTiers targetZoneTiers(const std::map<int, size_t> & distances, const std::function<bool(TRmgTemplateZoneId)> & accepts);

	void addQuestArtifact(const ArtifactID& id, ui32 desiredValue);
	void removeQuestArtifact(const ArtifactID& id);
	void rememberPotentialArtifactToReplace(CGObjectInstance* obj, ui32 value);
	CGObjectInstance * drawObjectToReplace(ui32 desiredValue);
	std::vector<CGObjectInstance*> getPossibleArtifactsToReplace() const;
	void placeQuestArtifacts(vstd::RNG & rand);
	void dropReplacedArtifact(const CGObjectInstance* obj);

	size_t getMaxQuestArtifactCount() const;
	[[nodiscard]] ArtifactID drawRandomArtifact();
	void addRandomArtifact(const ArtifactID & artid);

protected:
	struct QuestArtifactRequest
	{
		ArtifactID id;
		ui32 desiredValue;
	};

	struct ReplacementCandidate
	{
		CGObjectInstance* object;
		ui32 value;
	};

	TargetZoneTiers questArtTiers;
	std::vector<QuestArtifactRequest> questArtifactsToPlace;
	std::vector<ReplacementCandidate> artifactsToReplace; //Common artifacts which may be replaced by quest artifacts from other zones

	size_t maxQuestArtifacts;
	std::vector<ArtifactID> questArtifacts;
};
