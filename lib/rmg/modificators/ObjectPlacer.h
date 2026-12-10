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
};
