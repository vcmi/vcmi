/*
 * TemplatePackSelectionTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"

#include "../../lib/CRandomGenerator.h"
#include "../../lib/GameLibrary.h"
#include "../../lib/json/JsonNode.h"
#include "../../lib/mapping/CMapHeader.h"
#include "../../lib/modding/ModScope.h"
#include "../../lib/rmg/CMapGenOptions.h"
#include "../../lib/rmg/CRmgTemplate.h"
#include "../../lib/rmg/CRmgTemplatePackStorage.h"
#include "../../lib/serializer/JsonDeserializer.h"

#include <algorithm>
#include <string_view>

namespace test
{
using namespace ::testing;

namespace
{
constexpr std::string_view largeJson = R"({
	"minSize" : "l",
	"maxSize" : "l",
	"players" : "2-3",
	"allowedWaterContent" : ["none", "normal"],
	"zones" : { "1" : { "type" : "treasure", "size" : 10 } },
	"connections" : []
})";

constexpr std::string_view extraLargeJson = R"({
	"minSize" : "xl",
	"maxSize" : "xl",
	"players" : "3",
	"allowedWaterContent" : ["islands"],
	"zones" : { "1" : { "type" : "treasure", "size" : 10 } },
	"connections" : []
})";

constexpr std::string_view largeIslandsJson = R"({
	"minSize" : "l",
	"maxSize" : "l",
	"players" : "3",
	"allowedWaterContent" : ["islands"],
	"zones" : { "1" : { "type" : "treasure", "size" : 10 } },
	"connections" : []
})";

}

class TemplatePackSelectionTest : public Test
{
public:
	static std::shared_ptr<CRmgTemplate> loadTemplate(const std::string & id, std::string_view json)
	{
		JsonNode config(json.data(), json.size(), id);
		config.setModScope(ModScope::scopeBuiltin());
		auto subject = std::make_shared<CRmgTemplate>();
		subject->setId(id);
		{
			InstantIdentifierResolver resolver(*LIBRARY->identifiers());
			JsonDeserializer handler(nullptr, resolver, config);
			subject->serializeJson(handler, *LIBRARY->objtypeh);
		}
		subject->setName(id);
		subject->afterLoad(*LIBRARY);
		return subject;
	}

	std::shared_ptr<CRmgTemplate> large;
	std::shared_ptr<CRmgTemplate> extraLarge;
	std::shared_ptr<CRmgTemplate> largeIslands;
	CRmgTemplatePack pack;
	CMapGenOptions options;

	void SetUp() override
	{
		large = loadTemplate("large", largeJson);
		extraLarge = loadTemplate("extraLarge", extraLargeJson);
		largeIslands = loadTemplate("largeIslands", largeIslandsJson);

		pack.setId("test:pack");
		pack.setName("Test Pack");
		pack.setDeclared(true);
		pack.setTemplates({large.get(), extraLarge.get(), largeIslands.get()});
	}
};

TEST_F(TemplatePackSelectionTest, OneTemplateQueriesMatchTemplateLimits)
{
	options.setMapTemplate(large.get());

	EXPECT_TRUE(options.isSizeAllowed(int3(CMapHeader::MAP_SIZE_LARGE, CMapHeader::MAP_SIZE_LARGE, 1)));
	EXPECT_FALSE(options.isSizeAllowed(int3(CMapHeader::MAP_SIZE_XLARGE, CMapHeader::MAP_SIZE_XLARGE, 1)));
	EXPECT_EQ(options.getAllowedPlayerCounts(), large->getPlayers().getNumbers());
	EXPECT_EQ(options.getAllowedWaterContent(), large->getWaterContentAllowed());
}

TEST_F(TemplatePackSelectionTest, PackSizesAndPlayersBySize)
{
	options.setWidth(CMapHeader::MAP_SIZE_LARGE);
	options.setHeight(CMapHeader::MAP_SIZE_LARGE);
	options.setLevels(1);
	options.setTemplatePack(&pack);

	EXPECT_TRUE(options.isSizeAllowed(int3(CMapHeader::MAP_SIZE_LARGE, CMapHeader::MAP_SIZE_LARGE, 1)));
	EXPECT_TRUE(options.isSizeAllowed(int3(CMapHeader::MAP_SIZE_XLARGE, CMapHeader::MAP_SIZE_XLARGE, 1)));
	EXPECT_FALSE(options.isSizeAllowed(int3(CMapHeader::MAP_SIZE_SMALL, CMapHeader::MAP_SIZE_SMALL, 1)));

	EXPECT_EQ(options.getAllowedPlayerCounts(), (std::set<int>{2, 3}));

	options.setWidth(CMapHeader::MAP_SIZE_XLARGE);
	options.setHeight(CMapHeader::MAP_SIZE_XLARGE);
	options.setLevels(1);
	EXPECT_EQ(options.getAllowedPlayerCounts(), (std::set<int>{3}));
}

TEST_F(TemplatePackSelectionTest, SetMapSizeKeepsPlayerCountAllowedAtNewSize)
{
	options.setMapSize(int3(CMapHeader::MAP_SIZE_LARGE, CMapHeader::MAP_SIZE_LARGE, 1));
	options.setTemplatePack(&pack);
	options.setHumanOrCpuPlayerCount(3);

	// XL x L fits no member, so changing width and height one by one would drop the player count
	options.setMapSize(int3(CMapHeader::MAP_SIZE_XLARGE, CMapHeader::MAP_SIZE_XLARGE, 1));

	EXPECT_EQ(options.getWidth(), CMapHeader::MAP_SIZE_XLARGE);
	EXPECT_EQ(options.getHeight(), CMapHeader::MAP_SIZE_XLARGE);
	EXPECT_EQ(options.getHumanOrCpuPlayerCount(), 3);
}

TEST_F(TemplatePackSelectionTest, SetMapSizeResetsPlayerCountNotAllowedAtNewSize)
{
	options.setMapSize(int3(CMapHeader::MAP_SIZE_LARGE, CMapHeader::MAP_SIZE_LARGE, 1));
	options.setTemplatePack(&pack);
	options.setHumanOrCpuPlayerCount(2);

	options.setMapSize(int3(CMapHeader::MAP_SIZE_XLARGE, CMapHeader::MAP_SIZE_XLARGE, 1));

	EXPECT_TRUE(options.getHumanOrCpuPlayerCount() == CMapGenOptions::RANDOM_SIZE);
}

TEST_F(TemplatePackSelectionTest, WaterDependsOnSizeAndPlayers)
{
	options.setWidth(CMapHeader::MAP_SIZE_LARGE);
	options.setHeight(CMapHeader::MAP_SIZE_LARGE);
	options.setLevels(1);
	options.setTemplatePack(&pack);
	options.setHumanOrCpuPlayerCount(CMapGenOptions::RANDOM_SIZE);

	auto waterAtLargeRandomPlayers = options.getAllowedWaterContent();
	EXPECT_TRUE(waterAtLargeRandomPlayers.count(EWaterContent::NONE));
	EXPECT_TRUE(waterAtLargeRandomPlayers.count(EWaterContent::NORMAL));
	EXPECT_TRUE(waterAtLargeRandomPlayers.count(EWaterContent::ISLANDS));

	options.setHumanOrCpuPlayerCount(2);
	auto waterAtTwoPlayers = options.getAllowedWaterContent();
	EXPECT_TRUE(waterAtTwoPlayers.count(EWaterContent::NONE));
	EXPECT_TRUE(waterAtTwoPlayers.count(EWaterContent::NORMAL));
	EXPECT_FALSE(waterAtTwoPlayers.count(EWaterContent::ISLANDS));

	options.setHumanOrCpuPlayerCount(3);
	auto waterAtThreePlayers = options.getAllowedWaterContent();
	EXPECT_TRUE(waterAtThreePlayers.count(EWaterContent::NONE));
	EXPECT_TRUE(waterAtThreePlayers.count(EWaterContent::ISLANDS));

	options.setWidth(CMapHeader::MAP_SIZE_XLARGE);
	options.setHeight(CMapHeader::MAP_SIZE_XLARGE);
	options.setLevels(1);
	auto waterAtXl = options.getAllowedWaterContent();
	EXPECT_EQ(waterAtXl, extraLarge->getWaterContentAllowed());
}

TEST_F(TemplatePackSelectionTest, SetTemplatePackClearsTemplateAndAdaptsOptions)
{
	CRmgTemplatePack xlOnly;
	xlOnly.setId("test:xlAdapt");
	xlOnly.setName("XL");
	xlOnly.setDeclared(true);
	xlOnly.setTemplates({extraLarge.get()});

	options.setMapTemplate(large.get());
	options.setWidth(CMapHeader::MAP_SIZE_SMALL);
	options.setHeight(CMapHeader::MAP_SIZE_SMALL);
	options.setLevels(1);
	options.setHumanOrCpuPlayerCount(8);
	options.setWaterContent(EWaterContent::NONE);

	options.setTemplatePack(&xlOnly);

	EXPECT_EQ(options.getMapTemplate(), nullptr);
	EXPECT_EQ(options.getTemplatePack(), &xlOnly);
	EXPECT_EQ(options.getWidth(), CMapHeader::MAP_SIZE_XLARGE);
	EXPECT_EQ(options.getHeight(), CMapHeader::MAP_SIZE_XLARGE);
	EXPECT_EQ(options.getLevels(), 1);
	EXPECT_TRUE(options.getHumanOrCpuPlayerCount() == CMapGenOptions::RANDOM_SIZE);
	EXPECT_EQ(options.getWaterContent(), EWaterContent::RANDOM);
}

TEST_F(TemplatePackSelectionTest, GetPossibleTemplatesReturnsPackMembers)
{
	options.setWidth(CMapHeader::MAP_SIZE_LARGE);
	options.setHeight(CMapHeader::MAP_SIZE_LARGE);
	options.setLevels(1);
	options.setTemplatePack(&pack);

	const auto possible = options.getPossibleTemplates();
	ASSERT_FALSE(possible.empty());
	for(const auto * templ : possible)
	{
		EXPECT_TRUE(templ == large.get() || templ == extraLarge.get() || templ == largeIslands.get());
	}
	EXPECT_TRUE(std::ranges::find(possible, large.get()) != possible.end());
	EXPECT_TRUE(std::ranges::find(possible, largeIslands.get()) != possible.end());
	EXPECT_TRUE(std::ranges::find(possible, extraLarge.get()) == possible.end());
}

TEST_F(TemplatePackSelectionTest, FinalizePicksOnlyFittingMember)
{
	CRmgTemplatePack xlOnly;
	xlOnly.setId("test:xl");
	xlOnly.setName("XL");
	xlOnly.setDeclared(true);
	xlOnly.setTemplates({extraLarge.get()});

	options.setWidth(CMapHeader::MAP_SIZE_XLARGE);
	options.setHeight(CMapHeader::MAP_SIZE_XLARGE);
	options.setLevels(1);
	options.setTemplatePack(&xlOnly);

	for(int seed = 1; seed <= 8; ++seed)
	{
		CMapGenOptions draw;
		draw.setWidth(CMapHeader::MAP_SIZE_XLARGE);
		draw.setHeight(CMapHeader::MAP_SIZE_XLARGE);
		draw.setLevels(1);
		draw.setTemplatePack(&xlOnly);
		CRandomGenerator rng(seed);
		ASSERT_TRUE(draw.checkOptions());
		draw.finalize(rng);
		EXPECT_EQ(draw.getMapTemplate(), extraLarge.get());
	}
}

TEST_F(TemplatePackSelectionTest, CheckOptionsFalseWhenNoMemberFits)
{
	options.setTemplatePack(&pack);
	options.setWidth(CMapHeader::MAP_SIZE_SMALL);
	options.setHeight(CMapHeader::MAP_SIZE_SMALL);
	options.setLevels(1);

	EXPECT_FALSE(options.isSizeAllowed(int3(CMapHeader::MAP_SIZE_SMALL, CMapHeader::MAP_SIZE_SMALL, 1)));
	EXPECT_FALSE(options.checkOptions());
}

}
