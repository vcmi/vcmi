/*
 * Registry.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "Registry.h"
#include "SerializableRegistar.h"
#include "../../lib/bonuses/BonusFilter.h"

#include "../../lib/battle/CBattleInfoCallback.h"
#include "../../lib/battle/Destination.h"
#include "../../lib/battle/IBattleState.h"
#include "../../lib/json/JsonNode.h"
#include "../../lib/mapObjects/CGObjectInstance.h"

#include <boost/core/demangle.hpp>

#include "Enums.h"
#include "LuaComponent.h"
#include "LuaMetaString.h"
#include "spells/TargetStepDescriptor.h"
#include "battle/SpellObstacleDescriptor.h"
#include "battle/Unit.h"
#include "battle/UnitState.h"
#include "battle/BattleHex.h"
#include "battle/BattleHexArray.h"
#include "battle/BattleActionEnvironment.h"
#include "battle/BattleActionPayloads.h"
#include "battle/Obstacle.h"
#include "spells/Mechanics.h"
#include "spells/Problem.h"
#include "library/Artifact.h"
#include "library/Bonus.h"
#include "library/Building.h"
#include "library/BonusDescriptor.h"
#include "callback/IBattleInfoCallback.h"
#include "library/Creature.h"
#include "library/Faction.h"
#include "callback/IGameInfoCallback.h"
#include "library/HeroClass.h"
#include "adventure/Calendar.h"
#include "adventure/HeroInstance.h"
#include "adventure/MapObject.h"
#include "adventure/MapScriptInit.h"
#include "adventure/TownInstance.h"
#include "library/HeroType.h"
#include "library/ResourceType.h"
#include "callback/AdventureServer.h"
#include "callback/ServerCallback.h"
#include "library/Services.h"
#include "library/Skill.h"
#include "library/Spell.h"
#include "library/SpellSchool.h"
#include "adventure/StackInstance.h"

namespace scripting::api
{

Registry::Registry()
{
	registerPrivate<ServicesProxy>();
	registerPrivate<ArtifactProxy>();
	registerPrivate<BuildingProxy>();
	registerPrivate<BonusProxy>();
	registerPrivate<BonusListProxy>();
	registerPrivate<CreatureProxy>();
	registerPrivate<FactionProxy>();
	registerPrivate<HeroClassProxy>();
	registerPrivate<HeroTypeProxy>();
	registerPrivate<ResourceTypeProxy>();
	registerPrivate<SkillProxy>();
	registerPrivate<SpellProxy>();
	registerPrivate<SpellSchoolProxy>();

	registerPrivate<HeroInstanceProxy>();
	registerPrivate<CalendarProxy>();
	registerPrivate<StackInstanceProxy>();

	registerPrivate<BattleHexProxy>();
	registerPrivate<BattleHexArrayProxy>();
	registerPrivate<UnitProxy>();
	registerPrivate<LuaUnitStateProxy>();
	registerPrivate<ObstacleProxy>();
	registerPrivate<ProblemProxy>();
	registerPrivate<MechanicsProxy>();

	registerPrivate<IBattleInfoCallbackProxy>();
	registerPrivate<IGameInfoCallbackProxy>();
	registerPrivate<ServerCallbackProxy>();
	registerPrivate<BattleActionEnvironmentProxy>();
	registerPrivate<AdventureServerProxy>();

	registerPrivate<MapObjectProxy>();
	registerPrivate<MapScriptInitProxy>();
	registerPrivate<TownInstanceProxy>();

	registerSerializable<Enums>();
	registerSerializable<LuaMetaStringStep>();
	registerSerializable<LuaMetaString>();
	registerSerializable<LuaComponent>();
	registerSerializable<BonusDescriptor>();
	registerSerializable<BonusFilter>();
	registerSerializable<SpellObstacleDescriptor>();
	registerSerializable<TargetStepDescriptor>();
	registerSerializable<ActionOptionPayload>();
	registerSerializable<ActionApproachPayload>();
	registerSerializable<ActionContextPayload>();
	registerSerializable<BattleActionPayload>();
	registerSerializable<ActionPreviewDescriptor>();
	registerSerializable<UnitMoveResultPayload>();
	registerSerializable<DamageRangePayload>();
	registerSerializable<DamageEstimationPayload>();
	registerSerializable<AttackEstimationPayload>();
	registerSerializable<SpellAreaPayload>();

	// Aliases for C++ types that have no dedicated proxy but appear in binding signatures.
	registerLuaName<CBattleInfoCallback>("Battle");
	registerLuaName<battle::UnitInfo>("UnitInfo");
	registerLuaName<battle::Destination>("Destination");
	// JsonNode fields accept any Lua value (string / number / table / …) and are funneled
	// through JsonUtils::parseBonus — surface that openness rather than `userdata`.
	registerLuaName<JsonNode>("any");

	// Named enum aliases — the proxy registrations above don't cover these because they have no proxy of their own
	registerLuaName<EHealLevel>("HealLevel");
	registerLuaName<EHealPower>("HealPower");
	registerLuaName<ESpellCastProblem>("SpellCastProblem");
	registerLuaName<::spells::AimType>("AimType");
	registerLuaName<BonusDuration::BonusDuration>("BonusDuration");
	registerLuaName<BonusSource>("BonusSource");
	registerLuaName<BonusValueType>("BonusValueType");
	registerLuaName<BonusLimitEffect>("BonusLimitEffect");
	registerLuaName<CObstacleInstance::EObstacleType>("ObstacleType");
	registerLuaName<EWallPart>("WallPart");
	registerLuaName<BattleSide>("BattleSide");
	registerLuaName<EMapDifficulty>("Difficulty");
	registerLuaName<PrimarySkill>("PrimarySkill");
	registerLuaName<PlayerColor>("PlayerColor");
	registerLuaName<EPlayerStatus>("PlayerStatus");
	registerLuaName<::spells::Mode>("SpellMode");
	registerLuaName<BattleEventType>("BattleEvent");
	registerLuaName<BattleHex::EDir>("HexDirection");

	// EWallState has no enum group of its own and is exposed as integer to Lua
	registerLuaName<EWallState>("integer");
}

std::string Registry::lookupLuaName(std::type_index t) const
{
	auto it = luaNameByType.find(t);
	if(it == luaNameByType.end())
		throw std::runtime_error("No Lua type name registered for C++ type: " + boost::core::demangle(t.name()));
	return it->second;
}

const Registry * Registry::get()
{
	static const Registry instance;
	return &instance;
}

void Registry::addPrivate(const std::string & name, const std::shared_ptr<Registar> & item)
{
	privateData[name] = item;
}

void Registry::addPublic(const std::string & name, const std::shared_ptr<Registar> & item)
{
	privateData[name] = item;
	publicData[name] = item;
}

const Registar * Registry::find(const std::string & name) const
{
	auto iter = publicData.find(name);
	if(iter == publicData.end())
		return nullptr;
	else
		return iter->second.get();
}

}
