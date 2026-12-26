/*
 * ObjectConfigTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../../lib/GameLibrary.h"
#include "../../lib/constants/EntityIdentifiers.h"
#include "../../lib/mapObjectConstructors/AObjectTypeHandler.h"
#include "../../lib/mapObjectConstructors/CObjectClassesHandler.h"
#include "../../lib/modding/IdentifierStorage.h"
#include "../../lib/modding/ModScope.h"
#include "../../lib/rmg/ObjectConfig.h"
#include "../../lib/rmg/ObjectInfo.h"
#include "../../lib/serializer/JsonDeserializer.h"
#include "../../lib/serializer/JsonSerializer.h"

#include <optional>

namespace test
{
using namespace ::testing;

class ObjectConfigTest : public Test
{
protected:
	static CompoundMapObjectID creatureBank(si32 secondary = 0)
	{
		return CompoundMapObjectID(Obj::CREATURE_BANK, secondary);
	}

	static CompoundMapObjectID cartographer(si32 secondary)
	{
		return CompoundMapObjectID(Obj::CARTOGRAPHER, secondary);
	}

	static CompoundMapObjectID scholar()
	{
		return CompoundMapObjectID(Obj::SCHOLAR, 0);
	}

	static CompoundMapObjectID scholarType()
	{
		return CompoundMapObjectID(Obj::SCHOLAR, -1);
	}

	static CompoundMapObjectID refugeeCamp()
	{
		return CompoundMapObjectID(Obj::REFUGEE_CAMP, 0);
	}

	static CompoundMapObjectID refugeeCampType()
	{
		return CompoundMapObjectID(Obj::REFUGEE_CAMP, -1);
	}

	static CompoundMapObjectID warMachineFactory()
	{
		return CompoundMapObjectID(Obj::WAR_MACHINE_FACTORY, -1);
	}

	static CompoundMapObjectID unicornGlade()
	{
		const auto & handler = LIBRARY->objtypeh->getHandlerFor(*LIBRARY->identifiers(), "core", "creatureGeneratorCommon", "unicornGlade");
		return CompoundMapObjectID(handler.getIndex(), handler.getSubIndex());
	}

	static ObjectInfo makeCustomObject(CompoundMapObjectID id, ui32 value)
	{
		ObjectInfo info(id);
		info.value = value;
		info.probability = 50;
		return info;
	}

	static JsonNode pandoraBox(const std::string & text)
	{
		return JsonNode(text.data(), text.size(), "ObjectConfigTest");
	}

	static const ObjectInfo * findConfigured(const ObjectConfig & config, CompoundMapObjectID id)
	{
		for(const auto & object : config.getConfiguredObjects())
		{
			if(object.getCompoundID() == id)
				return &object;
		}
		return nullptr;
	}

	static SpellID spellId(const std::string & name)
	{
		auto id = LIBRARY->identifiers()->getIdentifier("core", "spell", name);
		if(!id)
			throw std::runtime_error("unknown spell: " + name);
		return SpellID(*id);
	}

	static ObjectConfig loadConfig(const std::string & text)
	{
		JsonNode json(text.data(), text.size(), "ObjectConfigTest");
		// Identifier requests need a mod scope; mod loading sets it, a test string does not
		json.setModScope(ModScope::scopeBuiltin());
		ObjectConfig config;
		InstantIdentifierResolver resolver(*LIBRARY->identifiers());
		JsonDeserializer handler(nullptr, resolver, json);
		config.serializeJson(handler, *LIBRARY->objtypeh);
		return config;
	}

	static JsonNode saveConfig(ObjectConfig & config)
	{
		JsonNode saved;
		JsonSerializer handler(nullptr, saved);
		config.serializeJson(handler, *LIBRARY->objtypeh);
		return saved;
	}

	static const ObjectConfig::SpellScrollInfo * findScroll(const ObjectConfig & config, SpellID spell)
	{
		for(const auto & scroll : config.getSpellScrolls())
		{
			if(scroll.spell == spell)
				return &scroll;
		}
		return nullptr;
	}

	static const ObjectConfig::RandomDwellingInfo * findRandomDwelling(
		const ObjectConfig & config, ui16 level, std::optional<FactionID> faction)
	{
		for(const auto & dwelling : config.getRandomDwellings())
		{
			if(dwelling.level == level && dwelling.faction == faction)
				return &dwelling;
		}
		return nullptr;
	}

	static const ObjectConfig::RequiredRandomDwelling * findRequiredRandomDwelling(
		const ObjectConfig & config, ui16 level, std::optional<FactionID> faction)
	{
		const auto & dwellings = config.getRequiredRandomDwellings();
		auto it = dwellings.find({level, faction});
		if(it == dwellings.end())
			return nullptr;
		return &it->second;
	}
};

TEST_F(ObjectConfigTest, EmptyZoneInheritsAllSections)
{
	/*
	 * Asserts: a zone with no customObjects of its own inherits all four template-level
	 * sections unchanged (bannedObjects, bannedCategories, commonObjects, requiredObjects).
	 * Pass: the merged config still bans creature banks (type-level ban kept as true), keeps the
	 * CREATURE_BANK category, has the scholar at value 900 and requires 2 refugee camps.
	 * Fail: any section is dropped or altered by merging with an empty zone.
	 */

	ObjectConfig base;
	base.setObjectBanned(creatureBank(-1), true);
	base.addBannedCategory(ObjectConfig::EObjectCategory::CREATURE_BANK);
	base.addCustomObject(makeCustomObject(scholar(), 900), *LIBRARY->objtypeh);
	base.addRequiredObject(refugeeCamp(), 2);

	ObjectConfig zone;
	auto merged = ObjectConfig::merge(base, zone);

	EXPECT_TRUE(merged.isObjectBanned(creatureBank(0)));
	ASSERT_TRUE(merged.getObjectBans().count(creatureBank(-1)));
	EXPECT_TRUE(merged.getObjectBans().at(creatureBank(-1)));
	EXPECT_THAT(merged.getBannedObjectCategories(), Contains(ObjectConfig::EObjectCategory::CREATURE_BANK));
	ASSERT_NE(findConfigured(merged, scholar()), nullptr);
	EXPECT_EQ(findConfigured(merged, scholar())->value, 900u);
	ASSERT_TRUE(merged.getRequiredObjects().count(refugeeCamp()));
	EXPECT_EQ(merged.getRequiredObjects().at(refugeeCamp()).first, 2);
}

TEST_F(ObjectConfigTest, ZoneFalseLiftsExactAndTypeLevelBan)
{
	/*
	 * Asserts: a zone ban entry set to false overrides the template's true entry for the same key,
	 * both for an exact subtype (creatureBank:0) and for a whole type (cartographer:-1).
	 * Pass: none of creatureBank:0, cartographer:0 or cartographer:-1 is banned after the merge.
	 * Fail: the template ban survives, i.e. a zone cannot lift a template-level ban.
	 */

	ObjectConfig base;
	base.setObjectBanned(creatureBank(0), true);
	base.setObjectBanned(cartographer(-1), true);

	ObjectConfig zone;
	zone.setObjectBanned(creatureBank(0), false);
	zone.setObjectBanned(cartographer(-1), false);

	auto merged = ObjectConfig::merge(base, zone);

	EXPECT_FALSE(merged.isObjectBanned(creatureBank(0)));
	EXPECT_FALSE(merged.isObjectBanned(cartographer(0)));
	EXPECT_FALSE(merged.isObjectBanned(cartographer(-1)));
}

TEST_F(ObjectConfigTest, ZoneFalseExemptsObjectFromCategoryAndAllBan)
{
	/*
	 * Asserts: a per-object false ban in the zone exempts that object from a category ban, both for
	 * a specific category (CREATURE_BANK) and for the ALL category inherited from the template.
	 * Pass: each object is banned by the category alone (sanity check), and is not banned once the
	 * zone marks it false.
	 * Fail: the sanity check fails (category bans not applied), or the category still bans the
	 * object despite the explicit false entry.
	 */

	ObjectConfig categoryBase;
	categoryBase.addBannedCategory(ObjectConfig::EObjectCategory::CREATURE_BANK);
	EXPECT_TRUE(categoryBase.isObjectBanned(creatureBank(0)));

	ObjectConfig categoryZone;
	categoryZone.setObjectBanned(creatureBank(0), false);
	auto categoryMerged = ObjectConfig::merge(categoryBase, categoryZone);
	EXPECT_FALSE(categoryMerged.isObjectBanned(creatureBank(0)));

	ObjectConfig allBase;
	allBase.addBannedCategory(ObjectConfig::EObjectCategory::ALL);
	EXPECT_TRUE(allBase.isObjectBanned(scholar()));

	ObjectConfig allZone;
	allZone.setObjectBanned(scholar(), false);
	auto allMerged = ObjectConfig::merge(allBase, allZone);
	EXPECT_FALSE(allMerged.isObjectBanned(scholar()));
}

TEST_F(ObjectConfigTest, ZoneSubtypeBanWinsOverTemplateTypeAllow)
{
	/*
	 * Asserts: a zone's subtype-level ban (cartographer:0 = true) takes precedence over a
	 * template's type-level allow (cartographer:-1 = false), and affects only that subtype.
	 * Pass: cartographer:0 is banned and cartographer:1 is not.
	 * Fail: the type-level false hides the subtype ban, or the subtype ban spreads to other subtypes.
	 */

	ObjectConfig base;
	base.setObjectBanned(cartographer(-1), false);

	ObjectConfig zone;
	zone.setObjectBanned(cartographer(0), true);

	auto merged = ObjectConfig::merge(base, zone);

	EXPECT_TRUE(merged.isObjectBanned(cartographer(0)));
	EXPECT_FALSE(merged.isObjectBanned(cartographer(1)));
}

