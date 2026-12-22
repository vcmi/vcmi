/*
 * BattleAISettings.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "BattleAISettings.h"

#include "../../lib/constants/StringConstants.h"
#include "../../lib/json/JsonUtils.h"
#include "../../lib/json/JsonValidator.h"

BattleAISettings BattleAISettings::load(const std::string & aiType, int difficulty)
{
	const JsonNode config = JsonUtils::assembleFromFiles("config/ai/battleai/battleai-settings");
	const JsonNode & typeConfig = config[aiType];
	const std::string difficultyName = GameConstants::DIFFICULTY_NAMES.at(difficulty);

	// difficulty entries contain only overrides of "base"
	JsonNode node = typeConfig[difficultyName];
	JsonUtils::inherit(node, typeConfig["base"]);

	JsonValidator validator;
	if(!validator.validate(node, "vcmi:battleAISettings", "battleai-settings " + aiType + "/" + difficultyName))
	{
		logAi->error("Settings of BattleAI for %s at %s difficulty are invalid, defaults are used", aiType, difficultyName);
		return BattleAISettings();
	}

	BattleAISettings result;
	result.useSpells = node["useSpells"].Bool();
	result.simulationTurns = node["simulationTurns"].Integer();
	result.spellCastChance = node["spellCastChance"].Integer();
	result.topCasts = node["topCasts"].Integer();
	result.waitedAttacks = node["waitedAttacks"].Integer();
	result.moveTowardsUnreachableWithAttack = node["moveTowardsUnreachableWithAttack"].Bool();
	result.blockingCheckTurns = node["blockingCheckTurns"].Integer();
	result.recomputeAllDamageAfterCast = node["recomputeAllDamageAfterCast"].Bool();
	result.lopsidedStrengthRatio = node["lopsidedStrengthRatio"].Float();
	return result;
}
