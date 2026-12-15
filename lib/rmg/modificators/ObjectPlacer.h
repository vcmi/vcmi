/*
* ObjectPlacer.h, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/
#pragma once
#include "../Zone.h"

class ObjectPlacer: public Modificator
{
public:
	MODIFICATOR(ObjectPlacer);

	void process() override;
	void init() override;

protected:
	using ObjectList = std::vector<std::pair<std::shared_ptr<CGObjectInstance>, ui32>>;
	/// Instances of every entry of `set`, paired with their guard strength, unshuffled
	ObjectList createObjects(const ObjectConfig::RequiredObjectSet & set);
	/// Instance of `id` (a random subtype with graphics for the zone terrain when unspecified) with its guard strength; nullopt when no subtype has such graphics
	std::optional<ObjectList::value_type> createObject(CompoundMapObjectID id, std::optional<ui32> guard);
	/// Concrete dwellings for required randomDwellingLvl entries, one candidate picked per instance
	void addRandomDwellings(ObjectList & objects, const std::map<ObjectConfig::RequiredRandomDwellingKey, ObjectConfig::RequiredRandomDwelling> & dwellings);
	void addPandoraBoxes(ObjectList & objects, const std::map<std::string, ObjectConfig::RequiredPandoraBox> & boxes);
	void addSeerHuts(ObjectList & objects, const std::map<std::string, ObjectConfig::RequiredSeerHut> & huts);
};
