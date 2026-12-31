/*
 * ObjectInfo.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#pragma once

#include "../mapObjects/CompoundMapObjectID.h"
#include "../json/JsonNode.h"
#include "ObjectInfo.h"

class CObjectClassesHandler;
class JsonSerializeFormat;
class IIdentifierResolver;

#ifdef ENABLE_TEMPLATE_EDITOR
class ObjectSelector;
#endif

class DLL_LINKAGE ObjectConfig
{
#ifdef ENABLE_TEMPLATE_EDITOR
	friend class ::ObjectSelector;
#endif

public:

	enum class EObjectCategory
	{
		OTHER = -2,
		ALL = -1,
		NONE = 0,
		CREATURE_BANK = 1,
		BONUS,
		DWELLING,
		RESOURCE,
		RESOURCE_GENERATOR,
		SPELL_SCROLL,
		RANDOM_ARTIFACT,
		PANDORAS_BOX,
		QUEST_ARTIFACT,
		SEER_HUT
	};

	/// Rarity of native dwellings without rmg info, also the default rarity of randomDwellingLvl common objects
	static constexpr ui16 NATIVE_DWELLING_RARITY = 40;

	void setObjectBanned(const CompoundMapObjectID & objid, bool banned);
	void addBannedCategory(EObjectCategory category);
	void addCustomObject(const ObjectInfo & object, const CObjectClassesHandler & objects);
	void addRequiredObject(const CompoundMapObjectID & objid, ui16 count, std::optional<ui32> guardLevel = std::nullopt);
	void addRequiredObject(const CompoundMapObjectID & objid, std::pair<ui16, std::optional<ui32>> info);
	void clearRequiredObjects();
	/// Entry of customObjects.pandoraBoxes: Pandora box map options plus an "rmg" block, parsed by TreasurePlacer during generation
	void addPandoraBox(const JsonNode & entry);
	/// Entry of customObjects.seerHuts: the same format as a pandoraBoxes entry, parsed by TreasurePlacer during generation
	void addSeerHut(const JsonNode & entry);

	struct SpellScrollInfo
	{
		SpellID spell;
		std::optional<ui32> value;
		std::optional<ui16> rarity;
		ui32 zoneLimit = 0; // 0 = unlimited
	};

	void addSpellScroll(const SpellScrollInfo & scroll);
	const std::vector<SpellScrollInfo> & getSpellScrolls() const;
	void addRequiredScroll(SpellID spell, ui16 count, std::optional<ui32> guardLevel = std::nullopt);
	const std::map<SpellID, std::pair<ui16, std::optional<ui32>>> & getRequiredScrolls() const;

	struct RandomDwellingInfo
	{
		ui16 level = 0; // N of objectLvl<N>, any N >= 1
		std::optional<FactionID> faction; // nullopt = the zone's faction
		std::optional<ui32> value; // nullopt = each candidate's dwellingValue
		std::optional<ui16> rarity; // nullopt = NATIVE_DWELLING_RARITY; applies to each alternative creature's dwelling
		ui32 zoneLimit = 0; // 0 = unlimited; applies to each alternative creature's dwelling

		bool operator==(const RandomDwellingInfo & other) const = default;
	};

	struct RequiredRandomDwelling
	{
		ui16 level = 0;
		std::optional<FactionID> faction;
		ui16 count = 0;
		std::optional<ui32> guard; // nullopt = the picked candidate's dwellingValue

		bool operator==(const RequiredRandomDwelling & other) const = default;
	};

	using RequiredRandomDwellingKey = std::pair<ui16, std::optional<FactionID>>;

	void addRandomDwelling(const RandomDwellingInfo & dwelling);
	const std::vector<RandomDwellingInfo> & getRandomDwellings() const;
	void addRequiredRandomDwelling(const RequiredRandomDwelling & dwelling);
	const std::map<RequiredRandomDwellingKey, RequiredRandomDwelling> & getRequiredRandomDwellings() const;

	/// requiredObjects entry { "count", "guard", "config" }: a Pandora box placed `count` times, built by PandoraBoxTreasures like a pandoraBoxes entry
	struct RequiredPandoraBox
	{
		ui16 count = 0;
		std::optional<ui32> guard; // nullopt = the box value
		JsonNode config; // a customObjects.pandoraBoxes entry, kept raw

		bool operator==(const RequiredPandoraBox & other) const = default;
	};

	using RequiredSeerHut = RequiredPandoraBox; ///< { count, guard, config }; config is a seerHuts entry

	void addRequiredPandoraBox(const std::string & name, const RequiredPandoraBox & box);
	const std::map<std::string, RequiredPandoraBox> & getRequiredPandoraBoxes() const;

	/// Objects a zone must contain, as written under requiredObjects or closeObjects
	struct RequiredObjectSet
	{
		std::map<CompoundMapObjectID, std::pair<ui16, std::optional<ui32>>> objects;
		std::map<SpellID, std::pair<ui16, std::optional<ui32>>> scrolls;
		std::map<std::string, RequiredPandoraBox> pandoraBoxes;
		std::map<std::string, RequiredSeerHut> seerHuts;
		std::map<RequiredRandomDwellingKey, RequiredRandomDwelling> randomDwellings;

		bool empty() const;
		/// Entries of `overlay` replace entries with the same key, separately per map; a random dwelling or seer hut with count 0 removes the entry
		void overrideWith(const RequiredObjectSet & overlay);
		bool operator==(const RequiredObjectSet & other) const = default;
	};

	const RequiredObjectSet & getRequiredSet() const;
	const RequiredObjectSet & getCloseSet() const;

	/// Built-in value of a scroll with this spell: scrollValues[level - 1], or 0 when the level has no entry
	static ui32 getDefaultScrollValue(SpellID spell, const std::vector<int> & scrollValues);

	const std::map<CompoundMapObjectID, bool> & getObjectBans() const;
	const std::vector<EObjectCategory> & getBannedObjectCategories() const;
	const std::vector<ObjectInfo> & getConfiguredObjects() const;
	const std::vector<JsonNode> & getPandoraBoxes() const;
	const std::vector<JsonNode> & getSeerHuts() const;
	bool isObjectBanned(const CompoundMapObjectID & objid) const;
	/// true when bannedCategories holds this category or "all"
	bool isCategoryBanned(EObjectCategory category) const;

	std::map<CompoundMapObjectID, std::pair<ui16, std::optional<ui32>>> getRequiredObjects() const;

	/// Effective config of a zone: `overlay` entries replace `base` entries per object, per the VCM-22 merge rules
	static ObjectConfig merge(const ObjectConfig & base, const ObjectConfig & overlay);

	void serializeJson(JsonSerializeFormat & handler, const CObjectClassesHandler & objects);
private:
	void loadRandomDwelling(const JsonNode & objectConfig, IIdentifierResolver & resolver);
	static void mergeRandomDwellings(ObjectConfig & result, const ObjectConfig & overlay);

	std::map<CompoundMapObjectID, bool> bannedObjects;
	std::vector<EObjectCategory> bannedObjectCategories;

	std::vector<ObjectInfo> customObjects;
	RequiredObjectSet requiredObjects;
	RequiredObjectSet closeObjects;
	std::vector<JsonNode> pandoraBoxes; // raw JSON, because rewards cannot be loaded while templates are (LIBRARY is not set yet)
	std::vector<JsonNode> seerHuts;
	std::vector<SpellScrollInfo> spellScrolls;
	std::vector<RandomDwellingInfo> randomDwellings;

	void saveObjectSet(JsonSerializeFormat & handler, const std::string & key, const RequiredObjectSet & set, const CObjectClassesHandler & objects) const;

};
