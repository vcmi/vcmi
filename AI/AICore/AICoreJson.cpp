/*
 * AICoreJson.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "AICoreJson.h"

#include "../../lib/CCreatureHandler.h"
#include "../../lib/gameState/InfoAboutArmy.h"
#include "../../lib/mapObjects/army/CCreatureSet.h"
#include "../../lib/ResourceSet.h"
#include "../../lib/int3.h"
#include "../../lib/networkPacks/Component.h"

namespace AICore
{
JsonNode tileToJson(const int3 & tile)
{
	JsonNode result;
	result.Vector().emplace_back(static_cast<int32_t>(tile.x));
	result.Vector().emplace_back(static_cast<int32_t>(tile.y));
	result.Vector().emplace_back(static_cast<int32_t>(tile.z));
	return result;
}

bool tileFromJson(const JsonNode & node, int3 & tile)
{
	if(!node.isVector() || node.Vector().size() != 3)
		return false;
	const auto & v = node.Vector();
	tile = int3(static_cast<int>(v[0].Integer()), static_cast<int>(v[1].Integer()), static_cast<int>(v[2].Integer()));
	return true;
}

JsonNode resourcesToJson(const ResourceSet & resources)
{
	JsonNode result;
	result.Struct(); // keep "{}" for an empty set
	for(const auto & [resource, amount] : resources)
		result[GameResID::encode(resource.getNum())].Integer() = amount;
	return result;
}

JsonNode armyToJson(const CCreatureSet & army)
{
	JsonNode result;
	result.Vector();
	for(const auto & [slot, stack] : army.Slots())
	{
		if(!stack->getType())
			continue;
		JsonNode entry;
		entry["slot"].Integer() = slot.getNum();
		entry["creature"].String() = stack->getCreature()->getJsonKey();
		entry["creature_id"].Integer() = stack->getCreature()->getId().getNum();
		entry["count"].Integer() = stack->getCount();
		result.Vector().push_back(entry);
	}
	return result;
}

JsonNode armyDescriptorToJson(const ArmyDescriptor & army)
{
	JsonNode result;
	result.Vector();
	for(const auto & [slot, stack] : army)
	{
		if(!stack.getCreature())
			continue;
		JsonNode entry;
		entry["creature"].String() = stack.getCreature()->getJsonKey();
		entry["creature_id"].Integer() = stack.getId().getNum();
		if(army.isDetailed)
			entry["count"].Integer() = stack.getCount();
		else
		{
			const auto quantity = static_cast<CCreature::CreatureQuantityId>(stack.getCount());
			entry["count_range"].String() = stack.getCount() > 0 ? CCreature::getQuantityRangeStringForId(quantity) : "unknown";
		}
		result.Vector().push_back(entry);
	}
	return result;
}

JsonNode okResult()
{
	JsonNode result;
	result["ok"].Bool() = true;
	return result;
}

JsonNode errorResult(const std::string & message)
{
	JsonNode result;
	result["ok"].Bool() = false;
	result["error"].String() = message;
	return result;
}

JsonNode choice(int value, const std::string & label)
{
	JsonNode result;
	result["value"].Integer() = value;
	result["label"].String() = label;
	return result;
}

namespace
{
const char * componentTypeName(ComponentType type)
{
	switch(type)
	{
		case ComponentType::PRIM_SKILL: return "primary_skill";
		case ComponentType::SEC_SKILL: return "secondary_skill";
		case ComponentType::RESOURCE: return "resource";
		case ComponentType::RESOURCE_PER_DAY: return "resource_per_day";
		case ComponentType::CREATURE: return "creature";
		case ComponentType::ARTIFACT: return "artifact";
		case ComponentType::SPELL_SCROLL: return "spell_scroll";
		case ComponentType::MANA: return "mana";
		case ComponentType::EXPERIENCE: return "experience";
		case ComponentType::LEVEL: return "level";
		case ComponentType::SPELL: return "spell";
		case ComponentType::MORALE: return "morale";
		case ComponentType::LUCK: return "luck";
		case ComponentType::BUILDING: return "building";
		case ComponentType::HERO_PORTRAIT: return "hero";
		case ComponentType::FLAG: return "flag";
		default: return "none";
	}
}
}

std::string componentLabel(const Component & component)
{
	std::string label = componentTypeName(component.type);
	if(component.subType.getNum() >= 0)
		label += ":" + component.subType.toString();
	if(component.value)
		label += ":" + std::to_string(*component.value);
	return label;
}

std::string toJsonLine(const JsonNode & message)
{
	// JsonWriter's "compact" mode still breaks lines; raw newlines only occur between tokens
	// (newlines inside strings are escaped), so flattening keeps the JSON valid.
	std::string line = message.toString();
	std::replace(line.begin(), line.end(), '\n', ' ');
	std::replace(line.begin(), line.end(), '\t', ' ');
	return line;
}
}
