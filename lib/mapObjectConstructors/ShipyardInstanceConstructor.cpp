/*
* ShipyardInstanceConstructor.cpp, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/
#include "StdInc.h"
#include "ShipyardInstanceConstructor.h"

#include "../GameLibrary.h"
#include "../mapObjects/MiscObjects.h"
#include "../modding/IdentifierStorage.h"
#include "../modding/LibraryLoadContext.h"
#include "../texts/CGeneralTextHandler.h"
#include "../texts/TextIdentifier.h"

void ShipyardInstanceConstructor::initTypeData(LibraryLoadContext & context, const JsonNode & config)
{
	parameters = config;
	kingdomOverviewImage = AnimationPath::fromJson(config["kingdomOverviewImage"]);

	auto loadTextID = [&](const std::string & key) -> std::string
	{
		const std::string text = config[key].String();
		if(!text.empty() && text.front() == '@')
			return text.substr(1);

		const std::string textID = TextIdentifier(getBaseTextID(), key).get();
		context.lib.generaltexth->registerString(config.getModScope(), textID, config[key]);
		return textID;
	};

	dialogTitleTextID = loadTextID("dialogTitle");
	buildButtonTooltipTextID = loadTextID("buildButtonTooltip");
	cancelButtonTooltipTextID = loadTextID("cancelButtonTooltip");
}

void ShipyardInstanceConstructor::initializeObject(CGShipyard * shipyard) const
{
	shipyard->createdBoat = BoatId(*LIBRARY->identifiers()->getIdentifier("core:boat", parameters["boat"]));
}

AnimationPath ShipyardInstanceConstructor::getKingdomOverviewImage() const
{
	return kingdomOverviewImage;
}

std::string ShipyardInstanceConstructor::getDialogTitleTextID() const
{
	return dialogTitleTextID;
}

std::string ShipyardInstanceConstructor::getBuildButtonTooltipTextID() const
{
	return buildButtonTooltipTextID;
}

std::string ShipyardInstanceConstructor::getCancelButtonTooltipTextID() const
{
	return cancelButtonTooltipTextID;
}
