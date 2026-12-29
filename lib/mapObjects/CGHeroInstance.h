/*
 * CGHeroInstance.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include <vcmi/spells/Caster.h>

#include "IOwnableObject.h"

#include "army/CArmedInstance.h"
#include "army/CCommanderInstance.h"

#include "../bonuses/BonusCache.h"
#include "../entities/hero/EHeroGender.h"

class CHero;
class CGBoat;
class CGTownInstance;
class CMap;
class UpgradeInfo;
class TurnInfo;

struct TerrainTile;
struct TurnInfoCache;

class DLL_LINKAGE CGHeroPlaceholder : public CGObjectInstance
{
public:
	using CGObjectInstance::CGObjectInstance;

	/// if this is placeholder by power, then power rank of desired hero
	std::optional<ui8> powerRank;

	/// if this is placeholder by type, then hero type of desired hero
	std::optional<HeroTypeID> heroType;

	/// if not empty, army of hero that replaces placeholder, by slot. Stacks without type are empty slots
	/// As placeholders are replaced on start of the game, starting items are not stored in saves
	std::vector<CStackBasicDescriptor> startingArmy;
	/// artifacts and spell scrolls given to hero that replaces placeholder
	std::vector<ArtifactID> startingArtifacts;
	std::vector<SpellID> startingScrolls;

	/// Gives army and artifacts defined by placeholder to hero that replaces it
	void giveStartingItems(CGHeroInstance & hero) const;

	template <typename Handler> void serialize(Handler &h)
	{
		h & static_cast<CGObjectInstance&>(*this);
		h & powerRank;
		h & heroType;
	}
	
protected:
	void serializeJsonOptions(JsonSerializeFormat & handler) override;
};


/// Hero level set by the map, applied by CGHeroInstance::initHero
struct MapHeroLevel
{
	ui32 level = 1;
	bool addSkills = true; ///< roll level-up skills for every level instead of setting the level directly
};

class DLL_LINKAGE CGHeroInstance : public CArmedInstance, public IBoatGenerator, public CArtifactSet, public spells::Caster, public AFactionMember, public ICreatureUpgrader, public IOwnableObject, public scripting::ApiRawPointer<CGHeroInstance>
{
public:
	// Disambiguate the scripting tag: CGHeroInstance is ApiRawPointer both directly and via CGObjectInstance
	using ScriptingApiName = CGHeroInstance;

private:
	/// Takes settings of this hero type from the instance customized in map header, unless map object overrides them
	void adoptPredefinedSettings(CMap & map, CGHeroInstance & predefined);

	// We serialize heroes into JSON for crossover
	friend class CampaignState;
	friend class CMapLoaderH3M;
	friend class CMapFormatJson;

	PrimarySkillsCache primarySkills;
	MagicSchoolMasteryCache magicSchoolMastery;
	BonusValueCache manaPerKnowledgeCached;
	std::unique_ptr<TurnInfoCache> turnInfoCache;
	std::unique_ptr<CCommanderInstance> commander;

	std::set<SpellID> spells; //known spells (spell IDs)
	ObjectInstanceID visitedTown; //set if hero is visiting town or in the town garrison
	ObjectInstanceID boardedBoat; //set to CGBoat when sailing
	/// Special terrain, such as Cursed Ground, whose bonuses hero receives. Not serialized - restored from hero position
	BattleField specialTerrain = BattleField::NONE;

	ui32 movement; //remaining movement points
	bool inTownGarrison; // if hero is in town garrison

	std::optional<MapHeroLevel> mapLevel; ///< applied and cleared by initHero
	bool cannotGainExperience = false; ///< hero receives no experience and gains no levels

	IGameInfoCallback * getCallback() const final { return cb; }

public:
	//////////////////////////////////////////////////////////////////////////
	//format:   123
	//          8 4
	//          765
	ui8 moveDir;
	bool tacticFormationEnabled;

	//////////////////////////////////////////////////////////////////////////

	TExpType exp; //experience points
	ui32 level; //current level of hero

	/// If not NONE - then hero should use portrait from referenced hero type
	HeroTypeID customPortraitSource;
	si32 mana; // remaining spell points
	std::vector<std::pair<SecondarySkill,ui8> > secSkills; //first - ID of skill, second - level of skill (1 - basic, 2 - adv., 3 - expert); if hero has ability (-1, -1) it meansthat it should have default secondary abilities
	/// Hero level at which each skill with offer cooldown was last gained or upgraded
	std::map<SecondarySkill, ui32> secSkillsGainedAtLevel;
	EHeroGender gender;

	std::string nameCustomTextId;
	std::string biographyCustomTextId;

	static constexpr si32 UNINITIALIZED_MANA = -1;
	static constexpr ui32 UNINITIALIZED_MOVEMENT = -1;
	static constexpr auto UNINITIALIZED_EXPERIENCE = std::numeric_limits<TExpType>::max();
	static const ui32 NO_PATROLLING;

	std::set<ObjectInstanceID> visitedObjects;

	struct DLL_LINKAGE Patrol
	{
		bool patrolling{false};
		int3 initialPos;
		ui32 patrolRadius{NO_PATROLLING};
		template <typename Handler> void serialize(Handler &h)
		{
			h & patrolling;
			h & initialPos;
			h & patrolRadius;
		}
	} patrol;

	inline bool isInitialized() const
	{ // has this hero been on the map at least once?
		return movement != UNINITIALIZED_MOVEMENT && mana != UNINITIALIZED_MANA;
	}

	//int3 getSightCenter() const; //"center" tile from which the sight distance is calculated
	int getSightRadius() const override; //sight distance (should be used if player-owned structure)
	//////////////////////////////////////////////////////////////////////////

	BoatId getBoatType() const override; //0 - evil (if a ship can be evil...?), 1 - good, 2 - neutral
	EPathfindingLayer getBoatLayer() const override;
	void getOutOffsets(std::vector<int3> &offsets) const override; //offsets to obj pos when we boat can be placed
	const IObjectInterface * getObject() const override;

	//////////////////////////////////////////////////////////////////////////

	// no *Translated() accessors: a map may rename this hero, so its name lives in a
	// map overlay that only the rendering side can resolve
	std::string getBiographyTextID() const;

	std::string getNameTextID() const;

	HeroTypeID getPortraitSource() const;
	int32_t getIconIndex() const;

	std::string getClassNameTextID() const;

	bool inBoat() const;
	CGBoat * getBoat();
	const CGBoat * getBoat() const;
	void setBoat(CGBoat * getBoat);

	/// Returns ID of existing war machine that will be replaced if hero were to purchase new war machine
	/// If there is no replaced war machine (for example slot is empty), method will return empty ArtifactID
	ArtifactID getReplacedWarMachine(ArtifactID newWarMachine) const;
	/// Returns slot that new war machine will be placed into: first free possible slot, or first possible slot if all are taken
	ArtifactPosition getWarMachineSlot(ArtifactID warMachine) const;
	/// Hero has spellbook artifact
	bool hasSpellbook() const;
	/// Hero has spellbook or any spell that can be cast without spellbook
	bool canCastSpells() const;
	/// Like canCastSpells, but also accounts for adventure spells from artifacts that may not need spellbook
	bool canCastAdventureSpells() const;
	int maxSpellLevel() const;
	void addSpellToSpellbook(const SpellID & spell);
	void removeSpellFromSpellbook(const SpellID & spell);
	bool spellbookContainsSpell(const SpellID & spell) const;
	std::vector<BonusSourceID> getSourcesForSpell(const SpellID & spell) const;
	void removeSpellbook();
	void removeAllSpells();
	const std::set<SpellID> & getSpellsInSpellbook() const;
	EAlignment getAlignment() const;
	bool needsLastStack()const override;
	/// Whether the hero can get this war machine in a dwelling or blacksmith: only one of each type, and never a catapult. A different machine in the same slot is replaced
	bool canRecruitWarMachine(const ArtifactID & warMachine) const;

	ResourceSet dailyIncome() const override;
	std::vector<CreatureID> providedCreatures() const override;
	const IOwnableObject * asOwnable() const final;

	//INativeTerrainProvider
	FactionID getFactionID() const override;
	bool isNativeTerrain(TerrainId terrain) const override;
	int getLowestCreatureSpeed() const;
	si32 manaRegain() const; //how many points of mana can hero regain "naturally" in one day
	si32 getManaNewTurn() const; //calculate how much mana this hero is going to have the next day
	int getCurrentLuck(int stack=-1, bool town=false) const;
	int32_t getSpellCost(const spells::Spell * sp) const; //do not use during battles -> bonuses from army would be ignored

	bool canLearnSpell(const spells::Spell * spell,  bool allowBanned = false) const;
	bool canCastThisSpell(const spells::Spell * spell) const; //determines if this hero can cast given spell; takes into account existing spell in spellbook, existing spellbook and artifact bonuses
	/// True if spells of this level can not be cast where the hero is now, e.g. on cursed ground or with Recanter's Cloak
	bool isSpellLevelBlocked(const spells::Spell * spell) const;
	/// True if spells of this level can not be cast by this hero on a tile with given special terrain
	bool isSpellLevelBlockedOn(const spells::Spell * spell, BattleField terrain) const;

	/// convert given position between map position (CGObjectInstance::pos) and visitable position used for hero interactions
	int3 convertToVisitablePos(const int3 & position) const;
	int3 convertFromVisitablePos(const int3 & position) const;

	// ----- primary and secondary skill, experience, level handling -----

	/// Returns true if hero has lower level than should upon his experience.
	bool gainsLevel() const;
	/// Experience required to gain given number of levels, counted from start of current level
	TExpType experienceToGainLevels(ui32 levels) const;

	ui8 getSecSkillLevel(const SecondarySkill & skill) const; //0 - no skill
	int getPrimSkillLevel(PrimarySkill id) const;

	/// Returns true if hero has free secondary skill slot.
	bool canLearnSkill() const;
	bool canLearnSkill(const SecondarySkill & which) const;
	/// Returns true if skill can be offered to hero as a new skill on level-up
	bool canLearnSkillOnLevelUp(const SecondarySkill & which) const;
	/// Returns true if campaign rules ban this skill from level-up offers of this hero
	bool isSkillBannedOnLevelUp(const SecondarySkill & which) const;

	void setExperience(si64 value, ChangeValueMode mode);
	void setPrimarySkill(PrimarySkill primarySkill, si64 value, ChangeValueMode mode);
	void setSecSkillLevel(const SecondarySkill & which, int val, ChangeValueMode mode); // abs == 0 - changes by value; 1 - sets to value
	void levelUp();

	void setMovementPoints(int points);
	int movementPointsRemaining() const;
	int movementPointsLimit() const;
	//cached version is much faster, TurnInfo construction is costly
	int movementPointsLimitCached(const EPathfindingLayer & layer, const TurnInfo * ti) const;

	int movementPointsAfterEmbark(int MPsBefore, int basicCost, EPathfindingLayer sourceLayer, EPathfindingLayer destinationLayer, const TurnInfo * ti) const;

	std::unique_ptr<TurnInfo> getTurnInfo(int days) const;

	double getFightingStrength() const; // takes attack / defense skill into account
	double getMagicStrength() const; // takes knowledge / spell power skill but also current mana, whether the hero owns a spell-book and whether that books contains anything into account
	double getHeroStrength() const; // includes fighting and magic strength

	/// Returns true if 'left' hero is stronger than 'right' when considering campaign transfer priority
	static bool compareCampaignValue(const CGHeroInstance * left, const CGHeroInstance * right);
	uint64_t getValueForDiplomacy() const;
	/// Army strength as seen by neutral creatures and Thieves Guild - may be scaled by artifacts such as Diplomat's Cloak
	uint64_t getArmyStrengthPerceivedByOthers() const;

	/// Combat value of this hero: value of its army, scaled by contribution of the hero itself
	ui64 estimateHeroCombatValue() const;
	/// Returns true if hero is not locked by map options and is below map level limit
	bool canGainExperience() const;
	TExpType calculateXp(TExpType exp) const; //apply learning skill
	int getBasePrimarySkillValue(PrimarySkill which) const; //the value of a base-skill without items or temporary bonuses

	CStackBasicDescriptor calculateNecromancy (const BattleResult &battleResult) const;
	EDiggingStatus diggingStatus() const;

	//////////////////////////////////////////////////////////////////////////

	const CHeroClass * getHeroClass() const;
	HeroClassID getHeroClassID() const;

	const CHero * getHeroType() const;
	HeroTypeID getHeroTypeID() const;
	void setHeroType(HeroTypeID type);

	bool isGarrisoned() const;
	const CGTownInstance * getVisitedTown() const;
	CGTownInstance * getVisitedTown();
	void setVisitedTown(const CGTownInstance * town, bool garrisoned);

	const CCommanderInstance * getCommander() const;
	CCommanderInstance * getCommander();

	void initObj(IGameRandomizer & gameRandomizer) override;
	void initHero(IGameRandomizer & gameRandomizer, bool isFake = false);
	void initHero(IGameRandomizer & gameRandomizer, const HeroTypeID & SUBID, bool isFake = false);

	ArtPlacementMap putArtifact(const ArtifactPosition & pos, const CArtifactInstance * art) override;
	void removeArtifact(const ArtifactPosition & pos) override;
	void initExp(vstd::RNG & rand);
	void initArmy(vstd::RNG & rand, IArmyDescriptor *dst = nullptr);
	void pushPrimSkill(PrimarySkill which, int val);
	ui8 maxlevelsToMagicSchool() const;
	ui8 maxlevelsToWisdom() const;
	void recreateSecondarySkillsBonuses();
	void updateSkillBonus(const SecondarySkill & which, int val);

	void fillUpgradeInfo(UpgradeInfo & info, const CStackInstance &stack) const override;

	bool hasVisions(const CGObjectInstance * target, BonusSubtypeID masteryLevel) const;
	/// If this hero perishes, the scenario is failed
	bool isMissionCritical() const;

	CGHeroInstance(IGameInfoCallback *cb);
	virtual ~CGHeroInstance();

	PlayerColor getOwner() const override;

	///ArtBearer
	ArtBearer bearerType() const override;

	///IBonusBearer
	CBonusSystemNode & whereShouldBeAttached(CGameState & gs) override;
	std::string nodeName() const override;
	si32 manaLimit() const override;

	///IConstBonusProvider
	const IBonusBearer* getBonusBearer() const override;

	///spells::Caster
	int32_t getCasterUnitId() const override;
	int32_t getSpellSchoolLevel(const spells::Spell * spell, SpellSchool * outSelectedSchool = nullptr) const override;
	int64_t getSpellBonus(const spells::Spell * spell, int64_t base, const battle::Unit * affectedStack) const override;
	int64_t getSpecificSpellBonus(const spells::Spell * spell, int64_t base) const override;

	int32_t getEffectLevel(const spells::Spell * spell) const override;
	int32_t getEffectPower(const spells::Spell * spell) const override;
	int32_t getEnchantPower(const spells::Spell * spell) const override;
	int64_t getEffectValue(const spells::Spell * spell) const override;
	int64_t getEffectRange(const spells::Spell * spell) const override;

	PlayerColor getCasterOwner() const override;
	const CGHeroInstance * getHeroCaster() const override;

	std::string getCasterNameTextID() const override;
	void getCastDescription(const spells::Spell * spell, const battle::Units & attacked, MetaString & text) const override;
	void spendMana(ServerCallback * server, const int spellCost) const override;

	void updateAppearance();

	void pickRandomObject(IGameRandomizer & gameRandomizer) override;
	void onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const override;
	MetaString getObjectName() const override;
	MetaString getHoverText(PlayerColor player) const override;
	MetaString getMovementPointsTextIfOwner(PlayerColor player) const;
	/// Hero level and experience for UI, or a notice that hero can not gain more levels
	MetaString getExperienceDescription() const;

	const AObjectTypeHandler & getObjectHandler() const override;

	void afterAddToMap(CMap * map) override;
	void afterRemoveFromMap(CMap * map) override;
	void restoreBonusSystem(CGameState & gs) override;
	void attachToBonusSystem(CGameState & gs) override;
	void detachFromBonusSystem(CGameState & gs) override;

	/// Attaches hero to bonuses of special terrain at its current position, if any
	void updateSpecialTerrain(CGameState & gs);
	/// Detaches hero from bonuses of its special terrain, for example for duration of a battle
	void leaveSpecialTerrain(CGameState & gs);

	void updateFrom(const JsonNode & data) override;

	bool isCoastVisitable() const override;
	bool isBlockedVisitable() const override;
	BattleField getBattlefield() const override;

	bool isCampaignYog() const;
	bool isCampaignGem() const;
	bool canEquipArmageddonsBlade() const;

protected:
	void setPropertyDer(ObjProperty what, ObjPropertyID identifier) override;//synchr
	///common part of hero instance and hero definition
	void serializeCommonOptions(JsonSerializeFormat & handler);

	void serializeJsonOptions(JsonSerializeFormat & handler) override;

private:
	bool canLearnSkillIgnoringBans(const SecondarySkill & which) const;
	void levelUpAutomaticallyOnce(IGameRandomizer & gameRandomizer);
	void levelUpAutomatically(IGameRandomizer & gameRandomizer);
	void initializeMapSpecifiedLevel(IGameRandomizer & gameRandomizer);
	void attachCommanderToArmy();

public:
	std::string getHeroTypeName() const;
	void setHeroTypeName(const std::string & identifier);

	void serializeJsonDefinition(JsonSerializeFormat & handler);

	template <typename Handler> void serialize(Handler &h)
	{
		h & static_cast<CArmedInstance&>(*this);
		h & static_cast<CArtifactSet&>(*this);
		h & exp;
		h & level;
		h & nameCustomTextId;
		h & biographyCustomTextId;
		h & customPortraitSource;
		h & mana;
		h & secSkills;
		if (h.hasFeature(Handler::Version::SECONDARY_SKILL_OFFER_COOLDOWN))
			h & secSkillsGainedAtLevel;
		h & movement;
		h & gender;
		h & inTownGarrison;
		h & spells;
		h & patrol;
		h & moveDir;
		if (h.hasFeature(Handler::Version::DISABLE_TACTICS))
			h & tacticFormationEnabled;

		h & visitedTown;
		h & boardedBoat;

		h & commander;
		h & visitedObjects;

		if(h.hasFeature(Handler::Version::HOTA_HERO_LEVEL_OPTIONS))
			h & cannotGainExperience;

		if(!h.saving && h.loadingGamestate)
			attachCommanderToArmy();
	}
};
