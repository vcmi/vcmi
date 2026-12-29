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

#include "../../lib/entities/artifact/CArtifact.h"
#include "../../lib/CCreatureHandler.h"
#include "../../lib/GameLibrary.h"
#include "../../lib/constants/EntityIdentifiers.h"
#include "../../lib/mapObjectConstructors/AObjectTypeHandler.h"
#include "../../lib/mapObjectConstructors/CObjectClassesHandler.h"
#include "../../lib/mapObjects/CRewardableObject.h"
#include "../../lib/modding/ModScope.h"

class CreatureBankTest : public GameStateTest
{
protected:
	/// Configures bank with the provided map presets
	std::shared_ptr<CRewardableObject> createBank(Obj type, const std::function<void(Rewardable::Configuration &)> & preset)
	{
		auto & handler = LIBRARY->objtypeh->getHandlerFor(type, 0);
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
		auto never = createBank(Obj::CREATURE_BANK, [](auto & c){ c.presetVariable("map", "upgradedStack", JsonNode(false)); });
		EXPECT_EQ(countUpgradedStacks(never->configuration), 0);

		// bank keeps only the rolled variant
		auto always = createBank(Obj::CREATURE_BANK, [](auto & c){ c.presetVariable("map", "upgradedStack", JsonNode(true)); });
		EXPECT_EQ(countUpgradedStacks(always->configuration), 1);
	}
}

TEST_F(CreatureBankTest, fixedArtifacts)
{
	startTestGame();

	const ArtifactID fixed(7); // Centaur's Axe
	ASSERT_EQ(fixed.toArtifact()->aClass, EArtifactClass::ART_TREASURE);

	// map lists artifacts from relics to treasures: random relic, then fixed artifact instead of major one
	JsonNode artifacts;
	artifacts.Vector().emplace_back();
	artifacts.Vector().emplace_back(fixed.toArtifact()->getJsonKey());
	artifacts.setModScope(ModScope::scopeGame());

	auto bank = createBank(Obj::DRAGON_UTOPIA, [&](auto & c)
	{
		c.presetVariable("dice", "map", JsonNode(0)); // variant with 4 artifacts
		c.presetVariable("map", "artifacts", artifacts);
	});

	const auto & granted = bank->configuration.info.at(0).reward.grantedArtifacts;
	ASSERT_EQ(granted.size(), 4u);
	EXPECT_EQ(granted[2], fixed);
	EXPECT_EQ(granted[3].toArtifact()->aClass, EArtifactClass::ART_RELIC);
	EXPECT_EQ(std::ranges::count(granted, fixed), 1) << "random treasure must not repeat fixed artifact";
}