TEST_F(ObjectConfigTest, CategoriesAreCombined)
{
	/*
	 * Asserts: banned categories are combined (set union) rather than replaced by the zone's list.
	 * Pass: the merged config bans exactly CREATURE_BANK (template) and DWELLING (zone).
	 * Fail: either category is missing, or anything else appears in the merged set.
	 */

	ObjectConfig base;
	base.addBannedCategory(ObjectConfig::EObjectCategory::CREATURE_BANK);

	ObjectConfig zone;
	zone.addBannedCategory(ObjectConfig::EObjectCategory::DWELLING);

	auto merged = ObjectConfig::merge(base, zone);

	EXPECT_THAT(merged.getBannedObjectCategories(), UnorderedElementsAre(
		ObjectConfig::EObjectCategory::CREATURE_BANK,
		ObjectConfig::EObjectCategory::DWELLING));
}

TEST_F(ObjectConfigTest, ZoneCommonObjectReplacesSameIdAndKeepsOthers)
{
	/*
	 * Asserts: commonObjects merge per object id: a zone entry replaces the template entry with the
	 * same id, and template entries the zone does not mention are kept.
	 * Pass: scholar has the zone value 1200, cartographer:1 has the zone value 15000, cartographer:0
	 * keeps the template value 1000, and there are exactly 3 entries (no duplicates).
	 * Fail: the template value wins for an overridden id, an untouched template entry is lost, or
	 * the same id appears twice.
	 */

	ObjectConfig base;
	base.addCustomObject(makeCustomObject(scholar(), 900), *LIBRARY->objtypeh);
	base.addCustomObject(makeCustomObject(cartographer(0), 1000), *LIBRARY->objtypeh);
	base.addCustomObject(makeCustomObject(cartographer(1), 7000), *LIBRARY->objtypeh);

	ObjectConfig zone;
	zone.addCustomObject(makeCustomObject(scholar(), 1200), *LIBRARY->objtypeh);
	zone.addCustomObject(makeCustomObject(cartographer(1), 15000), *LIBRARY->objtypeh);

	auto merged = ObjectConfig::merge(base, zone);

	ASSERT_NE(findConfigured(merged, scholar()), nullptr);
	EXPECT_EQ(findConfigured(merged, scholar())->value, 1200u);
	ASSERT_NE(findConfigured(merged, cartographer(0)), nullptr);
	EXPECT_EQ(findConfigured(merged, cartographer(0))->value, 1000u);
	ASSERT_NE(findConfigured(merged, cartographer(1)), nullptr);
	EXPECT_EQ(findConfigured(merged, cartographer(1))->value, 15000u);
	EXPECT_EQ(merged.getConfiguredObjects().size(), 3u);
}

TEST_F(ObjectConfigTest, ZoneTrueBanDropsInheritedCommonObject)
{
	/*
	 * Asserts: when the zone bans an object (true), the matching commonObjects entry inherited from
	 * the template is removed, while other inherited entries stay.
	 * Pass: scholar is absent from the configured objects and cartographer:0 is still present.
	 * Fail: the banned scholar is still configured, or the unrelated cartographer entry is dropped too.
	 */

	ObjectConfig base;
	base.addCustomObject(makeCustomObject(scholar(), 900), *LIBRARY->objtypeh);
	base.addCustomObject(makeCustomObject(cartographer(0), 1000), *LIBRARY->objtypeh);

	ObjectConfig zone;
	zone.setObjectBanned(scholar(), true);

	auto merged = ObjectConfig::merge(base, zone);

	EXPECT_EQ(findConfigured(merged, scholar()), nullptr);
	ASSERT_NE(findConfigured(merged, cartographer(0)), nullptr);
}

TEST_F(ObjectConfigTest, RequiredObjectReplacedAndCountZeroTakesEffect)
{
	/*
	 * Asserts: requiredObjects merge per object id with the zone's count replacing the template's,
	 * and a zone count of 0 is a real override (it removes the requirement), not "unset".
	 * Pass: refugee camp is present with count 0 (was 5) and scholar is present with count 3 (was 1).
	 * Fail: the template count survives, or the count-0 entry is dropped so the template's 5 returns.
	 */

	ObjectConfig base;
	base.addRequiredObject(refugeeCamp(), 5);
	base.addRequiredObject(scholar(), 1);

	ObjectConfig zone;
	zone.addRequiredObject(refugeeCamp(), 0);
	zone.addRequiredObject(scholar(), 3);

	auto merged = ObjectConfig::merge(base, zone);

	ASSERT_TRUE(merged.getRequiredObjects().count(refugeeCamp()));
	EXPECT_EQ(merged.getRequiredObjects().at(refugeeCamp()).first, 0);
	ASSERT_TRUE(merged.getRequiredObjects().count(scholar()));
	EXPECT_EQ(merged.getRequiredObjects().at(scholar()).first, 3);
}

TEST_F(ObjectConfigTest, PandoraBoxesConcatenateBaseFirst)
{
	/*
	 * Asserts: pandoraBoxes are concatenated by merge, never replaced: template (base) entries
	 * first, then zone (override) entries, even when two entries are identical.
	 * Pass: the merged list is base box 1, base box 2, then the zone box, in that order.
	 * Fail: the zone list replaces the template list, entries are deduplicated, or the order differs.
	 */

	const auto experienceBox = pandoraBox(R"({ "experience" : 5000 })");
	const auto goldBox = pandoraBox(R"({ "resources" : { "gold" : 10000 } })");

	ObjectConfig base;
	base.addPandoraBox(experienceBox);
	base.addPandoraBox(goldBox);

	ObjectConfig zone;
	zone.addPandoraBox(experienceBox);

	auto merged = ObjectConfig::merge(base, zone);

	EXPECT_THAT(merged.getPandoraBoxes(), ElementsAre(experienceBox, goldBox, experienceBox));
}

TEST_F(ObjectConfigTest, PandoraBoxesSurviveZoneBans)
{
	/*
	 * Asserts: no kind of zone ban removes inherited pandoraBoxes: the pandorasBox category, the
	 * "all" category, or an object ban on the Pandora box type.
	 * Pass: after each merge the template box is still the only entry.
	 * Fail: a ban drops the inherited box, as bans do for commonObjects.
	 */

	const auto experienceBox = pandoraBox(R"({ "experience" : 5000 })");

	ObjectConfig base;
	base.addPandoraBox(experienceBox);

	ObjectConfig categoryZone;
	categoryZone.addBannedCategory(ObjectConfig::EObjectCategory::PANDORAS_BOX);
	EXPECT_THAT(ObjectConfig::merge(base, categoryZone).getPandoraBoxes(), ElementsAre(experienceBox));

	ObjectConfig allZone;
	allZone.addBannedCategory(ObjectConfig::EObjectCategory::ALL);
	EXPECT_THAT(ObjectConfig::merge(base, allZone).getPandoraBoxes(), ElementsAre(experienceBox));

	ObjectConfig objectZone;
	objectZone.setObjectBanned(CompoundMapObjectID(Obj::PANDORAS_BOX, -1), true);
	EXPECT_THAT(ObjectConfig::merge(base, objectZone).getPandoraBoxes(), ElementsAre(experienceBox));
}

TEST_F(ObjectConfigTest, PandoraBoxesRoundTripUnchanged)
{
	/*
	 * Asserts: pandoraBoxes entries are stored as written (no parsing at template load) and saved
	 * back unchanged, including the rmg block and the full "rewardable" form; an empty list is not
	 * written at all.
	 * Pass: loading two entries gives those two nodes, saving writes the same array, and saving a
	 * config without boxes writes no "pandoraBoxes" key.
	 * Fail: an entry is altered or dropped on load or save, or an empty array is written.
	 */

	const auto input = pandoraBox(R"({
		"pandoraBoxes" : [
			{ "spells" : [ "townPortal", "fly" ], "rmg" : { "value" : 15000, "rarity" : 2, "zoneFactions" : [ "castle", "neutral" ] } },
			{ "rewardable" : { "info" : [ { "reward" : { "heroExperience" : 1000 } } ] }, "rmg" : { "value" : 1200, "rarity" : 5 } }
		]
	})");

	ObjectConfig loaded;
	{
		InstantIdentifierResolver resolver(*LIBRARY->identifiers());
		JsonDeserializer handler(nullptr, resolver, input);
		loaded.serializeJson(handler, *LIBRARY->objtypeh);
	}
	EXPECT_EQ(loaded.getPandoraBoxes(), input["pandoraBoxes"].Vector());

	JsonNode saved;
	{
		JsonSerializer handler(nullptr, saved);
		loaded.serializeJson(handler, *LIBRARY->objtypeh);
	}
	EXPECT_EQ(saved["pandoraBoxes"], input["pandoraBoxes"]);

	JsonNode savedEmpty;
	{
		JsonSerializer handler(nullptr, savedEmpty);
		ObjectConfig().serializeJson(handler, *LIBRARY->objtypeh);
	}
	EXPECT_FALSE(savedEmpty.Struct().count("pandoraBoxes"));
}

