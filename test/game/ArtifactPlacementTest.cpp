/*
 * ArtifactPlacementTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../mock/TinyH3MBuilder.h"
#include "../mock/TinyMapGameTest.h"

#include "../../lib/GameLibrary.h"
#include "../../lib/entities/artifact/CArtHandler.h"
#include "../../lib/entities/artifact/CArtifact.h"
#include "../../lib/entities/artifact/EArtifactClass.h"
#include "../../lib/mapObjectConstructors/AObjectTypeHandler.h"
#include "../../lib/mapObjectConstructors/CObjectClassesHandler.h"
#include "../../lib/mapObjects/CRewardableObject.h"
#include "../../lib/mapObjects/MiscObjects.h"
#include "../../lib/modding/ModScope.h"

namespace
{
const ArtifactID centaurAxe(7);
}

/// Non-random artifacts of the map are excluded from rolls until their class is exhausted
class ArtifactPlacementTest : public TinyMapGameTest
{
protected:
	const Services * gameServices() override { return LIBRARY; }

	void startEmptyMap()
	{
		TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
		builder.size(36, false)
			.playerActive(PlayerColor(0))
			.hero({5, 5, 0}, HeroTypeID(0), PlayerColor(0));
		startWithMap(std::move(builder));
	}

	/// Checks that all treasure artifacts except Centaur's Axe are rolled first
	void expectAxeIsAvoided(const CGObjectInstance & object)
	{
		GameRandomizer probe(*gameState());
		std::set<ArtifactID> treasures;
		while(treasures.insert(probe.rollArtifact(EArtifactClass::ART_TREASURE)).second);
		ASSERT_TRUE(treasures.count(centaurAxe));

		GameRandomizer randomizer(*gameState());
		object.markFixedArtifacts(randomizer);
		for(size_t i = 0; i + 1 < treasures.size(); ++i)
			ASSERT_NE(randomizer.rollArtifact(EArtifactClass::ART_TREASURE), centaurAxe) << "roll " << i;
	}

	template<typename ObjectType>
	std::shared_ptr<ObjectType> createObject(MapObjectID type)
	{
		return std::dynamic_pointer_cast<ObjectType>(LIBRARY->objtypeh->getHandlerFor(type, 0).create(gameState().get(), nullptr));
	}

	static JsonNode axeIdentifier()
	{
		JsonNode result(centaurAxe.toArtifact()->getJsonKey());
		result.setModScope(ModScope::scopeGame());
		return result;
	}
};

TEST_F(ArtifactPlacementTest, randomArtifactsOnMapAvoidPlacedArtifact)
{
	const size_t treasuresCount = std::ranges::count_if(LIBRARY->arth->getDefaultAllowed(), [](const ArtifactID & artifact)
	{
		return artifact.toArtifact()->aClass == EArtifactClass::ART_TREASURE && LIBRARY->arth->legalArtifact(artifact);
	});

	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(72, false)
		.playerActive(PlayerColor(0))
		.hero({70, 70, 0}, HeroTypeID(0), PlayerColor(0));

	// placed artifact goes last, to ensure that it is taken into account before all random ones
	for(size_t i = 0; i + 1 < treasuresCount; ++i)
		builder.randomArtifact(int3(2 + 3 * (i % 20), 2 + 3 * (i / 20), 0), Obj::RANDOM_TREASURE_ART);
	builder.artifact({2, 60, 0}, centaurAxe);
	startWithMap(std::move(builder));

	std::set<ArtifactID> artifacts;
	const auto objects = gameState()->getMap().getObjects<CGArtifact>();
	for(const auto * object : objects)
		artifacts.insert(object->getArtifactType());

	EXPECT_EQ(objects.size(), treasuresCount);
	EXPECT_EQ(artifacts.size(), treasuresCount) << "every artifact must be placed exactly once";
}

TEST_F(ArtifactPlacementTest, artifactInBankIsAvoided)
{
	startEmptyMap();
	auto bank = createObject<CRewardableObject>(Obj::DRAGON_UTOPIA);
	JsonNode artifacts;
	artifacts.Vector().emplace_back(); // random
	artifacts.Vector().push_back(axeIdentifier());
	bank->configuration.presetVariable("map", "artifacts", artifacts);
	expectAxeIsAvoided(*bank);
}

TEST_F(ArtifactPlacementTest, artifactInRewardableObjectIsAvoided)
{
	startEmptyMap();
	auto object = createObject<CRewardableObject>(Obj::WARRIORS_TOMB);
	object->configuration.presetVariable("artifact", "gainedArtifact", axeIdentifier());
	expectAxeIsAvoided(*object);
}
