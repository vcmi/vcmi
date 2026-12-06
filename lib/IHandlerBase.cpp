/*
 * IHandlerBase.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "IHandlerBase.h"
#include "json/JsonNode.h"
#include "modding/IdentifierStorage.h"
#include "modding/ModScope.h"
#include "modding/CModHandler.h"
#include "modding/LibraryLoadContext.h"
#include "GameLibrary.h"

std::string IHandlerBase::getScopeBuiltin()
{
	return ModScope::scopeBuiltin();
}

void IHandlerBase::registerObject(LibraryLoadContext & context, const std::string & scope, const std::vector<std::string> & typeNames, const std::string & name, const JsonNode & data, si32 index)
{
	for(const auto & typeName : typeNames)
		registerObject(context, scope, typeName, name, data, index);
}

void IHandlerBase::registerObject(LibraryLoadContext & context, const std::string & scope, const std::string & typeName, const std::string & name, const JsonNode & data, si32 index)
{
	context.lib.identifiersHandler->registerObject(scope, typeName, name, index);
	for(const auto & compatID : data["compatibilityIdentifiers"].Vector())
	{
		// an identifier added by a patch of another mod's object belongs to the patching mod, which used that name before
		const std::string & compatScope = compatID.getModScope().empty() ? scope : compatID.getModScope();

		if (name != compatID.String())
			context.lib.identifiersHandler->registerObject(compatScope, typeName, compatID.String(), index);
		else
			logMod->warn("Mod '%s' %s '%s': compatibility identifier has same name as object itself!", scope, typeName, name);
	}
}

std::optional<int32_t> IHandlerBase::resolveIdentifier(const std::string & scope, const std::string & typeName, const std::string & name) const
{
	return LIBRARY->identifiersHandler->getIdentifier(scope, typeName, name);
}
