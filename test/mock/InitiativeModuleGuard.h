/*
 * InitiativeModuleGuard.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../../lib/GameLibrary.h"
#include "../../lib/GameSettings.h"
#include "../../lib/json/JsonNode.h"

/// Enables initiative module while in scope. Units read this setting on construction, so create it before them
class InitiativeModuleGuard
{
	const bool previous = LIBRARY->engineSettings()->getBoolean(EGameSettings::MODULE_INITIATIVE);

	static void set(bool value)
	{
		JsonNode config;
		config["modules"]["initiative"].Bool() = value;
		const_cast<GameSettings &>(dynamic_cast<const GameSettings &>(*LIBRARY->engineSettings())).loadBase(config);
	}

public:
	InitiativeModuleGuard() { set(true); }
	~InitiativeModuleGuard() { set(previous); }

	InitiativeModuleGuard(const InitiativeModuleGuard &) = delete;
	InitiativeModuleGuard & operator=(const InitiativeModuleGuard &) = delete;
};
