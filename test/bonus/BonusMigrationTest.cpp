/*
 * BonusMigrationTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "../../lib/bonuses/BonusMigration.h"
#include "../../lib/json/JsonNode.h"

static JsonNode legacyEnchanted(int value)
{
	JsonNode ability;
	ability["type"].String() = "ENCHANTED";
	ability["subtype"].String() = "shield";
	ability["val"].Integer() = value;
	return ability;
}

TEST(BonusMigrationTest, EnchantedKeepsMasteryInValue)
{
	JsonNode migrated;
	ASSERT_TRUE(BonusMigration::migrateBonus(legacyEnchanted(2), migrated));

	EXPECT_EQ(migrated["type"].String(), "BATTLE_EVENT_TRIGGER");
	EXPECT_EQ(migrated["subtype"].String(), "enchanted");
	EXPECT_EQ(migrated["val"].Integer(), 2);
	EXPECT_EQ(migrated["addInfo"]["spell"].String(), "shield");
	EXPECT_FALSE(migrated["addInfo"]["massive"].Bool());
}

TEST(BonusMigrationTest, EnchantedUnpacksMassEffect)
{
	JsonNode migrated;
	ASSERT_TRUE(BonusMigration::migrateBonus(legacyEnchanted(4), migrated));

	EXPECT_EQ(migrated["val"].Integer(), 1);
	EXPECT_TRUE(migrated["addInfo"]["massive"].Bool());
}

static JsonNode migrateNumeric(const std::string & type, int subtype)
{
	JsonNode ability;
	ability["type"].String() = type;
	ability["subtype"].Integer() = subtype;
	JsonNode migrated;
	EXPECT_TRUE(BonusMigration::migrateBonus(ability, migrated));
	return migrated["addInfo"];
}

TEST(BonusMigrationTest, NumericSubtypesKeepTheirVariant)
{
	EXPECT_FALSE(migrateNumeric("SOUL_STEAL", 1)["permanent"].Bool());
	EXPECT_TRUE(migrateNumeric("SOUL_STEAL", 0)["permanent"].Bool());
	EXPECT_EQ(migrateNumeric("TRANSMUTATION", 0)["transmuteBy"].String(), "health");
	EXPECT_EQ(migrateNumeric("DESTRUCTION", 0)["killBy"].String(), "percentage");
	EXPECT_EQ(migrateNumeric("DEATH_STARE", 0)["situation"].String(), "melee");
	EXPECT_EQ(migrateNumeric("DEATH_STARE", 5)["situation"].String(), "rangedDistanceAndWallPenalty");
}

TEST(BonusMigrationTest, AddInfoListIsUnwrapped)
{
	JsonNode ability;
	ability["type"].String() = "DEATH_STARE";
	ability["addInfo"].Vector().emplace_back("deathStare");

	JsonNode migrated;
	ASSERT_TRUE(BonusMigration::migrateBonus(ability, migrated));
	EXPECT_EQ(migrated["addInfo"]["spell"].String(), "deathStare");
}