TEST_F(ObjectConfigTest, SeerHutsConcatenateBaseFirst)
{
	/*
	 * Asserts: seerHuts are concatenated by merge, never replaced: template (base) entries
	 * first, then zone (override) entries, even when two entries are identical.
	 * Pass: the merged list is base hut 1, base hut 2, then the zone hut, in that order.
	 * Fail: the zone list replaces the template list, entries are deduplicated, or the order differs.
	 */

	const auto experienceHut = pandoraBox(R"({ "experience" : 7000 })");
	const auto goldHut = pandoraBox(R"({ "resources" : { "gold" : 10000 } })");

	ObjectConfig base;
	base.addSeerHut(experienceHut);
	base.addSeerHut(goldHut);

	ObjectConfig zone;
	zone.addSeerHut(experienceHut);

	auto merged = ObjectConfig::merge(base, zone);

	EXPECT_THAT(merged.getSeerHuts(), ElementsAre(experienceHut, goldHut, experienceHut));
}

TEST_F(ObjectConfigTest, SeerHutsSurviveZoneBans)
{
	/*
	 * Asserts: no kind of zone ban removes inherited seerHuts: the seerHut category, the
	 * "all" category, or an object ban on the seer hut type.
	 * Pass: after each merge the template hut is still the only entry.
	 * Fail: a ban drops the inherited hut, as bans do for commonObjects.
	 */

	const auto experienceHut = pandoraBox(R"({ "experience" : 7000 })");

	ObjectConfig base;
	base.addSeerHut(experienceHut);

	ObjectConfig categoryZone;
	categoryZone.addBannedCategory(ObjectConfig::EObjectCategory::SEER_HUT);
	EXPECT_THAT(ObjectConfig::merge(base, categoryZone).getSeerHuts(), ElementsAre(experienceHut));

	ObjectConfig allZone;
	allZone.addBannedCategory(ObjectConfig::EObjectCategory::ALL);
	EXPECT_THAT(ObjectConfig::merge(base, allZone).getSeerHuts(), ElementsAre(experienceHut));

	ObjectConfig objectZone;
	objectZone.setObjectBanned(CompoundMapObjectID(Obj::SEER_HUT, -1), true);
	EXPECT_THAT(ObjectConfig::merge(base, objectZone).getSeerHuts(), ElementsAre(experienceHut));
}

TEST_F(ObjectConfigTest, SeerHutsRoundTripUnchanged)
{
	/*
	 * Asserts: seerHuts entries are stored as written (no parsing at template load) and saved
	 * back unchanged, including the rmg block and the full "rewardable" form; an empty list is not
	 * written at all.
	 * Pass: loading two entries gives those two nodes, saving writes the same array, and saving a
	 * config without huts writes no "seerHuts" key.
	 * Fail: an entry is altered or dropped on load or save, or an empty array is written.
	 */

	const auto input = pandoraBox(R"({
		"seerHuts" : [
			{ "spells" : [ "townPortal", "fly" ], "rmg" : { "value" : 15000, "rarity" : 2, "zoneFactions" : [ "castle", "neutral" ] } },
			{ "rewardable" : { "info" : [ { "reward" : { "heroExperience" : 1000 } } ] }, "rmg" : { "value" : 1200, "rarity" : 5 } }
		]
	})");

	ObjectConfig loaded;
	{
		InstantIdentifierResolver resolver(*LIBRARY->identifiers());
		JsonDeserializer handler(nullptr, resolver, input);
		loaded.serializeJson(handler, *LIBRARY->objtypeh);
	}
	EXPECT_EQ(loaded.getSeerHuts(), input["seerHuts"].Vector());

	JsonNode saved;
	{
		JsonSerializer handler(nullptr, saved);
		loaded.serializeJson(handler, *LIBRARY->objtypeh);
	}
	EXPECT_EQ(saved["seerHuts"], input["seerHuts"]);

	JsonNode savedEmpty;
	{
		JsonSerializer handler(nullptr, savedEmpty);
		ObjectConfig().serializeJson(handler, *LIBRARY->objtypeh);
	}
	EXPECT_FALSE(savedEmpty.Struct().count("seerHuts"));
}

TEST_F(ObjectConfigTest, SpellScrollsLoadAllFieldsAndSpellOnly)
{
	/*
	 * Asserts: spellScrolls load rmg.value, rmg.rarity and rmg.zoneLimit when set, and leave value
	 * and rarity unset with zoneLimit 0 when only spell is given.
	 * Pass: townPortal has value 6000, rarity 9999, zoneLimit 1; magicArrow has no value or rarity
	 * and zoneLimit 0.
	 * Fail: a field is dropped, a default is filled in at load, or the spell-only entry is skipped.
	 */

	auto loaded = loadConfig(R"({
		"spellScrolls" : [
			{ "spell" : "townPortal", "rmg" : { "value" : 6000, "rarity" : 9999, "zoneLimit" : 1 } },
			{ "spell" : "magicArrow" }
		]
	})");

	const auto townPortal = findScroll(loaded, spellId("townPortal"));
	ASSERT_NE(townPortal, nullptr);
	ASSERT_TRUE(townPortal->value.has_value());
	EXPECT_EQ(*townPortal->value, 6000u);
	ASSERT_TRUE(townPortal->rarity.has_value());
	EXPECT_EQ(*townPortal->rarity, 9999);
	EXPECT_EQ(townPortal->zoneLimit, 1u);

	const auto magicArrow = findScroll(loaded, spellId("magicArrow"));
	ASSERT_NE(magicArrow, nullptr);
	EXPECT_FALSE(magicArrow->value.has_value());
	EXPECT_FALSE(magicArrow->rarity.has_value());
	EXPECT_EQ(magicArrow->zoneLimit, 0u);
}

TEST_F(ObjectConfigTest, SpellScrollsDropEntryWithoutSpell)
{
	/*
	 * Asserts: a spellScrolls entry without a spell string is dropped, while a valid neighbour is kept.
	 * Pass: only the fly entry is loaded.
	 * Fail: the incomplete entry is stored, or the valid entry is dropped with it.
	 */

	auto loaded = loadConfig(R"({
		"spellScrolls" : [
			{ "rmg" : { "value" : 6000 } },
			{ "spell" : "fly" }
		]
	})");

	EXPECT_EQ(loaded.getSpellScrolls().size(), 1u);
	ASSERT_NE(findScroll(loaded, spellId("fly")), nullptr);
}

TEST_F(ObjectConfigTest, RequiredScrollsStayOutOfRequiredObjects)
{
	/*
	 * Asserts: requiredObjects.spellScroll number and { count, guard } forms go to getRequiredScrolls,
	 * while a normal required object stays in getRequiredObjects; clearRequiredObjects keeps the scrolls.
	 * Pass: dimensionDoor count 2 with no guard, townPortal count 1 guard 20000, refugeeCamp count 5
	 * in required objects, and after clearRequiredObjects the scrolls remain and refugeeCamp is gone.
	 * Fail: a scroll lands in getRequiredObjects, a field is dropped, or clearRequiredObjects clears scrolls.
	 */

	auto loaded = loadConfig(R"({
		"requiredObjects" : {
			"refugeeCamp" : 5,
			"spellScroll" : {
				"dimensionDoor" : 2,
				"townPortal" : { "count" : 1, "guard" : 20000 }
			}
		}
	})");

	const CompoundMapObjectID refugeeCampType(Obj::REFUGEE_CAMP, -1);
	ASSERT_TRUE(loaded.getRequiredObjects().count(refugeeCampType));
	EXPECT_EQ(loaded.getRequiredObjects().at(refugeeCampType).first, 5);
	EXPECT_EQ(loaded.getRequiredObjects().size(), 1u);

	const auto dimensionDoor = spellId("dimensionDoor");
	const auto townPortal = spellId("townPortal");
	ASSERT_TRUE(loaded.getRequiredScrolls().count(dimensionDoor));
	EXPECT_EQ(loaded.getRequiredScrolls().at(dimensionDoor).first, 2);
	EXPECT_FALSE(loaded.getRequiredScrolls().at(dimensionDoor).second.has_value());
	ASSERT_TRUE(loaded.getRequiredScrolls().count(townPortal));
	EXPECT_EQ(loaded.getRequiredScrolls().at(townPortal).first, 1);
	ASSERT_TRUE(loaded.getRequiredScrolls().at(townPortal).second.has_value());
	EXPECT_EQ(*loaded.getRequiredScrolls().at(townPortal).second, 20000u);

	loaded.clearRequiredObjects();
	EXPECT_TRUE(loaded.getRequiredObjects().empty());
	ASSERT_TRUE(loaded.getRequiredScrolls().count(dimensionDoor));
	EXPECT_EQ(loaded.getRequiredScrolls().at(dimensionDoor).first, 2);
	ASSERT_TRUE(loaded.getRequiredScrolls().count(townPortal));
}

