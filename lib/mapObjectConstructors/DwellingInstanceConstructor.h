/*
* DwellingInstanceConstructor.h, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/
#pragma once

#include "CDefaultObjectTypeHandler.h"

#include "../json/JsonNode.h"
#include "../mapObjects/CGDwelling.h"

class CGDwelling;

class DLL_LINKAGE DwellingInstanceConstructor : public CDefaultObjectTypeHandler<CGDwelling>
{
	std::vector<std::vector<const CCreature *>> availableCreatures;

	JsonNode guards;
	bool bannedForRandomDwelling = false;
	AnimationPath kingdomOverviewImage;

protected:
	bool objectFilter(const CGObjectInstance * obj, std::shared_ptr<const ObjectTemplate> tmpl) const override;
	void initTypeData(LibraryLoadContext & context, const JsonNode & input) override;
	void onTemplateAdded(LibraryLoadContext & context, const std::shared_ptr<const ObjectTemplate>) override;

public:
	bool hasNameTextID() const override;
	void afterLoadFinalization(LibraryLoadContext & context) override;

	void initializeObject(CGDwelling * object) const override;
	void randomizeObject(CGDwelling * object, IGameRandomizer & gameRandomizer) const override;

	bool isBannedForRandomDwelling() const;
	bool producesCreature(const CCreature * crea) const;
	std::vector<const CCreature *> getProducedCreatures() const;
	AnimationPath getKingdomOverviewImage() const;
};
