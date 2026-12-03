/*
 * AICoreJson.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../../lib/json/JsonNode.h"

class int3;
class ResourceSet;
class CCreatureSet;
struct ArmyDescriptor;
struct Component;

/// JSON helpers shared by the AI front ends (ExternalAI, ModelAI)
namespace AICore
{
/// Version of the JSON protocol spoken by ExternalAI and used for observations
constexpr int PROTOCOL_VERSION = 2;

JsonNode tileToJson(const int3 & tile);
/// Reads [x, y, z]; returns false if the node is not a 3-element array
bool tileFromJson(const JsonNode & node, int3 & tile);
JsonNode resourcesToJson(const ResourceSet & resources);
JsonNode armyToJson(const CCreatureSet & army);
/// Another player's or a neutral army as a player sees it: exact "count" if the descriptor is detailed,
/// otherwise "count_range" such as "10-19" ("unknown" when the game hides it)
JsonNode armyDescriptorToJson(const ArmyDescriptor & army);

JsonNode okResult();
JsonNode errorResult(const std::string & message);

/// A choice of a dialog question: {"value": value, "label": label}
JsonNode choice(int value, const std::string & label);
/// Short machine-readable label of a dialog component, e.g. "resource:gold:500"
std::string componentLabel(const Component & component);

/// One JSON object per line, as written to sockets and transcripts
std::string toJsonLine(const JsonNode & message);
}