TEST_F(ObjectConfigTest, SpellScrollsAndRequiredScrollsRoundTrip)
{
	/*
	 * Asserts: save then load keeps every spellScrolls and required-scroll field, and empty lists
	 * are not written.
	 * Pass: townPortal keeps value, rarity and zoneLimit; fly keeps only spell; dimensionDoor keeps
	 * count; townPortal required keeps count and guard; an empty config writes neither key.
	 * Fail: a field is dropped or filled in, or an empty array/object is written.
	 */

	auto loaded = loadConfig(R"({
		"spellScrolls" : [
			{ "spell" : "townPortal", "rmg" : { "value" : 6000, "rarity" : 9999, "zoneLimit" : 1 } },
			{ "spell" : "fly" }
		],
		"requiredObjects" : {
			"spellScroll" : {
				"dimensionDoor" : 2,
				"townPortal" : { "count" : 1, "guard" : 20000 }
			}
		}
	})");

	JsonNode saved = saveConfig(loaded);
	saved.setModScope(ModScope::scopeBuiltin());
	ObjectConfig reloaded;
	{
		InstantIdentifierResolver resolver(*LIBRARY->identifiers());
		JsonDeserializer handler(nullptr, resolver, saved);
		reloaded.serializeJson(handler, *LIBRARY->objtypeh);
	}

	ASSERT_EQ(reloaded.getSpellScrolls().size(), 2u);
	const auto townPortalScroll = findScroll(reloaded, spellId("townPortal"));
	ASSERT_NE(townPortalScroll, nullptr);
	ASSERT_TRUE(townPortalScroll->value.has_value());
	EXPECT_EQ(*townPortalScroll->value, 6000u);
	ASSERT_TRUE(townPortalScroll->rarity.has_value());
	EXPECT_EQ(*townPortalScroll->rarity, 9999);
	EXPECT_EQ(townPortalScroll->zoneLimit, 1u);
	const auto flyScroll = findScroll(reloaded, spellId("fly"));
	ASSERT_NE(flyScroll, nullptr);
	EXPECT_FALSE(flyScroll->value.has_value());
	EXPECT_FALSE(flyScroll->rarity.has_value());
	EXPECT_EQ(flyScroll->zoneLimit, 0u);

	const auto dimensionDoor = spellId("dimensionDoor");
	const auto townPortal = spellId("townPortal");
	ASSERT_TRUE(reloaded.getRequiredScrolls().count(dimensionDoor));
	EXPECT_EQ(reloaded.getRequiredScrolls().at(dimensionDoor).first, 2);
	EXPECT_FALSE(reloaded.getRequiredScrolls().at(dimensionDoor).second.has_value());
	ASSERT_TRUE(reloaded.getRequiredScrolls().count(townPortal));
	EXPECT_EQ(reloaded.getRequiredScrolls().at(townPortal).first, 1);
	ASSERT_TRUE(reloaded.getRequiredScrolls().at(townPortal).second.has_value());
	EXPECT_EQ(*reloaded.getRequiredScrolls().at(townPortal).second, 20000u);

	JsonNode savedEmpty;
	{
		JsonSerializer handler(nullptr, savedEmpty);
		ObjectConfig().serializeJson(handler, *LIBRARY->objtypeh);
	}
	EXPECT_FALSE(savedEmpty.Struct().count("spellScrolls"));
	EXPECT_FALSE(savedEmpty.Struct().count("requiredObjects"));
}

TEST_F(ObjectConfigTest, SpellScrollsMergeReplacesSameSpell)
{
	/*
	 * Asserts: a zone spellScrolls entry for townPortal replaces the template one; a template fly
	 * entry is kept and comes before the zone entries.
	 * Pass: merged list is fly (template rarity 30) then townPortal (zone rarity 9999).
	 * Fail: the template townPortal survives, fly is lost, or fly comes after the zone entry.
	 */

	ObjectConfig::SpellScrollInfo templateTownPortal;
	templateTownPortal.spell = spellId("townPortal");
	templateTownPortal.rarity = 10;
	ObjectConfig::SpellScrollInfo templateFly;
	templateFly.spell = spellId("fly");
	templateFly.rarity = 30;
	ObjectConfig::SpellScrollInfo zoneTownPortal;
	zoneTownPortal.spell = spellId("townPortal");
	zoneTownPortal.rarity = 9999;

	ObjectConfig base;
	base.addSpellScroll(templateTownPortal);
	base.addSpellScroll(templateFly);

	ObjectConfig zone;
	zone.addSpellScroll(zoneTownPortal);

	auto merged = ObjectConfig::merge(base, zone);
	ASSERT_EQ(merged.getSpellScrolls().size(), 2u);
	EXPECT_EQ(merged.getSpellScrolls()[0].spell, spellId("fly"));
	ASSERT_TRUE(merged.getSpellScrolls()[0].rarity.has_value());
	EXPECT_EQ(*merged.getSpellScrolls()[0].rarity, 30);
	EXPECT_EQ(merged.getSpellScrolls()[1].spell, spellId("townPortal"));
	ASSERT_TRUE(merged.getSpellScrolls()[1].rarity.has_value());
	EXPECT_EQ(*merged.getSpellScrolls()[1].rarity, 9999);
}

TEST_F(ObjectConfigTest, SpellScrollsSurviveZoneBans)
{
	/*
	 * Asserts: a zone spellScroll category ban, a type-level spellScroll object ban, and an ALL
	 * category ban keep inherited spellScrolls and required scrolls.
	 * Pass: each merge still has the template townPortal pool entry and dimensionDoor required scroll.
	 * Fail: a ban drops either, as bans do for commonObjects.
	 */

	ObjectConfig::SpellScrollInfo townPortal;
	townPortal.spell = spellId("townPortal");
	townPortal.rarity = 9999;

	ObjectConfig base;
	base.addSpellScroll(townPortal);
	base.addRequiredScroll(spellId("dimensionDoor"), 2);

	ObjectConfig categoryZone;
	categoryZone.addBannedCategory(ObjectConfig::EObjectCategory::SPELL_SCROLL);
	auto categoryMerged = ObjectConfig::merge(base, categoryZone);
	ASSERT_NE(findScroll(categoryMerged, spellId("townPortal")), nullptr);
	ASSERT_TRUE(categoryMerged.getRequiredScrolls().count(spellId("dimensionDoor")));

	ObjectConfig objectZone;
	objectZone.setObjectBanned(CompoundMapObjectID(Obj::SPELL_SCROLL, -1), true);
	auto objectMerged = ObjectConfig::merge(base, objectZone);
	ASSERT_NE(findScroll(objectMerged, spellId("townPortal")), nullptr);
	ASSERT_TRUE(objectMerged.getRequiredScrolls().count(spellId("dimensionDoor")));

	ObjectConfig allZone;
	allZone.addBannedCategory(ObjectConfig::EObjectCategory::ALL);
	auto allMerged = ObjectConfig::merge(base, allZone);
	ASSERT_NE(findScroll(allMerged, spellId("townPortal")), nullptr);
	ASSERT_TRUE(allMerged.getRequiredScrolls().count(spellId("dimensionDoor")));
}

TEST_F(ObjectConfigTest, RequiredScrollReplacedAndCountZeroTakesEffect)
{
	/*
	 * Asserts: required scrolls merge per spell with the zone's count replacing the template's, and
	 * a zone count of 0 is a real override, not "unset".
	 * Pass: townPortal is present with count 0 (was 2) and dimensionDoor is present with count 3 (was 1).
	 * Fail: the template count survives, or the count-0 entry is dropped so the template's 2 returns.
	 */

	const auto townPortal = spellId("townPortal");
	const auto dimensionDoor = spellId("dimensionDoor");

	ObjectConfig base;
	base.addRequiredScroll(townPortal, 2);
	base.addRequiredScroll(dimensionDoor, 1);

	ObjectConfig zone;
	zone.addRequiredScroll(townPortal, 0);
	zone.addRequiredScroll(dimensionDoor, 3);

	auto merged = ObjectConfig::merge(base, zone);
	ASSERT_TRUE(merged.getRequiredScrolls().count(townPortal));
	EXPECT_EQ(merged.getRequiredScrolls().at(townPortal).first, 0);
	ASSERT_TRUE(merged.getRequiredScrolls().count(dimensionDoor));
	EXPECT_EQ(merged.getRequiredScrolls().at(dimensionDoor).first, 3);
}

TEST_F(ObjectConfigTest, RequiredPandoraBoxesStayOutOfRequiredObjects)
{
	/*
	 * Asserts: a requiredObjects value with "config" is a Pandora box stored under its free name in
	 * getRequiredPandoraBoxes, with count, optional guard and config as written, while a normal
	 * required object stays in getRequiredObjects; clearRequiredObjects keeps the boxes.
	 * Pass: townPortalBox count 1 guard 20000 and goldBox count 2 without guard, each with its input
	 * config; refugeeCamp is the only required object; after clearRequiredObjects both boxes remain.
	 * Fail: a box is dropped, lands in getRequiredObjects, loses a field, or is cleared with the objects.
	 */

	const std::string text = R"({
		"requiredObjects" : {
			"refugeeCamp" : 5,
			"townPortalBox" : { "count" : 1, "guard" : 20000, "config" : { "spells" : [ "townPortal" ], "rmg" : { "value" : 10000, "rarity" : 1 } } },
			"goldBox" : { "count" : 2, "config" : { "resources" : { "gold" : 10000 } } }
		}
	})";
	const auto input = pandoraBox(text);
	auto loaded = loadConfig(text);

	const CompoundMapObjectID refugeeCampType(Obj::REFUGEE_CAMP, -1);
	EXPECT_EQ(loaded.getRequiredObjects().size(), 1u);
	ASSERT_TRUE(loaded.getRequiredObjects().count(refugeeCampType));
	EXPECT_EQ(loaded.getRequiredObjects().at(refugeeCampType).first, 5);

	const auto & boxes = loaded.getRequiredPandoraBoxes();
	ASSERT_EQ(boxes.size(), 2u);
	ASSERT_TRUE(boxes.count("townPortalBox"));
	EXPECT_EQ(boxes.at("townPortalBox").count, 1);
	ASSERT_TRUE(boxes.at("townPortalBox").guard.has_value());
	EXPECT_EQ(*boxes.at("townPortalBox").guard, 20000u);
	EXPECT_EQ(boxes.at("townPortalBox").config, input["requiredObjects"]["townPortalBox"]["config"]);
	ASSERT_TRUE(boxes.count("goldBox"));
	EXPECT_EQ(boxes.at("goldBox").count, 2);
	EXPECT_FALSE(boxes.at("goldBox").guard.has_value());
	EXPECT_EQ(boxes.at("goldBox").config, input["requiredObjects"]["goldBox"]["config"]);

	loaded.clearRequiredObjects();
	EXPECT_TRUE(loaded.getRequiredObjects().empty());
	EXPECT_EQ(loaded.getRequiredPandoraBoxes().size(), 2u);
}

