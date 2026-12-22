/*
 * CreatureBankTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "GameStateTest.h"

#include "../../lib/CCreatureHandler.h"
#include "../../lib/GameLibrary.h"
#include "../../lib/constants/EntityIdentifiers.h"
#include "../../lib/mapObjectConstructors/AObjectTypeHandler.h"
#include "../../lib/mapObjectConstructors/CObjectClassesHandler.h"
#include "../../lib/mapObjects/CRewardableObject.h"

class CreatureBankTest : public GameStateTest
{
protected:
	/// Configures Cyclops Stockpile with the provided map presets
	std::shared_ptr<CRewardableObject> createBank(const std::function<void(Rewardable::Configuration &)> & preset)
	{
		auto & handler = LIBRARY->objtypeh->getHandlerFor(Obj::CREATURE_BANK, 0);
		auto object = std::dynamic_pointer_cast<CRewardableObject>(handler.create(gameState.get(), nullptr));
		preset(object->configuration);
		GameRandomizer randomizer(*gameState);
		handler.configureObject(object.get(), randomizer);
		return object;
	}

	/// Cyclops King, unlike Cyclops, has no further upgrades
	static int countUpgradedStacks(const Rewardable::Configuration & configuration)
	{
		int result = 0;
		for(const auto & info : configuration.info)
			for(const auto & guard : info.reward.guards)
				if(guard.getCreature()->upgrades.empty())
					++result;
		return result;
	}
};

TEST_F(CreatureBankTest, upgradedStackPresence)
{
	startTestGame();

	for(int i = 0; i < 20; ++i)
	{
		auto never = createBank([](auto & c){ c.presetVariable("map", "upgradedStack", JsonNode(false)); });
		EXPECT_EQ(countUpgradedStacks(never->configuration), 0);

		// bank keeps only the rolled variant
		auto always = createBank([](auto & c){ c.presetVariable("map", "upgradedStack", JsonNode(true)); });
		EXPECT_EQ(countUpgradedStacks(always->configuration), 1);
	}
}
