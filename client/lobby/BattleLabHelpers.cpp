/*
 * BattleLabHelpers.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "BattleLabHelpers.h"

#include "../../lib/CCreatureHandler.h"
#include "../../lib/CSkillHandler.h"
#include "../../lib/GameLibrary.h"
#include "../../lib/TerrainHandler.h"
#include "../../lib/VCMIDirs.h"
#include "../../lib/bonuses/Bonus.h"
#include "../../lib/entities/artifact/CArtHandler.h"
#include "../../lib/entities/artifact/CArtifact.h"
#include "../../lib/entities/faction/CTownHandler.h"
#include "../../lib/entities/hero/CHero.h"
#include "../../lib/entities/hero/CHeroClass.h"
#include "../../lib/entities/hero/CHeroHandler.h"
#include "../../lib/modding/IdentifierResolver.h"
#include "../../lib/modding/ModScope.h"
#include "../../lib/serializer/JsonDeserializer.h"
#include "../../lib/serializer/JsonSerializer.h"
#include "../../lib/spells/CSpellHandler.h"

#include <random>

namespace BattleLab
{
namespace
{
struct TierSpec
{
	int heroLevel;
	int64_t armyValue;
	int maxArtifactCount;
	EArtifactClass maxArtifactClass;
	int maxSpellLevel;
	int spellCount;
};

constexpr std::array<TierSpec, 4> TIERS = {{
	{ 3,  8000,  1, EArtifactClass::ART_TREASURE, 1, 2 },
	{ 8,  25000, 3, EArtifactClass::ART_MINOR,    3, 4 },
	{ 15, 70000, 5, EArtifactClass::ART_MAJOR,    4, 6 },
	{ 25, 180000, 8, EArtifactClass::ART_RELIC,   5, 8 },
}};

const TierSpec & specFor(PresetTier tier)
{
	return TIERS.at(std::clamp(static_cast<int>(tier), 0, 3));
}

int pickWeighted(const std::vector<int> & weights, std::mt19937 & rng)
{
	int total = 0;
	for(int w : weights)
		total += std::max(0, w);
	if(total <= 0)
		return 0;
	std::uniform_int_distribution<int> dist(0, total - 1);
	int r = dist(rng);
	for(size_t i = 0; i < weights.size(); ++i)
	{
		r -= std::max(0, weights[i]);
		if(r < 0)
			return static_cast<int>(i);
	}
	return static_cast<int>(weights.size() - 1);
}

std::vector<ArtifactPosition> equipSlots()
{
	return {
		ArtifactPosition::HEAD, ArtifactPosition::SHOULDERS, ArtifactPosition::NECK,
		ArtifactPosition::RIGHT_HAND, ArtifactPosition::LEFT_HAND, ArtifactPosition::TORSO,
		ArtifactPosition::FEET, ArtifactPosition::RIGHT_RING, ArtifactPosition::LEFT_RING,
		ArtifactPosition::MISC1, ArtifactPosition::MISC2, ArtifactPosition::MISC3,
		ArtifactPosition::MISC4, ArtifactPosition::MISC5
	};
}

int artClassRank(EArtifactClass cls)
{
	switch(cls)
	{
	case EArtifactClass::ART_TREASURE: return 0;
	case EArtifactClass::ART_MINOR:    return 1;
	case EArtifactClass::ART_MAJOR:    return 2;
	case EArtifactClass::ART_RELIC:    return 3;
	default:                           return 4;
	}
}

void fillArmyForValue(BattleOnlyModeStartInfo & setup, int side, int64_t targetValue, uint32_t seed, FactionID factionHint)
{
	std::mt19937 rng(seed);
	setup.selectedArmy[side].fill(CStackBasicDescriptor(CreatureID::NONE, 1));

	FactionID faction = factionHint;
	if(faction == FactionID::ANY && setup.selectedHero[side] != HeroTypeID::NONE)
		faction = setup.selectedHero[side].toHeroType()->getHeroClass()->faction;
	if(faction == FactionID::ANY && side == 1 && setup.selectedTown != FactionID::ANY)
		faction = setup.selectedTown;

	auto allowed = LIBRARY->creh->getDefaultAllowed();
	std::vector<const CCreature *> pool;
	for(CreatureID cid : allowed)
	{
		const auto * cr = cid.toCreature();
		if(!cr || cr->getAIValue() <= 0 || cr->warMachine != ArtifactID::NONE)
			continue;
		if(faction != FactionID::ANY && cr->getFactionID() != faction)
			continue;
		pool.push_back(cr);
	}
	if(pool.empty())
	{
		for(CreatureID cid : allowed)
		{
			const auto * cr = cid.toCreature();
			if(cr && cr->getAIValue() > 0 && cr->warMachine == ArtifactID::NONE)
				pool.push_back(cr);
		}
	}
	if(pool.empty())
		return;

	// Group by creature tier (1..7) and pick up to 5 distinct stacks
	std::map<int, std::vector<const CCreature *>> byTier;
	for(const auto * cr : pool)
		byTier[cr->getLevel()].push_back(cr);

	std::vector<const CCreature *> chosen;
	for(auto & [lvl, list] : byTier)
	{
		if(list.empty())
			continue;
		std::uniform_int_distribution<size_t> pick(0, list.size() - 1);
		chosen.push_back(list[pick(rng)]);
	}
	std::shuffle(chosen.begin(), chosen.end(), rng);
	const size_t maxStacks = std::min<size_t>(chosen.size(), targetValue < 15000 ? 4 : (targetValue < 50000 ? 5 : 6));
	chosen.resize(maxStacks);
	std::sort(chosen.begin(), chosen.end(), [](const CCreature * a, const CCreature * b){ return a->getLevel() < b->getLevel(); });

	// Filter out creatures whose single unit is far above the budget unless nothing cheaper exists
	std::vector<const CCreature *> affordable;
	for(const auto * cr : chosen)
		if(cr->getAIValue() <= targetValue / 2 || chosen.size() == 1)
			affordable.push_back(cr);
	if(!affordable.empty())
		chosen = std::move(affordable);

	int64_t remaining = std::max<int64_t>(targetValue, 500);
	for(size_t i = 0; i < chosen.size() && i < GameConstants::ARMY_SIZE; ++i)
	{
		const auto * cr = chosen[i];
		const size_t slotsLeft = chosen.size() - i;
		const int64_t share = (i + 1 == chosen.size()) ? remaining : std::max<int64_t>(cr->getAIValue(), remaining / static_cast<int64_t>(slotsLeft));
		const int count = std::max<int>(1, static_cast<int>(std::round(static_cast<double>(share) / std::max<uint32_t>(1, cr->getAIValue()))));
		setup.selectedArmy[side][i] = CStackBasicDescriptor(cr->getId(), count);
		remaining = std::max<int64_t>(0, remaining - static_cast<int64_t>(cr->getAIValue()) * count);
	}
}
}

void rollHeroLevel(BattleOnlyModeStartInfo & setup, int side, uint32_t seed)
{
	if(side < 0 || side > 1 || setup.selectedHero[side] == HeroTypeID::NONE)
		return;

	const CHero * hero = setup.selectedHero[side].toHeroType();
	const CHeroClass * cls = hero->getHeroClass();
	const int level = std::max(1, setup.heroLevel[side]);
	std::mt19937 rng(seed ^ (static_cast<uint32_t>(side + 1) * 0x9e3779b9u) ^ static_cast<uint32_t>(hero->getId().getNum() * 131));

	// Start from hero class initial primary skills
	for(size_t i = 0; i < GameConstants::PRIMARY_SKILLS; ++i)
		setup.primSkillLevel[side][i] = cls->primarySkillInitial[i];

	// Start from hero initial secondary skills
	setup.secSkillLevel[side].fill(std::make_pair(SecondarySkill::NONE, MasteryLevel::NONE));
	int usedSlots = 0;
	for(const auto & initSkill : hero->secSkillsInit)
	{
		if(usedSlots >= 8 || initSkill.first == SecondarySkill::NONE)
			break;
		setup.secSkillLevel[side][usedSlots++] = std::make_pair(initSkill.first, static_cast<MasteryLevel::Type>(initSkill.second));
	}

	auto allowedSkills = LIBRARY->skillh->getDefaultAllowed();

	for(int lvl = 2; lvl <= level; ++lvl)
	{
		// Roll 1 primary skill point
		const auto & probs = lvl <= 10 ? cls->primarySkillLowLevel : cls->primarySkillHighLevel;
		int primIdx = pickWeighted(probs, rng);
		if(primIdx >= 0 && primIdx < GameConstants::PRIMARY_SKILLS)
			setup.primSkillLevel[side][primIdx] += 1;

		// Roll 1 secondary skill upgrade or new skill
		std::vector<std::pair<SecondarySkill, int>> candidates;
		// Existing skills below expert
		for(int s = 0; s < 8; ++s)
		{
			auto & entry = setup.secSkillLevel[side][s];
			if(entry.first != SecondarySkill::NONE && entry.second < MasteryLevel::EXPERT)
			{
				auto it = cls->secSkillProbability.find(entry.first);
				int weight = it != cls->secSkillProbability.end() ? std::max(1, it->second) : 1;
				candidates.emplace_back(entry.first, weight);
			}
		}
		// New skills if a slot is free
		if(usedSlots < 8)
		{
			for(const auto & [skill, prob] : cls->secSkillProbability)
			{
				if(prob <= 0 || !allowedSkills.count(skill))
					continue;
				bool already = false;
				for(int s = 0; s < 8; ++s)
					if(setup.secSkillLevel[side][s].first == skill)
						already = true;
				if(!already)
					candidates.emplace_back(skill, prob);
			}
		}

		if(!candidates.empty())
		{
			std::vector<int> weights;
			weights.reserve(candidates.size());
			for(const auto & c : candidates)
				weights.push_back(c.second);
			SecondarySkill picked = candidates[pickWeighted(weights, rng)].first;

			bool upgraded = false;
			for(int s = 0; s < 8; ++s)
			{
				if(setup.secSkillLevel[side][s].first == picked)
				{
					setup.secSkillLevel[side][s].second = static_cast<MasteryLevel::Type>(std::min<int>(MasteryLevel::EXPERT, setup.secSkillLevel[side][s].second + 1));
					upgraded = true;
					break;
				}
			}
			if(!upgraded && usedSlots < 8)
				setup.secSkillLevel[side][usedSlots++] = std::make_pair(picked, MasteryLevel::BASIC);
		}
	}
}

int64_t armyAiValue(const BattleOnlyModeStartInfo & setup, int side)
{
	int64_t total = 0;
	for(const auto & stack : setup.selectedArmy[side])
	{
		if(stack.getId() != CreatureID::NONE && stack.getCount() > 0)
			total += static_cast<int64_t>(stack.getId().toCreature()->getAIValue()) * stack.getCount();
	}
	return total;
}

int computeMorale(const BattleOnlyModeStartInfo & setup, int side)
{
	int total = setup.moraleModifier[side];
	// Leadership secondary skill (+1 / +2 / +3)
	for(const auto & [skill, mastery] : setup.secSkillLevel[side])
		if(skill == SecondarySkill::LEADERSHIP)
			total += static_cast<int>(mastery);
	// Artifact morale bonuses
	for(const auto & [slot, artId] : setup.artifacts[side])
	{
		if(artId == ArtifactID::NONE)
			continue;
		const auto * art = artId.toArtifact();
		for(const auto & b : art->getExportedBonusList())
			if(b->type == BonusType::MORALE)
				total += b->val;
	}
	// Army faction alignment modifier (H3 rules: same faction +1, 3+ factions -1/-2/-3, undead -1)
	std::set<FactionID> factions;
	bool hasUndead = false;
	for(const auto & stack : setup.selectedArmy[side])
	{
		if(stack.getId() == CreatureID::NONE || stack.getCount() <= 0)
			continue;
		const auto * cr = stack.getId().toCreature();
		factions.insert(cr->getFactionID());
		if(cr->hasBonusOfType(BonusType::UNDEAD))
			hasUndead = true;
	}
	if(factions.size() == 1 && !hasUndead)
		total += 1;
	else if(factions.size() >= 3)
		total -= static_cast<int>(factions.size()) - 2;
	if(hasUndead && factions.size() > 1)
		total -= 1;
	return std::clamp(total, -3, 3);
}

int computeLuck(const BattleOnlyModeStartInfo & setup, int side)
{
	int total = setup.luckModifier[side];
	for(const auto & [skill, mastery] : setup.secSkillLevel[side])
		if(skill == SecondarySkill::LUCK)
			total += static_cast<int>(mastery);
	for(const auto & [slot, artId] : setup.artifacts[side])
	{
		if(artId == ArtifactID::NONE)
			continue;
		const auto * art = artId.toArtifact();
		for(const auto & b : art->getExportedBonusList())
			if(b->type == BonusType::LUCK)
				total += b->val;
	}
	return std::clamp(total, -3, 3);
}

void applyHeroPreset(BattleOnlyModeStartInfo & setup, int side, PresetTier tier, uint32_t seed)
{
	const TierSpec & spec = specFor(tier);
	std::mt19937 rng(seed ^ (static_cast<uint32_t>(side + 17) * 2654435761u));

	if(setup.selectedHero[side] == HeroTypeID::NONE)
	{
		auto allowed = LIBRARY->heroh->getDefaultAllowed();
		std::vector<HeroTypeID> heroes(allowed.begin(), allowed.end());
		if(!heroes.empty())
		{
			std::uniform_int_distribution<size_t> pick(0, heroes.size() - 1);
			setup.selectedHero[side] = heroes[pick(rng)];
		}
	}

	setup.heroLevel[side] = spec.heroLevel;
	rollHeroLevel(setup, side, seed);

	// Spells
	setup.spellBook[side] = true;
	setup.spells[side].clear();
	auto allowedSpells = LIBRARY->spellh->getDefaultAllowed();
	std::vector<SpellID> combatSpells;
	for(SpellID sid : allowedSpells)
	{
		const auto * sp = sid.toSpell();
		if(sp && sp->isCombat() && sp->getLevel() >= 1 && sp->getLevel() <= spec.maxSpellLevel)
			combatSpells.push_back(sid);
	}
	std::shuffle(combatSpells.begin(), combatSpells.end(), rng);
	for(int i = 0; i < spec.spellCount && i < static_cast<int>(combatSpells.size()); ++i)
		setup.spells[side].push_back(combatSpells[i]);

	// Artifacts up to tier's max class
	setup.artifacts[side].clear();
	auto allowedArts = LIBRARY->arth->getDefaultAllowed();
	std::vector<ArtifactID> artPool;
	for(ArtifactID aid : allowedArts)
	{
		const auto * art = aid.toArtifact();
		if(!art || art->isScroll() || art->isCombined())
			continue;
		if(artClassRank(art->aClass) <= artClassRank(spec.maxArtifactClass))
			artPool.push_back(aid);
	}
	std::shuffle(artPool.begin(), artPool.end(), rng);
	int placed = 0;
	const auto slots = equipSlots();
	for(ArtifactID aid : artPool)
	{
		if(placed >= spec.maxArtifactCount)
			break;
		const auto * art = aid.toArtifact();
		const auto & possible = art->getPossibleSlots();
		auto it = possible.find(ArtBearer::HERO);
		if(it == possible.end())
			continue;
		for(ArtifactPosition pos : it->second)
		{
			if(vstd::contains(slots, pos) && !setup.artifacts[side].count(pos))
			{
				setup.artifacts[side][pos] = aid;
				++placed;
				break;
			}
		}
	}

	// War machines for stronger tiers
	setup.ballista[side] = static_cast<int>(tier) >= static_cast<int>(PresetTier::MEDIUM);
	setup.ammoCart[side] = static_cast<int>(tier) >= static_cast<int>(PresetTier::MEDIUM);
	setup.firstAidTent[side] = static_cast<int>(tier) >= static_cast<int>(PresetTier::STRONG);
	setup.warMachines[side] = setup.ballista[side] && setup.ammoCart[side] && setup.firstAidTent[side];
}

void applyArmyPreset(BattleOnlyModeStartInfo & setup, int side, PresetTier tier, uint32_t seed, FactionID factionHint)
{
	fillArmyForValue(setup, side, specFor(tier).armyValue, seed ^ (static_cast<uint32_t>(side + 31) * 0x85ebca6bu), factionHint);
}

void applyFairMatch(BattleOnlyModeStartInfo & setup, uint32_t seed, int64_t targetAiValue)
{
	int64_t target = targetAiValue;
	if(target <= 0)
	{
		int64_t v0 = armyAiValue(setup, 0);
		int64_t v1 = armyAiValue(setup, 1);
		if(v0 > 0 && v1 > 0)
			target = (v0 + v1) / 2;
		else if(v0 > 0)
			target = v0;
		else if(v1 > 0)
			target = v1;
		else
			target = specFor(PresetTier::MEDIUM).armyValue;
	}
	fillArmyForValue(setup, 0, target, seed ^ 0x11111111u, FactionID::ANY);
	fillArmyForValue(setup, 1, target, seed ^ 0x22222222u, FactionID::ANY);
}

void randomizeSetup(BattleOnlyModeStartInfo & setup, const std::array<bool, 2> & lockedSides, bool lockBattlefield, uint32_t seed)
{
	std::mt19937 rng(seed);
	setup.setupSeed = static_cast<int64_t>(seed);

	if(!lockBattlefield)
	{
		std::vector<const TerrainType *> terrains;
		for(const auto * t : LIBRARY->terrainTypeHandler->getObjects())
			if(t->isPassable())
				terrains.push_back(t);
		std::uniform_int_distribution<int> siegeRoll(0, 3);
		if(siegeRoll(rng) == 0)
		{
			auto factions = LIBRARY->townh->getDefaultAllowed();
			std::vector<FactionID> townVec(factions.begin(), factions.end());
			if(!townVec.empty())
			{
				setup.selectedTerrain = TerrainId::NONE;
				setup.selectedTown = townVec[std::uniform_int_distribution<size_t>(0, townVec.size() - 1)(rng)];
				setup.selectedBattlefield = BattleField::NONE;
				setup.fortLevel = static_cast<BattleOnlyModeStartInfo::EFortLevel>(std::uniform_int_distribution<int>(1, 3)(rng));
			}
		}
		else if(!terrains.empty())
		{
			setup.selectedTown = FactionID::ANY;
			setup.selectedTerrain = terrains[std::uniform_int_distribution<size_t>(0, terrains.size() - 1)(rng)]->getId();
			setup.selectedBattlefield = BattleField::NONE;
			setup.obstacleMode = BattleOnlyModeStartInfo::EObstacleMode::RANDOM;
		}
	}

	auto allowedHeroes = LIBRARY->heroh->getDefaultAllowed();
	std::vector<HeroTypeID> heroes(allowedHeroes.begin(), allowedHeroes.end());
	const PresetTier tier = static_cast<PresetTier>(std::uniform_int_distribution<int>(0, 2)(rng));
	for(int side = 0; side < 2; ++side)
	{
		if(lockedSides[side])
			continue;
		if(!heroes.empty())
		{
			HeroTypeID picked = heroes[std::uniform_int_distribution<size_t>(0, heroes.size() - 1)(rng)];
			if(side == 1 && picked == setup.selectedHero[0] && heroes.size() > 1)
				picked = heroes[(std::find(heroes.begin(), heroes.end(), picked) - heroes.begin() + 1) % heroes.size()];
			setup.selectedHero[side] = picked;
		}
		applyHeroPreset(setup, side, tier, seed + static_cast<uint32_t>(side * 97));
		applyArmyPreset(setup, side, tier, seed + static_cast<uint32_t>(side * 193));
	}
}

void mirrorSide(BattleOnlyModeStartInfo & setup, int from, int to)
{
	if(from == to || from < 0 || from > 1 || to < 0 || to > 1)
		return;
	setup.selectedHero[to] = setup.selectedHero[from];
	setup.selectedArmy[to] = setup.selectedArmy[from];
	setup.primSkillLevel[to] = setup.primSkillLevel[from];
	setup.secSkillLevel[to] = setup.secSkillLevel[from];
	setup.heroLevel[to] = setup.heroLevel[from];
	setup.moraleModifier[to] = setup.moraleModifier[from];
	setup.luckModifier[to] = setup.luckModifier[from];
	setup.artifacts[to] = setup.artifacts[from];
	setup.spells[to] = setup.spells[from];
	setup.warMachines[to] = setup.warMachines[from];
	setup.ballista[to] = setup.ballista[from];
	setup.ammoCart[to] = setup.ammoCart[from];
	setup.firstAidTent[to] = setup.firstAidTent[from];
	setup.spellBook[to] = setup.spellBook[from];
}

void swapSides(BattleOnlyModeStartInfo & setup)
{
	std::swap(setup.selectedHero[0], setup.selectedHero[1]);
	std::swap(setup.selectedArmy[0], setup.selectedArmy[1]);
	std::swap(setup.primSkillLevel[0], setup.primSkillLevel[1]);
	std::swap(setup.secSkillLevel[0], setup.secSkillLevel[1]);
	std::swap(setup.heroLevel[0], setup.heroLevel[1]);
	std::swap(setup.moraleModifier[0], setup.moraleModifier[1]);
	std::swap(setup.luckModifier[0], setup.luckModifier[1]);
	std::swap(setup.artifacts[0], setup.artifacts[1]);
	std::swap(setup.spells[0], setup.spells[1]);
	std::swap(setup.warMachines[0], setup.warMachines[1]);
	std::swap(setup.ballista[0], setup.ballista[1]);
	std::swap(setup.ammoCart[0], setup.ammoCart[1]);
	std::swap(setup.firstAidTent[0], setup.firstAidTent[1]);
	std::swap(setup.spellBook[0], setup.spellBook[1]);
	std::swap(setup.controller[0], setup.controller[1]);
}

boost::filesystem::path setupsDirectory()
{
	return VCMIDirs::get().userDataPath() / "battles";
}

boost::filesystem::path saveSetupFile(const BattleOnlyModeStartInfo & setup, const std::string & name)
{
	std::string clean;
	for(char c : name)
	{
		if(std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == ' ')
			clean.push_back(c);
	}
	boost::algorithm::trim(clean);
	if(clean.empty())
		clean = "battle";
	if(!boost::algorithm::iends_with(clean, ".json"))
		clean += ".json";

	const auto dir = setupsDirectory();
	boost::filesystem::create_directories(dir);
	const auto file = dir / clean;

	JsonNode node;
	JsonSerializer handler(nullptr, node);
	const_cast<BattleOnlyModeStartInfo &>(setup).serializeJson(handler);

	std::ofstream out(file.string(), std::ios::trunc);
	if(!out)
		throw std::runtime_error("Cannot write battle setup file: " + file.string());
	out << node.toString();
	return file;
}

void loadSetupFile(const boost::filesystem::path & file, BattleOnlyModeStartInfo & out)
{
	std::ifstream in(file.string());
	if(!in)
		throw std::runtime_error("Cannot open battle setup file: " + file.string());
	std::stringstream buffer;
	buffer << in.rdbuf();
	const std::string content = buffer.str();
	JsonNode node(content.data(), content.size(), file.string());
	node.setModScope(ModScope::scopeGame());

	BattleOnlyModeStartInfo loaded;
	InstantIdentifierResolver resolver(*LIBRARY->identifiers());
	JsonDeserializer handler(nullptr, resolver, node);
	loaded.serializeJson(handler);
	out = std::move(loaded);
}

std::vector<boost::filesystem::path> listSetupFiles()
{
	std::vector<boost::filesystem::path> files;
	const auto dir = setupsDirectory();
	if(boost::filesystem::exists(dir) && boost::filesystem::is_directory(dir))
	{
		for(const auto & entry : boost::filesystem::directory_iterator(dir))
		{
			if(boost::filesystem::is_regular_file(entry.status()) && boost::algorithm::iequals(entry.path().extension().string(), ".json"))
				files.push_back(entry.path());
		}
	}
	std::sort(files.begin(), files.end());
	return files;
}
}