TEST_F(ObjectConfigTest, RequiredPandoraBoxWithoutCountIsDropped)
{
	/*
	 * Asserts: a requiredObjects box entry with "config" but no "count" is dropped, while a valid
	 * box next to it is kept; neither is resolved as an object.
	 * Pass: only goldBox is loaded, and getRequiredObjects stays empty.
	 * Fail: the entry without count is stored (e.g. with count 0), or the valid box is dropped with it.
	 */

	auto loaded = loadConfig(R"({
		"requiredObjects" : {
			"noCountBox" : { "guard" : 1000, "config" : { "experience" : 5000 } },
			"goldBox" : { "count" : 1, "config" : { "resources" : { "gold" : 10000 } } }
		}
	})");

	EXPECT_EQ(loaded.getRequiredPandoraBoxes().size(), 1u);
	EXPECT_TRUE(loaded.getRequiredPandoraBoxes().count("goldBox"));
	EXPECT_TRUE(loaded.getRequiredObjects().empty());
}

TEST_F(ObjectConfigTest, RequiredPandoraBoxesRoundTrip)
{
	/*
	 * Asserts: save then load keeps each required box's name, count, guard and config, also when
	 * boxes are the only requiredObjects entries; an empty config writes no requiredObjects.
	 * Pass: the reloaded boxes equal the loaded ones, and the empty config's saved JSON has no
	 * "requiredObjects" key.
	 * Fail: a box or one of its fields is lost or changed by saving, a guard appears that was not
	 * set, or an empty requiredObjects object is written.
	 */

	auto loaded = loadConfig(R"({
		"requiredObjects" : {
			"townPortalBox" : { "count" : 3, "guard" : 20000, "config" : { "spells" : [ "townPortal" ], "rmg" : { "value" : 10000, "rarity" : 1 } } },
			"nativeLvl7" : { "count" : 1, "config" : { "rmg" : { "nativeCreatures" : { "level" : 7, "kind" : "upgrade" } } } }
		}
	})");
	ASSERT_EQ(loaded.getRequiredPandoraBoxes().size(), 2u);

	JsonNode saved = saveConfig(loaded);
	saved.setModScope(ModScope::scopeBuiltin());
	ObjectConfig reloaded;
	{
		InstantIdentifierResolver resolver(*LIBRARY->identifiers());
		JsonDeserializer handler(nullptr, resolver, saved);
		reloaded.serializeJson(handler, *LIBRARY->objtypeh);
	}

	EXPECT_EQ(reloaded.getRequiredPandoraBoxes(), loaded.getRequiredPandoraBoxes());

	ObjectConfig empty;
	EXPECT_FALSE(saveConfig(empty).Struct().count("requiredObjects"));
}

TEST_F(ObjectConfigTest, RequiredPandoraBoxReplacedByNameAndCountZeroTakesEffect)
{
	/*
	 * Asserts: required boxes merge by name: a zone entry replaces the template entry with the same
	 * name (a count of 0 is a real override), and template entries with other names are kept.
	 * Pass: tpBox has the zone's count 3, goldBox has count 0 with the zone's empty config,
	 * expBox is kept from the template, and zoneBox is added from the zone.
	 * Fail: a template entry survives its zone replacement, the count-0 entry is dropped, or an
	 * unrelated template entry is lost.
	 */

	ObjectConfig::RequiredPandoraBox templateTownPortal;
	templateTownPortal.count = 1;
	templateTownPortal.config = pandoraBox(R"({ "spells" : [ "townPortal" ], "rmg" : { "value" : 10000, "rarity" : 1 } })");
	ObjectConfig::RequiredPandoraBox templateGold;
	templateGold.count = 1;
	templateGold.config = pandoraBox(R"({ "resources" : { "gold" : 3333 } })");
	ObjectConfig::RequiredPandoraBox templateExperience;
	templateExperience.count = 2;
	templateExperience.guard = 5000;
	templateExperience.config = pandoraBox(R"({ "experience" : 7777 })");

	ObjectConfig::RequiredPandoraBox zoneTownPortal = templateTownPortal;
	zoneTownPortal.count = 3;
	ObjectConfig::RequiredPandoraBox zoneGold;
	zoneGold.count = 0;
	zoneGold.config = pandoraBox("{}");
	ObjectConfig::RequiredPandoraBox zoneOwn;
	zoneOwn.count = 1;
	zoneOwn.config = pandoraBox(R"({ "experience" : 5000 })");

	ObjectConfig base;
	base.addRequiredPandoraBox("tpBox", templateTownPortal);
	base.addRequiredPandoraBox("goldBox", templateGold);
	base.addRequiredPandoraBox("expBox", templateExperience);

	ObjectConfig zone;
	zone.addRequiredPandoraBox("tpBox", zoneTownPortal);
	zone.addRequiredPandoraBox("goldBox", zoneGold);
	zone.addRequiredPandoraBox("zoneBox", zoneOwn);

	const auto merged = ObjectConfig::merge(base, zone);
	const auto & boxes = merged.getRequiredPandoraBoxes();
	ASSERT_EQ(boxes.size(), 4u);
	ASSERT_TRUE(boxes.count("tpBox"));
	EXPECT_EQ(boxes.at("tpBox"), zoneTownPortal);
	ASSERT_TRUE(boxes.count("goldBox"));
	EXPECT_EQ(boxes.at("goldBox"), zoneGold);
	ASSERT_TRUE(boxes.count("expBox"));
	EXPECT_EQ(boxes.at("expBox"), templateExperience);
	ASSERT_TRUE(boxes.count("zoneBox"));
	EXPECT_EQ(boxes.at("zoneBox"), zoneOwn);
}

TEST_F(ObjectConfigTest, DefaultScrollValueBySpellLevel)
{
	/*
	 * Asserts: getDefaultScrollValue indexes scrollValues by the spell's level (1-based), and returns
	 * 0 when that level has no entry.
	 * Pass: magicArrow (level 1) is 500 and townPortal (level 4) is 4000 for five values; townPortal
	 * is 0 when only three values are given.
	 * Fail: the index is 0-based, the wrong spell level is used, or a missing level throws.
	 */

	const std::vector fiveValues{500, 2000, 3000, 4000, 5000};
	EXPECT_EQ(ObjectConfig::getDefaultScrollValue(spellId("magicArrow"), fiveValues), 500u);
	EXPECT_EQ(ObjectConfig::getDefaultScrollValue(spellId("townPortal"), fiveValues), 4000u);

	const std::vector threeValues{500, 2000, 3000};
	EXPECT_EQ(ObjectConfig::getDefaultScrollValue(spellId("townPortal"), threeValues), 0u);
}

TEST_F(ObjectConfigTest, CommonObjectLoadsRarityOnlyAndSavesWithoutValue)
{
	/*
	 * Asserts: a commonObjects entry may set only rarity; value stays 0 (filled at generation) and
	 * maxPerZone is unlimited. Save writes only the fields that are set.
	 * Pass: scholar loads with value 0, probability 7 and unlimited maxPerZone; saved rmg has only
	 * rarity.
	 * Fail: the entry is rejected, a default value is filled at load, or save writes value or
	 * zoneLimit.
	 */

	auto loaded = loadConfig(R"({ "commonObjects" : [ { "type" : "scholar", "rmg" : { "rarity" : 7 } } ] })");
	const auto * object = findConfigured(loaded, scholar());
	ASSERT_NE(object, nullptr);
	EXPECT_EQ(object->value, 0u);
	EXPECT_EQ(object->probability, 7);
	EXPECT_EQ(object->maxPerZone, static_cast<ui32>(std::numeric_limits<int>::max()));

	JsonNode saved = saveConfig(loaded);
	ASSERT_FALSE(saved["commonObjects"].Vector().empty());
	const JsonNode & rmg = saved["commonObjects"][0]["rmg"];
	EXPECT_TRUE(rmg["value"].isNull());
	EXPECT_EQ(rmg["rarity"].Integer(), 7);
	EXPECT_TRUE(rmg["zoneLimit"].isNull());
}

TEST_F(ObjectConfigTest, CommonObjectLoadsWithoutRmg)
{
	/*
	 * Asserts: a commonObjects entry with only type loads; missing rmg means default value, rarity
	 * and unlimited zoneLimit.
	 * Pass: scholar is present with value 0, probability 0 and unlimited maxPerZone.
	 * Fail: the entry is rejected because rmg is missing.
	 */

	auto loaded = loadConfig(R"({ "commonObjects" : [ { "type" : "scholar" } ] })");
	const auto * object = findConfigured(loaded, scholar());
	ASSERT_NE(object, nullptr);
	EXPECT_EQ(object->value, 0u);
	EXPECT_EQ(object->probability, 0);
	EXPECT_EQ(object->maxPerZone, static_cast<ui32>(std::numeric_limits<int>::max()));
}

