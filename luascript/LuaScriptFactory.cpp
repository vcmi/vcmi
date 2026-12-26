/*
 * LuaScriptFactory.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "LuaScriptFactory.h"

#include "LuaBattleActionType.h"
#include "LuaBattleEventScript.h"
#include "LuaDamageCalculatorScript.h"
#include "LuaScriptInstance.h"
#include "LuaScriptPool.h"
#include "LuaSpellEffect.h"

namespace scripting
{

LuaScriptStore::LuaScriptStore(LuaModule & host)
	: host(host)
{
}

LuaScriptStore::~LuaScriptStore() = default;

void LuaScriptStore::load(const ScriptTypeDescription & description, const CResourceHandler & filesystem)
{
	ScriptPath basePath = ScriptPath::builtinTODO(description.sourcePath).addPrefix("SCRIPTS/");
	loadedScripts[description.scriptId] = std::make_unique<LuaScriptInstance>(host, filesystem, description.sourceScope, basePath, description.patches);
}

const LuaScriptInstance * LuaScriptStore::get(const std::string & scriptId) const
{
	return loadedScripts.at(scriptId).get();
}

void LuaScriptStore::registerScripts(LuaScriptPool * pool) const
{
	for(const auto & script : loadedScripts)
		pool->registerScript(script.second.get());
}

LuaScriptFactory::LuaScriptFactory(LuaScriptStore & store)
	: store(store)
{
}

void LuaScriptFactory::initialize(const ScriptTypeDescription & description, const CResourceHandler & filesystem)
{
	store.load(description, filesystem);
}

std::shared_ptr<IBattleEventScript> LuaScriptFactory::createBattleEventScript(const std::string & scriptId) const
{
	return std::make_shared<LuaBattleEventScript>(store.get(scriptId));
}

std::shared_ptr<IDamageCalculatorScript> LuaScriptFactory::createDamageCalculatorScript(const std::string & scriptId) const
{
	return std::make_shared<LuaDamageCalculatorScript>(store.get(scriptId));
}

std::shared_ptr<spells::effects::Effect> LuaScriptFactory::createSpellEffect(const std::string & scriptId) const
{
	return std::make_shared<spells::effects::LuaSpellEffect>(store.get(scriptId));
}

std::shared_ptr<const BattleActionType> LuaScriptFactory::createBattleActionType(const std::string & scriptId, BattleActionID id, const ScriptedBattleActionConfig & config) const
{
	return std::make_shared<LuaBattleActionType>(store.get(scriptId), id, config);
}

}
