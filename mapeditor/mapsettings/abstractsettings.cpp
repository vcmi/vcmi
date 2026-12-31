/*
 * abstractsettings.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "abstractsettings.h"
#include "../mapcontroller.h"
#include "../../lib/entities/hero/CHero.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapObjects/CGCreature.h"
#include "../../lib/mapObjects/CGCreature.h"
#include "../translator.h"

int3 posFromJson(const JsonNode & json)
{
	return int3(json.Vector()[0].Integer(), json.Vector()[1].Integer(), json.Vector()[2].Integer());
}

std::vector<JsonNode> linearJsonArray(const JsonNode & json)
{
	std::vector<JsonNode> result;
	if(json.getType() == JsonNode::JsonType::DATA_STRUCT)
		result.push_back(json);
	if(json.getType() == JsonNode::JsonType::DATA_VECTOR)
	{
		for(auto & node : json.Vector())
		{
			auto subvector = linearJsonArray(node);
			result.insert(result.end(), subvector.begin(), subvector.end());
		}
	}
	return result;
}

AbstractSettings::AbstractSettings(QWidget *parent)
	: QWidget{parent}
{

}

void AbstractSettings::initialize(MapController & c)
{
	controller = &c;
}

std::string AbstractSettings::getTownName(const CMap & map, int objectIdx)
{
	std::string name;
	if(auto town = dynamic_cast<const CGTownInstance*>(map.objects.at(objectIdx).get()))
	{
		name = Translator::instance().translate(town->getNameTextID());
		
		if(name.empty())
			name = town->getTown()->getFaction()->getNameTranslated();
	}
	return name;
}

std::string AbstractSettings::getHeroName(const CMap & map, int objectIdx)
{
	std::string name;
	if(auto hero = dynamic_cast<const CGHeroInstance*>(map.objects.at(objectIdx).get()))
	{
		name = Translator::instance().translate(hero->getNameTextID());
	}
	else if(auto placeholder = dynamic_cast<const CGHeroPlaceholder*>(map.objects.at(objectIdx).get()))
	{
		if(placeholder->heroType.has_value())
			name = placeholder->heroType->toHeroType()->getNameTranslated();
		else if(placeholder->powerRank.has_value())
			name = boost::str(boost::format(QObject::tr("Hero placeholder (power rank %1)").toStdString()) % placeholder->powerRank.value());
		else
			// Hero placeholders are expected to be initialized with either heroType or powerRank.
			assert(0);
	}
	return name;
}

std::string AbstractSettings::getMonsterName(const CMap & map, int objectIdx)
{
	std::string name;
	if(auto monster = dynamic_cast<const CGCreature*>(map.objects.at(objectIdx).get()))
	{
		name = boost::str(boost::format("%1% at %2%") % monster->getObjectName().toString(&Translator::instance()) % monster->anchorPos().toString());
	}
	return name;
}

std::vector<int> AbstractSettings::getHeroTargetObjectIndexes(const CMap & map)
{
	std::vector<int> result = getObjectIndexes<const CGHeroInstance>(map);
	for(const auto * placeholder : map.getObjects<CGHeroPlaceholder>())
		result.push_back(placeholder->id.getNum());

	return result;
}

int AbstractSettings::getHeroTargetObjectByPos(const CMap & map, const int3 & pos)
{
	const auto findMatching = [&map](const auto & matches) -> int
	{
		for(const auto * hero : map.getObjects<CGHeroInstance>())
			if(matches(hero))
				return hero->id.getNum();

		for(const auto * placeholder : map.getObjects<CGHeroPlaceholder>())
			if(matches(placeholder))
				return placeholder->id.getNum();

		return -1;
	};

	// a hero next to the target also covers its position, so an exact match must win
	const int exactMatch = findMatching([&pos](const CGObjectInstance * obj){ return obj->anchorPos() == pos; });
	if(exactMatch != -1)
		return exactMatch;

	return findMatching([&pos](const CGObjectInstance * obj)
	{
		return (obj->isVisitable() && obj->visitableAt(pos)) || obj->coveringAt(pos);
	});
}

bool AbstractSettings::isHeroTargetObject(const CGObjectInstance * obj)
{
	return dynamic_cast<const CGHeroInstance *>(obj) || dynamic_cast<const CGHeroPlaceholder *>(obj);
}

JsonNode AbstractSettings::conditionToJson(const EventCondition & event)
{
	JsonNode result;
	result["condition"].Integer() = event.condition;
	result["value"].Integer() = event.value;
	result["objectType"].String() = event.objectType.toString();
	result["objectInstanceName"].String() = event.objectInstanceName;
	{
		auto & position = result["position"].Vector();
		position.resize(3);
		position[0].Float() = event.position.x;
		position[1].Float() = event.position.y;
		position[2].Float() = event.position.z;
	}
	return result;
};