TEST_F(ObjectConfigTest, RandomDwellingLvlParsesIntoOwnList)
{
	/*
	 * Asserts: commonObjects randomDwellingLvl entries of any objectLvl<N> with a faction
	 * go to getRandomDwellings and stay out of getConfiguredObjects.
	 * Pass: objectLvl8 and objectLvl10 with faction neutral are stored with those levels
	 * and FactionID::NEUTRAL, and configured objects stay empty.
	 * Fail: the entries land in customObjects, or levels above 7 are dropped.
	 */

	auto loaded = loadConfig(R"({
		"commonObjects" : [
			{ "type" : "randomDwellingLvl", "subtype" : "objectLvl8", "faction" : "neutral", "rmg" : { "value" : 1000, "rarity" : 40 } },
			{ "type" : "randomDwellingLvl", "subtype" : "objectLvl10", "faction" : "neutral", "rmg" : { "zoneLimit" : 2 } }
		]
	})");

	EXPECT_THAT(loaded.getConfiguredObjects(), IsEmpty());
	ASSERT_EQ(loaded.getRandomDwellings().size(), 2u);
	const auto * level8 = findRandomDwelling(loaded, 8, FactionID::NEUTRAL);
	ASSERT_NE(level8, nullptr);
	ASSERT_TRUE(level8->value.has_value());
	EXPECT_EQ(*level8->value, 1000u);
	ASSERT_TRUE(level8->rarity.has_value());
	EXPECT_EQ(*level8->rarity, 40);
	EXPECT_EQ(level8->zoneLimit, 0u);
	const auto * level10 = findRandomDwelling(loaded, 10, FactionID::NEUTRAL);
	ASSERT_NE(level10, nullptr);
	EXPECT_FALSE(level10->value.has_value());
	EXPECT_FALSE(level10->rarity.has_value());
	EXPECT_EQ(level10->zoneLimit, 2u);
}

TEST_F(ObjectConfigTest, RandomDwellingLvlAcceptsAnyLevelAndDropsInvalidSubtypes)
{
	/*
	 * Asserts: objectLvl<N> is parsed from the subtype string for any N >= 1, and invalid
	 * subtypes are dropped.
	 * Pass: objectLvl9 and objectLvl11 are stored; objectLvl0, objectLvl and objectLvlX are not.
	 * Fail: a valid high level is dropped, or an invalid subtype is kept.
	 */

	auto loaded = loadConfig(R"({
		"commonObjects" : [
			{ "type" : "randomDwellingLvl", "subtype" : "objectLvl9" },
			{ "type" : "randomDwellingLvl", "subtype" : "objectLvl11" },
			{ "type" : "randomDwellingLvl", "subtype" : "objectLvl0" },
			{ "type" : "randomDwellingLvl", "subtype" : "objectLvl" },
			{ "type" : "randomDwellingLvl", "subtype" : "objectLvlX" }
		]
	})");

	EXPECT_THAT(loaded.getConfiguredObjects(), IsEmpty());
	ASSERT_EQ(loaded.getRandomDwellings().size(), 2u);
	EXPECT_NE(findRandomDwelling(loaded, 9, std::nullopt), nullptr);
	EXPECT_NE(findRandomDwelling(loaded, 11, std::nullopt), nullptr);
	EXPECT_EQ(findRandomDwelling(loaded, 0, std::nullopt), nullptr);
}

TEST_F(ObjectConfigTest, RequiredRandomDwellingLvlParsesIntoOwnList)
{
	/*
	 * Asserts: requiredObjects.randomDwellingLvl entries with count, guard and faction go to
	 * getRequiredRandomDwellings and stay out of getRequiredObjects.
	 * Pass: objectLvl8 faction tower has count 1 and guard 30000; required objects stay empty.
	 * Fail: the entry is stored as a CompoundMapObjectID, or faction/guard is dropped.
	 */

	auto loaded = loadConfig(R"({
		"requiredObjects" : {
			"randomDwellingLvl" : {
				"objectLvl8" : { "count" : 1, "guard" : 30000, "faction" : "tower" }
			}
		}
	})");

	EXPECT_THAT(loaded.getRequiredObjects(), IsEmpty());
	const auto * dwelling = findRequiredRandomDwelling(loaded, 8, FactionID::TOWER);
	ASSERT_NE(dwelling, nullptr);
	EXPECT_EQ(dwelling->count, 1);
	ASSERT_TRUE(dwelling->guard.has_value());
	EXPECT_EQ(*dwelling->guard, 30000u);
}

TEST_F(ObjectConfigTest, CloseObjectsRandomDwellingLvlRoundTrips)
{
	/*
	 * Asserts: closeObjects.randomDwellingLvl entries go to getCloseSet().randomDwellings, not to the
	 * required set, and survive save then load.
	 * Pass: close set holds objectLvl8 faction tower count 1 guard 30000 and objectLvl2 count 3;
	 * the required set stays empty; the reloaded close set equals the loaded one.
	 * Fail: the entry lands in the required set or as a CompoundMapObjectID, or a field is lost on save.
	 */

	auto loaded = loadConfig(R"({
		"closeObjects" : {
			"randomDwellingLvl" : {
				"objectLvl8" : { "count" : 1, "guard" : 30000, "faction" : "tower" },
				"objectLvl2" : 3
			}
		}
	})");

	EXPECT_TRUE(loaded.getRequiredSet().empty());
	const auto & close = loaded.getCloseSet();
	EXPECT_THAT(close.objects, IsEmpty());
	ASSERT_EQ(close.randomDwellings.size(), 2u);

	const auto level8 = close.randomDwellings.find({8, FactionID::TOWER});
	ASSERT_NE(level8, close.randomDwellings.end());
	EXPECT_EQ(level8->second.count, 1);
	ASSERT_TRUE(level8->second.guard.has_value());
	EXPECT_EQ(*level8->second.guard, 30000u);

	const auto level2 = close.randomDwellings.find({2, std::nullopt});
	ASSERT_NE(level2, close.randomDwellings.end());
	EXPECT_EQ(level2->second.count, 3);
	EXPECT_FALSE(level2->second.guard.has_value());

	JsonNode saved = saveConfig(loaded);
	saved.setModScope(ModScope::scopeBuiltin());
	ObjectConfig reloaded;
	{
		InstantIdentifierResolver resolver(*LIBRARY->identifiers());
		JsonDeserializer handler(nullptr, resolver, saved);
		reloaded.serializeJson(handler, *LIBRARY->objtypeh);
	}
	EXPECT_EQ(reloaded.getCloseSet(), close);
}

TEST_F(ObjectConfigTest, RandomDwellingsMergeByLevelAndFaction)
{
	/*
	 * Asserts: the merge key is (level, faction): a zone entry replaces the template entry
	 * with the same key, a different faction at the same level coexists, and a required
	 * count of 0 removes the entry.
	 * Pass: common objectLvl7 without faction is the zone rarity; objectLvl7 faction
	 * neutral from the template remains; required objectLvl6 is gone; objectLvl5 is the
	 * zone count 2.
	 * Fail: the template common entry survives, the extra faction is dropped, or count 0
	 * is kept as an entry.
	 */

	ObjectConfig::RandomDwellingInfo templateLevel7;
	templateLevel7.level = 7;
	templateLevel7.rarity = 40;
	ObjectConfig::RandomDwellingInfo templateNeutral7;
	templateNeutral7.level = 7;
	templateNeutral7.faction = FactionID::NEUTRAL;
	templateNeutral7.rarity = 10;
	ObjectConfig::RandomDwellingInfo zoneLevel7;
	zoneLevel7.level = 7;
	zoneLevel7.rarity = 1000;

	ObjectConfig::RequiredRandomDwelling templateLevel6;
	templateLevel6.level = 6;
	templateLevel6.count = 3;
	ObjectConfig::RequiredRandomDwelling templateLevel5;
	templateLevel5.level = 5;
	templateLevel5.count = 1;
	ObjectConfig::RequiredRandomDwelling zoneRemove6;
	zoneRemove6.level = 6;
	zoneRemove6.count = 0;
	ObjectConfig::RequiredRandomDwelling zoneLevel5;
	zoneLevel5.level = 5;
	zoneLevel5.count = 2;

	ObjectConfig base;
	base.addRandomDwelling(templateLevel7);
	base.addRandomDwelling(templateNeutral7);
	base.addRequiredRandomDwelling(templateLevel6);
	base.addRequiredRandomDwelling(templateLevel5);

	ObjectConfig zone;
	zone.addRandomDwelling(zoneLevel7);
	zone.addRequiredRandomDwelling(zoneRemove6);
	zone.addRequiredRandomDwelling(zoneLevel5);

	auto merged = ObjectConfig::merge(base, zone);
	ASSERT_EQ(merged.getRandomDwellings().size(), 2u);
	const auto * level7 = findRandomDwelling(merged, 7, std::nullopt);
	ASSERT_NE(level7, nullptr);
	ASSERT_TRUE(level7->rarity.has_value());
	EXPECT_EQ(*level7->rarity, 1000);
	const auto * neutral7 = findRandomDwelling(merged, 7, FactionID::NEUTRAL);
	ASSERT_NE(neutral7, nullptr);
	ASSERT_TRUE(neutral7->rarity.has_value());
	EXPECT_EQ(*neutral7->rarity, 10);

	EXPECT_EQ(findRequiredRandomDwelling(merged, 6, std::nullopt), nullptr);
	const auto * level5 = findRequiredRandomDwelling(merged, 5, std::nullopt);
	ASSERT_NE(level5, nullptr);
	EXPECT_EQ(level5->count, 2);
}

