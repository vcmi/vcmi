/*
 * CRmgTemplatePackStorageTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"

#include "../../lib/GameLibrary.h"
#include "../../lib/json/JsonNode.h"
#include "../../lib/rmg/CMapGenOptions.h"
#include "../../lib/rmg/CRmgTemplate.h"
#include "../../lib/rmg/CRmgTemplatePackStorage.h"
#include "../../lib/rmg/CRmgTemplateStorage.h"
#include "../../lib/serializer/JsonDeserializer.h"
#include "../../lib/serializer/JsonSerializer.h"

#include <algorithm>

namespace test
{
using namespace ::testing;

class CRmgTemplatePackStorageTest : public Test
{
};

TEST_F(CRmgTemplatePackStorageTest, InlineMembersHaveIdAndNameInArrayOrder)
{
	const auto * first = LIBRARY->tplh->getTemplate("vcmi-test:mix#1");
	const auto * second = LIBRARY->tplh->getTemplate("vcmi-test:mix#2");
	ASSERT_NE(first, nullptr);
	ASSERT_NE(second, nullptr);
	EXPECT_EQ(first->getName(), "Mix Pack 1");
	EXPECT_EQ(second->getName(), "Mix Pack 2");

	const auto * pack = LIBRARY->templatePackh->getPack("vcmi-test:mix");
	ASSERT_NE(pack, nullptr);
	ASSERT_GE(pack->getTemplates().size(), 2u);
	EXPECT_EQ(pack->getTemplates()[0], first);
	EXPECT_EQ(pack->getTemplates()[1], second);
}

TEST_F(CRmgTemplatePackStorageTest, ReferencedTemplateIsSharedAndHasImplicitPack)
{
	const auto * shared = LIBRARY->tplh->getTemplate("vcmi-test:sharedTemplate");
	ASSERT_NE(shared, nullptr);

	const auto * mix = LIBRARY->templatePackh->getPack("vcmi-test:mix");
	const auto * alsoShared = LIBRARY->templatePackh->getPack("vcmi-test:alsoShared");
	ASSERT_NE(mix, nullptr);
	ASSERT_NE(alsoShared, nullptr);
	EXPECT_TRUE(mix->isDeclared());
	EXPECT_TRUE(alsoShared->isDeclared());
	EXPECT_TRUE(std::ranges::find(mix->getTemplates(), shared) != mix->getTemplates().end());
	EXPECT_TRUE(std::ranges::find(alsoShared->getTemplates(), shared) != alsoShared->getTemplates().end());

	const auto * implicit = LIBRARY->templatePackh->getPack("vcmi-test:sharedTemplate");
	ASSERT_NE(implicit, nullptr);
	EXPECT_FALSE(implicit->isDeclared());
	EXPECT_EQ(implicit->getId(), "vcmi-test:sharedTemplate");
	EXPECT_EQ(implicit->getNameTranslated(), shared->getName());
	ASSERT_EQ(implicit->getTemplates().size(), 1u);
	EXPECT_EQ(implicit->getTemplates()[0], shared);
}

TEST_F(CRmgTemplatePackStorageTest, KeyedTemplatesHaveImplicitPacks)
{
	for(const auto * templ : LIBRARY->tplh->getTemplates())
	{
		if(LIBRARY->templatePackh->isInlineMember(templ))
			continue;
		if(!templ->getId().starts_with("vcmi-test:"))
			continue;

		const auto * pack = LIBRARY->templatePackh->getPack(templ->getId());
		ASSERT_NE(pack, nullptr) << templ->getId();
		EXPECT_FALSE(pack->isDeclared());
		EXPECT_EQ(pack->getNameTranslated(), templ->getName());
		ASSERT_EQ(pack->getTemplates().size(), 1u);
		EXPECT_EQ(pack->getTemplates()[0], templ);
	}
}

TEST_F(CRmgTemplatePackStorageTest, InlineMembersHaveNoImplicitPack)
{
	EXPECT_EQ(LIBRARY->templatePackh->getPack("vcmi-test:mix#1"), nullptr);
	EXPECT_EQ(LIBRARY->templatePackh->getPack("vcmi-test:mix#2"), nullptr);
	EXPECT_TRUE(LIBRARY->templatePackh->isInlineMember(LIBRARY->tplh->getTemplate("vcmi-test:mix#1")));
}

TEST_F(CRmgTemplatePackStorageTest, UnknownReferenceIsSkipped)
{
	const auto * pack = LIBRARY->templatePackh->getPack("vcmi-test:mix");
	ASSERT_NE(pack, nullptr);
	EXPECT_EQ(pack->getTemplates().size(), 3u);
	EXPECT_EQ(LIBRARY->tplh->getTemplate("vcmi-test:missingTemplate"), nullptr);
}

TEST_F(CRmgTemplatePackStorageTest, JsonRoundTripKeepsSelectedPack)
{
	CMapGenOptions original;
	original.setTemplatePack(LIBRARY->templatePackh->getPack("vcmi-test:mix"));
	ASSERT_NE(original.getTemplatePack(), nullptr);

	JsonNode data;
	{
		JsonSerializer handler(nullptr, data);
		original.serializeJson(handler);
	}

	CMapGenOptions restored;
	{
		InstantIdentifierResolver resolver(*LIBRARY->identifiers());
		JsonDeserializer handler(nullptr, resolver, data);
		restored.serializeJson(handler);
	}

	ASSERT_NE(restored.getTemplatePack(), nullptr);
	EXPECT_EQ(restored.getTemplatePack()->getId(), "vcmi-test:mix");
}

}
