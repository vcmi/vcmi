/*
 * TreasurePlacerTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../../lib/mapObjectConstructors/RandomMapInfo.h"
#include "../../lib/rmg/Functions.h"
#include "../../lib/rmg/ObjectInfo.h"
#include "../../lib/rmg/modificators/TreasurePlacer.h"
#include "../../lib/constants/EntityIdentifiers.h"

namespace test
{
using namespace ::testing;

TEST(TreasurePlacerTest, ApplyCommonObjectDefaultsFillsValueFromDefaults)
{
	/*
	 * Asserts: a commonObjects entry with only rarity keeps that rarity and takes value from the
	 * object type's rmg defaults.
	 * Pass: value 900 from defaults, probability 500 unchanged, returns true.
	 * Fail: the value stays 0, rarity is overwritten, or the call returns false.
	 */

	ObjectInfo object;
	object.value = 0;
	object.probability = 500;
	RandomMapInfo defaults;
	defaults.value = 900;
	defaults.rarity = 40;

	EXPECT_TRUE(TreasurePlacer::applyCommonObjectDefaults(object, defaults));
	EXPECT_EQ(object.value, 900u);
	EXPECT_EQ(object.probability, 500);
}

TEST(TreasurePlacerTest, ApplyCommonObjectDefaultsFillsRarityFromDefaults)
{
	/*
	 * Asserts: a commonObjects entry with only value keeps that value and takes rarity from the
	 * object type's rmg defaults.
	 * Pass: probability 40 from defaults, value 900 unchanged, returns true.
	 * Fail: the rarity stays 0, value is overwritten, or the call returns false.
	 */

	ObjectInfo object;
	object.value = 900;
	object.probability = 0;
	RandomMapInfo defaults;
	defaults.value = 1000;
	defaults.rarity = 40;

	EXPECT_TRUE(TreasurePlacer::applyCommonObjectDefaults(object, defaults));
	EXPECT_EQ(object.value, 900u);
	EXPECT_EQ(object.probability, 40);
}

TEST(TreasurePlacerTest, ApplyCommonObjectDefaultsKeepsBothWhenSet)
{
	/*
	 * Asserts: an entry that sets both value and rarity is left unchanged.
	 * Pass: value 900 and probability 50 stay as written, returns true.
	 * Fail: a field is replaced from the defaults.
	 */

	ObjectInfo object;
	object.value = 900;
	object.probability = 50;
	RandomMapInfo defaults;
	defaults.value = 1000;
	defaults.rarity = 40;

	EXPECT_TRUE(TreasurePlacer::applyCommonObjectDefaults(object, defaults));
	EXPECT_EQ(object.value, 900u);
	EXPECT_EQ(object.probability, 50);
}

TEST(TreasurePlacerTest, ApplyCommonObjectDefaultsRejectsMissingDefault)
{
	/*
	 * Asserts: an entry without a value is rejected when the object type also has no rmg value.
	 * Pass: returns false when defaults.value is 0 and the entry value is 0.
	 * Fail: the entry is accepted with a made-up value.
	 */

	ObjectInfo object;
	object.value = 0;
	object.probability = 50;
	RandomMapInfo defaults;
	defaults.value = 0;
	defaults.rarity = 40;

	EXPECT_FALSE(TreasurePlacer::applyCommonObjectDefaults(object, defaults));
}

namespace
{
struct TreasurePlacerPoolAccess : public TreasurePlacer
{
	using TreasurePlacer::ObjectPool;
};
}

TEST(TreasurePlacerTest, ObjectPoolRefusesZeroRarity)
{
	/*
	 * Asserts: the treasure pool refuses objects with rarity 0 and keeps the others.
	 * A zero-rarity candidate can be the only one in getRandomObject's value window, which then
	 * draws from 1 to a total of 0 and aborts generation with "Invalid range provided: 1 ... 0".
	 * Pass: only the rarity-1 object is in the pool.
	 * Fail: the rarity-0 object is in the pool, or the rarity-1 object is missing.
	 */

	TreasurePlacerPoolAccess::ObjectPool pool;

	ObjectInfo zeroRarity(Obj::RESOURCE, 0);
	zeroRarity.value = 1500;
	zeroRarity.probability = 0;
	pool.addObject(zeroRarity);

	ObjectInfo lowestRarity(Obj::RESOURCE, 1);
	lowestRarity.value = 1500;
	lowestRarity.probability = 1;
	pool.addObject(lowestRarity);

	const auto & objects = pool.getPossibleObjects();
	ASSERT_EQ(objects.size(), 1u);
	EXPECT_EQ(objects.front().getCompoundID().secondaryID, 1);
	EXPECT_EQ(objects.front().probability, 1);
}

TEST(TreasurePlacerTest, TreasureMinDistanceWithoutPreplacedObjects)
{
	/*
	 * Asserts: with no objects placed before treasures, the spacing threshold is the treasure-only
	 * formula min / 10 / density under a square root.
	 * Pass: sqrt(1200) for min 12000, density 1.
	 * Fail: any other value, i.e. an empty zone changes the spacing of treasures.
	 */

	EXPECT_FLOAT_EQ(treasureMinDistance(12000, 1, 0, 3600), std::sqrt(1200.0f));
}

TEST(TreasurePlacerTest, TreasureMinDistanceCountsPreplacedObjectsAsDensity)
{
	/*
	 * Asserts: each object placed before treasures adds density as one treasure pile would
	 * (400 / zone area per object).
	 * Pass: 18 objects in 3600 tiles add density 2, so sqrt(12000 / 10 / 3) = 20.
	 * Fail: the objects are ignored (sqrt(1200)) or weighted differently.
	 */

	EXPECT_FLOAT_EQ(treasureMinDistance(12000, 1, 18, 3600), 20.0f);
}

TEST(TreasurePlacerTest, TreasureMinDistanceClampsTierMin)
{
	/*
	 * Asserts: a tier min above 30000 is clamped to 30000.
	 * Pass: sqrt(30000 / 10 / 3) = sqrt(1000) for min 50000, density 3.
	 * Fail: the unclamped sqrt(50000 / 10 / 3).
	 */

	EXPECT_FLOAT_EQ(treasureMinDistance(50000, 3, 0, 3600), std::sqrt(1000.0f));
}

TEST(TreasurePlacerTest, TreasureMinDistanceNeverBelowThree)
{
	/*
	 * Asserts: the squared threshold never drops below 3, however dense the zone.
	 * Pass: 3 for min 100, density 21 plus 18 objects in 3600 tiles.
	 * Fail: a value of 2 or less, which lets a pile touch another object diagonally (squared distance 2).
	 */

	EXPECT_FLOAT_EQ(treasureMinDistance(100, 21, 18, 3600), 3.0f);
}

TEST(TreasurePlacerTest, TreasureMinDistanceIgnoresPreplacedObjectsInEmptyArea)
{
	/*
	 * Asserts: a zone with no tiles adds no density from objects instead of dividing by zero.
	 * Pass: sqrt(1200) for min 12000, density 1, 18 objects, area 0.
	 * Fail: infinity, NaN or 1 from a division by the zero area.
	 */

	EXPECT_FLOAT_EQ(treasureMinDistance(12000, 1, 18, 0), std::sqrt(1200.0f));
}

}