TEST_F(ObjectConfigTest, RandomDwellingsRoundTrip)
{
	/*
	 * Asserts: save then load keeps every randomDwellingLvl field, and empty lists are
	 * not written as requiredObjects when nothing else is required.
	 * Pass: common objectLvl8 faction neutral keeps value and rarity; required objectLvl10
	 * keeps count and guard; a config with only these entries reloads unchanged.
	 * Fail: a field is dropped or filled in, or the entries return as customObjects.
	 */

	auto loaded = loadConfig(R"({
		"commonObjects" : [
			{ "type" : "randomDwellingLvl", "subtype" : "objectLvl8", "faction" : "neutral", "rmg" : { "value" : 6000, "rarity" : 40 } }
		],
		"requiredObjects" : {
			"randomDwellingLvl" : {
				"objectLvl10" : { "count" : 2, "guard" : 20000 }
			}
		}
	})");

	JsonNode saved = saveConfig(loaded);
	saved.setModScope(ModScope::scopeBuiltin());
	ObjectConfig reloaded;
	{
		InstantIdentifierResolver resolver(*LIBRARY->identifiers());
		JsonDeserializer handler(nullptr, resolver, saved);
		reloaded.serializeJson(handler, *LIBRARY->objtypeh);
	}

	EXPECT_THAT(reloaded.getConfiguredObjects(), IsEmpty());
	EXPECT_THAT(reloaded.getRequiredObjects(), IsEmpty());
	const auto * common = findRandomDwelling(reloaded, 8, FactionID::NEUTRAL);
	ASSERT_NE(common, nullptr);
	ASSERT_TRUE(common->value.has_value());
	EXPECT_EQ(*common->value, 6000u);
	ASSERT_TRUE(common->rarity.has_value());
	EXPECT_EQ(*common->rarity, 40);
	const auto * required = findRequiredRandomDwelling(reloaded, 10, std::nullopt);
	ASSERT_NE(required, nullptr);
	EXPECT_EQ(required->count, 2);
	ASSERT_TRUE(required->guard.has_value());
	EXPECT_EQ(*required->guard, 20000u);
}

TEST_F(ObjectConfigTest, CloseObjectsLoadAllValueForms)
{
	/*
	 * Asserts: closeObjects accepts every requiredObjects value form: a count, a subtype map,
	 * { count, guard }, spellScroll keyed by spell, and a Pandora box with config.
	 * Pass: getCloseSet holds warMachineFactory count 1, unicornGlade count 1 guard 10000,
	 * refugeeCamp count 2 guard 5000, townPortal scroll count 1, and tpBox with its config;
	 * getRequiredSet stays empty.
	 * Fail: a form is dropped, lands in the required set, or loses count or guard.
	 */

	const std::string text = R"({
		"closeObjects" : {
			"warMachineFactory" : 1,
			"creatureGeneratorCommon" : { "unicornGlade" : { "count" : 1, "guard" : 10000 } },
			"refugeeCamp" : { "count" : 2, "guard" : 5000 },
			"spellScroll" : { "townPortal" : 1 },
			"tpBox" : { "count" : 1, "config" : { "spells" : [ "townPortal" ], "rmg" : { "value" : 10000, "rarity" : 1 } } }
		}
	})";
	const auto input = pandoraBox(text);
	auto loaded = loadConfig(text);

	EXPECT_TRUE(loaded.getRequiredSet().empty());

	const auto & close = loaded.getCloseSet();
	ASSERT_TRUE(close.objects.count(warMachineFactory()));
	EXPECT_EQ(close.objects.at(warMachineFactory()).first, 1);
	EXPECT_FALSE(close.objects.at(warMachineFactory()).second.has_value());

	ASSERT_TRUE(close.objects.count(unicornGlade()));
	EXPECT_EQ(close.objects.at(unicornGlade()).first, 1);
	ASSERT_TRUE(close.objects.at(unicornGlade()).second.has_value());
	EXPECT_EQ(*close.objects.at(unicornGlade()).second, 10000u);

	ASSERT_TRUE(close.objects.count(refugeeCampType()));
	EXPECT_EQ(close.objects.at(refugeeCampType()).first, 2);
	ASSERT_TRUE(close.objects.at(refugeeCampType()).second.has_value());
	EXPECT_EQ(*close.objects.at(refugeeCampType()).second, 5000u);

	const auto townPortal = spellId("townPortal");
	ASSERT_TRUE(close.scrolls.count(townPortal));
	EXPECT_EQ(close.scrolls.at(townPortal).first, 1);
	EXPECT_FALSE(close.scrolls.at(townPortal).second.has_value());

	ASSERT_TRUE(close.pandoraBoxes.count("tpBox"));
	EXPECT_EQ(close.pandoraBoxes.at("tpBox").count, 1);
	EXPECT_FALSE(close.pandoraBoxes.at("tpBox").guard.has_value());
	EXPECT_EQ(close.pandoraBoxes.at("tpBox").config, input["closeObjects"]["tpBox"]["config"]);
}

TEST_F(ObjectConfigTest, CloseObjectsIndependentOfRequiredObjects)
{
	/*
	 * Asserts: the same object id under requiredObjects and closeObjects keeps both counts, and
	 * clearRequiredObjects leaves getCloseSet unchanged.
	 * Pass: required refugeeCamp count 5, close refugeeCamp count 2; after clearRequiredObjects the
	 * required set has no objects and the close count is still 2.
	 * Fail: one count overwrites the other, or clearRequiredObjects clears close objects.
	 */

	auto loaded = loadConfig(R"({
		"requiredObjects" : { "refugeeCamp" : 5 },
		"closeObjects" : { "refugeeCamp" : 2 }
	})");

	ASSERT_TRUE(loaded.getRequiredSet().objects.count(refugeeCampType()));
	EXPECT_EQ(loaded.getRequiredSet().objects.at(refugeeCampType()).first, 5);
	ASSERT_TRUE(loaded.getCloseSet().objects.count(refugeeCampType()));
	EXPECT_EQ(loaded.getCloseSet().objects.at(refugeeCampType()).first, 2);

	loaded.clearRequiredObjects();
	EXPECT_TRUE(loaded.getRequiredSet().objects.empty());
	ASSERT_TRUE(loaded.getCloseSet().objects.count(refugeeCampType()));
	EXPECT_EQ(loaded.getCloseSet().objects.at(refugeeCampType()).first, 2);
}

TEST_F(ObjectConfigTest, CloseObjectsRoundTrip)
{
	/*
	 * Asserts: save then load keeps getCloseSet equal, and a config without close entries writes
	 * no closeObjects key.
	 * Pass: the reloaded close set equals the loaded one; an empty config's saved JSON has no
	 * "closeObjects" key.
	 * Fail: an entry or field is lost, or an empty closeObjects object is written.
	 */

	auto loaded = loadConfig(R"({
		"closeObjects" : {
			"creatureGeneratorCommon" : { "unicornGlade" : { "count" : 1, "guard" : 10000 } },
			"spellScroll" : { "townPortal" : 1 },
			"tpBox" : { "count" : 1, "config" : { "spells" : [ "townPortal" ], "rmg" : { "value" : 10000, "rarity" : 1 } } }
		}
	})");

	JsonNode saved = saveConfig(loaded);
	saved.setModScope(ModScope::scopeBuiltin());
	ObjectConfig reloaded;
	{
		InstantIdentifierResolver resolver(*LIBRARY->identifiers());
		JsonDeserializer handler(nullptr, resolver, saved);
		reloaded.serializeJson(handler, *LIBRARY->objtypeh);
	}

	EXPECT_EQ(reloaded.getCloseSet(), loaded.getCloseSet());
	EXPECT_TRUE(saveConfig(loaded).Struct().count("closeObjects"));

	ObjectConfig empty;
	EXPECT_FALSE(saveConfig(empty).Struct().count("closeObjects"));
}

