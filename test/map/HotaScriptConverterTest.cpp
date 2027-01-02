/*
 * HotaScriptConverterTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../mock/TinyH3MWriter.h"

#include "../../lib/GameLibrary.h"
#include "../../lib/filesystem/CMemoryStream.h"
#include "../../lib/mapping/CMap.h"
#include "../../lib/mapping/HotaScriptConverter.h"
#include "../../lib/mapping/MapFormatSettings.h"
#include "../../lib/mapping/MapReaderH3M.h"
#include "../../lib/texts/TextIdentifier.h"

class HotaScriptConverterTest : public ::testing::Test
{
protected:
	using ActionWriter = std::function<void(TinyH3M::TinyH3MWriter &)>;

	/// Generated script of a map with a single hero event that consists of a single action
	std::string convertAction(const ActionWriter & writeAction)
	{
		const auto features = MapFormatFeaturesH3M::find(EMapFormat::HOTA, 9);

		TinyH3M::TinyH3MWriter writer;
		writer.setFormatLevel(features);
		writer.writeInt32(1); // hero events
		writer.writeInt32(1); // event ID
		writer.writeInt32(1); // block marker
		writer.writeInt8(0);
		writer.writeInt32(1); // actions
		writeAction(writer);
		writer.writeBaseString("event");
		writer.skipZero(3 * 4); // player, town and quest events
		writer.skipZero(5 * 4); // next free IDs
		writer.skipZero(4);     // variables
		writer.skipZero(5 * 4); // events of map objects

		CMemoryStream stream(writer.buffer().data(), writer.buffer().size());
		MapReaderH3M reader(&stream, "test");
		reader.setFormatLevel(features);
		reader.setIdentifierRemapper(LIBRARY->mapFormat->getMapping(EMapFormat::HOTA));

		HotaScriptConverter converter(reader, "test", [](const TextIdentifier & identifier){ return identifier.get(); });
		converter.readScript();

		CMap map(nullptr);
		converter.convert(&map, {});
		return map.scriptSource;
	}

	static ActionWriter artifactAction(bool take, ArtifactID artifact, int spell)
	{
		return [=](TinyH3M::TinyH3MWriter & writer)
		{
			writer.writeInt32(9); // HotaScriptActions::ARTIFACT
			writer.writeBool(take);
			writer.writeInt32(artifact.getNum());
			writer.writeInt32(spell);
			writer.writeBool(true); // show message
		};
	}
};

TEST_F(HotaScriptConverterTest, givesArtifactWithUnusedSpell)
{
	// maps have either -1 or 0, which is a valid spell, as spell of an artifact that is not a scroll
	for(int unusedSpell : {-1, 0})
		EXPECT_THAT(convertAction(artifactAction(false, ArtifactID(7), unusedSpell)), ::testing::HasSubstr(R"(server:grantArtifact(hero, LIBRARY:getArtifactByName("core:centaurAxe")))"));
}

TEST_F(HotaScriptConverterTest, givesScroll)
{
	EXPECT_THAT(convertAction(artifactAction(false, ArtifactID::SPELL_SCROLL, 0)), ::testing::HasSubstr(R"(server:grantScroll(hero, LIBRARY:getSpellByName("core:summonBoat")))"));
}

TEST_F(HotaScriptConverterTest, takesOnlyScrollWithSpecifiedSpell)
{
	EXPECT_THAT(convertAction(artifactAction(true, ArtifactID::SPELL_SCROLL, 0)), ::testing::HasSubstr(R"(server:takeScroll(hero, LIBRARY:getSpellByName("core:summonBoat")))"));
	EXPECT_THAT(convertAction(artifactAction(true, ArtifactID(7), 0)), ::testing::HasSubstr(R"(server:takeArtifact(hero, LIBRARY:getArtifactByName("core:centaurAxe")))"));
}

TEST_F(HotaScriptConverterTest, executesOnlySelectedEvent)
{
	const auto executeEvent = [](int eventID)
	{
		return [eventID](TinyH3M::TinyH3MWriter & writer)
		{
			writer.writeInt32(24); // HotaScriptActions::EXECUTE_EVENT
			writer.writeInt32(0); // hero events
			writer.writeInt32(eventID);
		};
	};

	EXPECT_THAT(convertAction(executeEvent(5)), ::testing::HasSubstr("\tMap:heroEvents_5("));
	EXPECT_THAT(convertAction(executeEvent(-1)), ::testing::Not(::testing::HasSubstr("\tMap:"))) << "no event selected in the editor";
}