TEST_F(ObjectConfigTest, CloseObjectsMergeReplacesSameKey)
{
	/*
	 * Asserts: a zone closeObjects entry replaces the template closeObjects entry with the same key
	 * in each of the three maps; count 0 stays 0; other template close keys are kept; a zone
	 * requiredObjects entry does not touch a template closeObjects entry with the same id.
	 * Pass: close refugeeCamp count 0, scholar 3, townPortal 0, dimensionDoor 1, goldBox count 0,
	 * expBox kept, zoneBox added; required refugeeCamp is 9 and close refugeeCamp stays 0.
	 * Fail: a template close entry survives its zone replacement, the count-0 entry is dropped, an
	 * unrelated close entry is lost, or the zone requiredObjects count overwrites closeObjects.
	 */

	auto base = loadConfig(R"({
		"closeObjects" : {
			"refugeeCamp" : 5,
			"scholar" : 1,
			"spellScroll" : { "townPortal" : 2, "dimensionDoor" : 1 },
			"goldBox" : { "count" : 1, "config" : { "resources" : { "gold" : 3333 } } },
			"expBox" : { "count" : 2, "guard" : 5000, "config" : { "experience" : 7777 } }
		}
	})");

	auto zone = loadConfig(R"({
		"requiredObjects" : { "refugeeCamp" : 9 },
		"closeObjects" : {
			"refugeeCamp" : 0,
			"scholar" : 3,
			"spellScroll" : { "townPortal" : 0 },
			"goldBox" : { "count" : 0, "config" : {} },
			"zoneBox" : { "count" : 1, "config" : { "experience" : 5000 } }
		}
	})");

	const auto merged = ObjectConfig::merge(base, zone);
	const auto & close = merged.getCloseSet();

	ASSERT_TRUE(close.objects.count(refugeeCampType()));
	EXPECT_EQ(close.objects.at(refugeeCampType()).first, 0);
	ASSERT_TRUE(close.objects.count(scholarType()));
	EXPECT_EQ(close.objects.at(scholarType()).first, 3);

	const auto townPortal = spellId("townPortal");
	const auto dimensionDoor = spellId("dimensionDoor");
	ASSERT_TRUE(close.scrolls.count(townPortal));
	EXPECT_EQ(close.scrolls.at(townPortal).first, 0);
	ASSERT_TRUE(close.scrolls.count(dimensionDoor));
	EXPECT_EQ(close.scrolls.at(dimensionDoor).first, 1);

	ASSERT_TRUE(close.pandoraBoxes.count("goldBox"));
	EXPECT_EQ(close.pandoraBoxes.at("goldBox").count, 0);
	ASSERT_TRUE(close.pandoraBoxes.count("expBox"));
	EXPECT_EQ(close.pandoraBoxes.at("expBox").count, 2);
	ASSERT_TRUE(close.pandoraBoxes.count("zoneBox"));
	EXPECT_EQ(close.pandoraBoxes.at("zoneBox").count, 1);

	ASSERT_TRUE(merged.getRequiredSet().objects.count(refugeeCampType()));
	EXPECT_EQ(merged.getRequiredSet().objects.at(refugeeCampType()).first, 9);
	EXPECT_EQ(close.objects.at(refugeeCampType()).first, 0);
}

TEST_F(ObjectConfigTest, RequiredSeerHutsLoadIntoSeerHutsMap)
{
	/*
	 * Asserts: requiredObjects.seerHut and closeObjects.seerHut named children with config load
	 * into the matching set's seerHuts with count, optional guard and config; legacy count forms
	 * still land in objects.
	 * Pass: bigExp and nearTown are in seerHuts; "seerHut": 2 stays in objects.
	 * Fail: a config child goes to objects, or a legacy form goes to seerHuts.
	 */

	const auto loaded = loadConfig(R"({
		"requiredObjects" : {
			"seerHut" : {
				"bigExp" : { "count" : 2, "config" : { "experience" : 5000 } },
				"angels" : { "count" : 1, "guard" : 0, "config" : { "creatures" : [ { "type" : "angel", "amount" : 2 } ], "rmg" : { "value" : 9000, "rarity" : 1 } } }
			}
		},
		"closeObjects" : {
			"seerHut" : {
				"nearTown" : { "count" : 1, "config" : { "resources" : { "gold" : 3000 } } }
			}
		}
	})");

	const auto & required = loaded.getRequiredSet().seerHuts;
	ASSERT_EQ(required.size(), 2u);
	ASSERT_TRUE(required.count("bigExp"));
	EXPECT_EQ(required.at("bigExp").count, 2);
	EXPECT_FALSE(required.at("bigExp").guard.has_value());
	EXPECT_EQ(required.at("bigExp").config["experience"].Integer(), 5000);
	ASSERT_TRUE(required.count("angels"));
	EXPECT_EQ(required.at("angels").count, 1);
	ASSERT_TRUE(required.at("angels").guard.has_value());
	EXPECT_EQ(*required.at("angels").guard, 0u);

	const auto & close = loaded.getCloseSet().seerHuts;
	ASSERT_EQ(close.size(), 1u);
	ASSERT_TRUE(close.count("nearTown"));
	EXPECT_EQ(close.at("nearTown").count, 1);

	const auto legacy = loadConfig(R"({ "requiredObjects" : { "seerHut" : 2 } })");
	ASSERT_TRUE(legacy.getRequiredSet().objects.count(CompoundMapObjectID(Obj::SEER_HUT, -1)));
	EXPECT_EQ(legacy.getRequiredSet().objects.at(CompoundMapObjectID(Obj::SEER_HUT, -1)).first, 2);
	EXPECT_TRUE(legacy.getRequiredSet().seerHuts.empty());

	const auto legacySubtype = loadConfig(R"({ "requiredObjects" : { "seerHut" : { "0" : 1 } } })");
	ASSERT_TRUE(legacySubtype.getRequiredSet().objects.count(CompoundMapObjectID(Obj::SEER_HUT, 0)));
	EXPECT_EQ(legacySubtype.getRequiredSet().objects.at(CompoundMapObjectID(Obj::SEER_HUT, 0)).first, 1);
	EXPECT_TRUE(legacySubtype.getRequiredSet().seerHuts.empty());
}

TEST_F(ObjectConfigTest, RequiredSeerHutMergeReplacesByNameAndCountZeroRemoves)
{
	/*
	 * Asserts: a zone seerHut entry with the same name replaces the template entry, and count 0
	 * removes it.
	 * Pass: kept has the zone count, removed is gone, added is present.
	 * Fail: the template entry survives a count-0 override, or an unrelated entry is lost.
	 */

	auto templateConfig = loadConfig(R"({
		"requiredObjects" : {
			"seerHut" : {
				"kept" : { "count" : 1, "config" : { "experience" : 1000 } },
				"removed" : { "count" : 2, "config" : { "experience" : 2000 } }
			}
		}
	})");
	auto zoneConfig = loadConfig(R"({
		"requiredObjects" : {
			"seerHut" : {
				"kept" : { "count" : 3, "config" : { "experience" : 1000 } },
				"removed" : { "count" : 0, "config" : {} },
				"added" : { "count" : 1, "config" : { "experience" : 3000 } }
			}
		}
	})");

	const auto merged = ObjectConfig::merge(templateConfig, zoneConfig);
	const auto & huts = merged.getRequiredSet().seerHuts;
	ASSERT_EQ(huts.size(), 2u);
	ASSERT_TRUE(huts.count("kept"));
	EXPECT_EQ(huts.at("kept").count, 3);
	EXPECT_FALSE(huts.count("removed"));
	ASSERT_TRUE(huts.count("added"));
	EXPECT_EQ(huts.at("added").count, 1);
}

TEST_F(ObjectConfigTest, RequiredSeerHutsRoundTrip)
{
	/*
	 * Asserts: required and close seerHut named entries survive save → load.
	 * Pass: the reloaded seerHuts equal the loaded ones.
	 * Fail: a field is lost or the entry moves to objects.
	 */

	auto loaded = loadConfig(R"({
		"requiredObjects" : {
			"seerHut" : {
				"bigExp" : { "count" : 2, "guard" : 4000, "config" : { "experience" : 5000 } }
			}
		},
		"closeObjects" : {
			"seerHut" : {
				"nearTown" : { "count" : 1, "config" : { "resources" : { "gold" : 3000 } } }
			}
		}
	})");

	JsonNode saved = saveConfig(loaded);
	saved.setModScope(ModScope::scopeBuiltin());
	ObjectConfig reloaded;
	{
		InstantIdentifierResolver resolver(*LIBRARY->identifiers());
		JsonDeserializer handler(nullptr, resolver, saved);
		reloaded.serializeJson(handler, *LIBRARY->objtypeh);
	}

	EXPECT_EQ(reloaded.getRequiredSet().seerHuts, loaded.getRequiredSet().seerHuts);
	EXPECT_EQ(reloaded.getCloseSet().seerHuts, loaded.getCloseSet().seerHuts);
}

TEST_F(ObjectConfigTest, IsCategoryBanned)
{
	/*
	 * Asserts: isCategoryBanned is true for the listed category and for "all", and false when only
	 * another category is listed.
	 * Pass: questArtifact alone and all alone are true for QUEST_ARTIFACT; seerHut alone is false.
	 * Fail: ALL does not cover questArtifact, or an unrelated category ban is treated as a hit.
	 */

	ObjectConfig quest;
	quest.addBannedCategory(ObjectConfig::EObjectCategory::QUEST_ARTIFACT);
	EXPECT_TRUE(quest.isCategoryBanned(ObjectConfig::EObjectCategory::QUEST_ARTIFACT));
	EXPECT_FALSE(quest.isCategoryBanned(ObjectConfig::EObjectCategory::SEER_HUT));

	ObjectConfig all;
	all.addBannedCategory(ObjectConfig::EObjectCategory::ALL);
	EXPECT_TRUE(all.isCategoryBanned(ObjectConfig::EObjectCategory::QUEST_ARTIFACT));
	EXPECT_TRUE(all.isCategoryBanned(ObjectConfig::EObjectCategory::SEER_HUT));

	ObjectConfig seerOnly;
	seerOnly.addBannedCategory(ObjectConfig::EObjectCategory::SEER_HUT);
	EXPECT_FALSE(seerOnly.isCategoryBanned(ObjectConfig::EObjectCategory::QUEST_ARTIFACT));
	EXPECT_TRUE(seerOnly.isCategoryBanned(ObjectConfig::EObjectCategory::SEER_HUT));
}

}
