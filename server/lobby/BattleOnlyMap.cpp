/*
 * BattleOnlyMap.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "BattleOnlyMap.h"

#include "../../lib/CRandomGenerator.h"
#include "../../lib/GameLibrary.h"
#include "../../lib/StartInfo.h"
#include "../../lib/VCMIDirs.h"
#include "../../lib/callback/EditorCallback.h"
#include "../../lib/entities/artifact/CArtifact.h"
#include "../../lib/entities/building/CBuilding.h"
#include "../../lib/entities/faction/CTown.h"
#include "../../lib/entities/hero/CHero.h"
#include "../../lib/entities/hero/CHeroClass.h"
#include "../../lib/entities/hero/CHeroHandler.h"
#include "../../lib/filesystem/Filesystem.h"
#include "../../lib/mapObjectConstructors/AObjectTypeHandler.h"
#include "../../lib/mapObjectConstructors/CObjectClassesHandler.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapObjects/CGTownInstance.h"
#include "../../lib/mapping/CMap.h"
#include "../../lib/mapping/CMapEditManager.h"
#include "../../lib/mapping/CMapService.h"
#include "../../lib/mapping/MapFormat.h"
#include "../../lib/CSkillHandler.h"

#include <atomic>
#ifdef VCMI_WINDOWS
#include <process.h>
#else
#include <unistd.h>
#endif

namespace
{
std::atomic<uint64_t> battleMapCounter{0};

std::string uniqueMapStem()
{
#ifdef VCMI_WINDOWS
	const auto pid = _getpid();
#else
	const auto pid = getpid();
#endif
	const auto seq = ++battleMapCounter;
	return "BattleOnlyMode_" + std::to_string(pid) + "_" + std::to_string(seq);
}

std::mutex writtenFilesMutex;
std::vector<boost::filesystem::path> writtenFiles;
}

std::string BattleOnlyMap::write(const BattleOnlyModeStartInfo & startInfo)
{
	auto map = std::make_unique<CMap>(nullptr);
	map->version = EMapFormat::VCMI;
	map->creationDateTime = std::time(nullptr);
	map->width = 10;
	map->height = 10;
	map->mapLayers = {MapLayerId::SURFACE};
	map->battleOnly = true;
	map->name = MetaString::createFromTextID("vcmi.lobby.battleOnlyMode");

	EditorCallback cb(map.get());
	map->cb = &cb;

	auto rng = &CRandomGenerator::getDefault();
	
	map->initTerrain();
	map->getEditManager()->clearTerrain(rng);

	map->getEditManager()->getTerrainSelection().selectAll();
	map->getEditManager()->drawTerrain(startInfo.selectedTerrain == TerrainId::NONE ? TerrainId::DIRT : startInfo.selectedTerrain, 0, rng);

	map->players[0].canComputerPlay = true;
	map->players[0].canHumanPlay = true;
	map->players[1] = map->players[0];

	auto addHero = [&](int sel, PlayerColor color, const int3 & position)
	{
		auto & factory = LIBRARY->objtypeh->getHandlerFor(Obj::HERO, startInfo.selectedHero[sel].toHeroType()->getHeroClass()->getId());
		auto templates = factory.getTemplates();
		auto obj = std::dynamic_pointer_cast<CGHeroInstance>(factory.create(&cb, templates.front()));
		obj->setHeroType(startInfo.selectedHero[sel]);

		obj->setOwner(color);
		obj->pos = position;
		if(startInfo.heroLevel[sel] > 1)
		{
			obj->level = static_cast<ui32>(startInfo.heroLevel[sel]);
			obj->exp = LIBRARY->heroh->reqExp(std::min<ui32>(obj->level, LIBRARY->heroh->maxSupportedLevel()));
		}
		for(size_t i=0; i<GameConstants::PRIMARY_SKILLS; i++)
			obj->pushPrimSkill(PrimarySkill(i), startInfo.primSkillLevel[sel][i]);
		obj->clearSlots();
		for(int slot = 0; slot < GameConstants::ARMY_SIZE; slot++)
			if(startInfo.selectedArmy[sel][slot].getId() != CreatureID::NONE && startInfo.selectedArmy[sel][slot].getCount() > 0)
				obj->setCreature(SlotID(slot), startInfo.selectedArmy[sel][slot].getId(), startInfo.selectedArmy[sel][slot].getCount());

		// give spellbook
		if(!obj->getArt(ArtifactPosition::SPELLBOOK) && startInfo.spellBook[sel])
			obj->putArtifact(ArtifactPosition::SPELLBOOK, map->createArtifact(ArtifactID::SPELLBOOK));
		else if(obj->getArt(ArtifactPosition::SPELLBOOK) && !startInfo.spellBook[sel])
			obj->removeArtifact(ArtifactPosition::SPELLBOOK);

		if(startInfo.ballista[sel] || startInfo.warMachines[sel])
			obj->putArtifact(ArtifactPosition::MACH1, map->createArtifact(ArtifactID::BALLISTA));
		if(startInfo.ammoCart[sel] || startInfo.warMachines[sel])
			obj->putArtifact(ArtifactPosition::MACH2, map->createArtifact(ArtifactID::AMMO_CART));
		if(startInfo.firstAidTent[sel] || startInfo.warMachines[sel])
			obj->putArtifact(ArtifactPosition::MACH3, map->createArtifact(ArtifactID::FIRST_AID_TENT));

		for(const auto & spell : startInfo.spells[sel])
			obj->addSpellToSpellbook(spell);

		for(auto & artifact : startInfo.artifacts[sel])
			if(artifact.second != ArtifactID::NONE)
				obj->putArtifact(artifact.first, map->createArtifact(artifact.second));

		for(const auto & skill : LIBRARY->skillh->getObjects()) // reset all standard skills
			obj->setSecSkillLevel(SecondarySkill(skill->getId()), MasteryLevel::NONE, ChangeValueMode::ABSOLUTE);
		for(int skillSlot = 0; skillSlot < 8; skillSlot++)
			obj->setSecSkillLevel(startInfo.secSkillLevel[sel][skillSlot].first, startInfo.secSkillLevel[sel][skillSlot].second, ChangeValueMode::ABSOLUTE);

		map->getEditManager()->insertObject(obj);
	};

	addHero(0, PlayerColor(0), int3(5, 6, 0));
	if(startInfo.selectedTown == FactionID::ANY)
		addHero(1, PlayerColor(1), int3(5, 5, 0));
	else
	{
		auto & factory = LIBRARY->objtypeh->getHandlerFor(Obj::TOWN, startInfo.selectedTown);
		auto templates = factory.getTemplates();
		auto obj = factory.create(&cb, templates.front());
		auto townObj = std::dynamic_pointer_cast<CGTownInstance>(obj);
		obj->setOwner(PlayerColor(1));
		obj->pos = int3(5, 5, 0);
		// Build all town buildings (for full town level / arrow tower damage and defensive specials),
		// omitting fortifications above the chosen fortLevel and any building that depends on them.
		std::set<BuildingID> excludedForts;
		if(startInfo.fortLevel < BattleOnlyModeStartInfo::EFortLevel::FORT)
			excludedForts.insert(BuildingID::FORT);
		if(startInfo.fortLevel < BattleOnlyModeStartInfo::EFortLevel::CITADEL)
			excludedForts.insert(BuildingID::CITADEL);
		if(startInfo.fortLevel < BattleOnlyModeStartInfo::EFortLevel::CASTLE)
			excludedForts.insert(BuildingID::CASTLE);

		const auto & townBuildings = townObj->getTown()->buildings;
		auto dependsOnExcluded = [&](BuildingID bid) -> bool
		{
			if(excludedForts.count(bid))
				return true;
			auto it = townBuildings.find(bid);
			if(it == townBuildings.end() || !it->second)
				return false;
			return !it->second->requirements.test([&](const BuildingID & req)
			{
				return !excludedForts.count(req);
			});
		};
		for(const auto & building : townObj->getTown()->getAllBuildings())
		{
			if(!dependsOnExcluded(building))
				townObj->addBuilding(building);
		}
		if(startInfo.selectedHero[1] == HeroTypeID::NONE)
		{
			for(int slot = 0; slot < GameConstants::ARMY_SIZE; slot++)
				if(startInfo.selectedArmy[1][slot].getId() != CreatureID::NONE && startInfo.selectedArmy[1][slot].getCount() > 0)
					townObj->getArmy()->setCreature(SlotID(slot), startInfo.selectedArmy[1][slot].getId(), startInfo.selectedArmy[1][slot].getCount());
		}
		else
			addHero(1, PlayerColor(1), int3(5, 5, 0));

		map->getEditManager()->insertObject(townObj);
	}

	auto path = VCMIDirs::get().userDataPath() / "Maps";
	boost::filesystem::create_directories(path);
	const std::string stem = uniqueMapStem();
	const auto fullPath = path / (stem + ".vmap");
	CMapService mapService;
	mapService.saveMap(map, fullPath);
	{
		std::lock_guard lock(writtenFilesMutex);
		writtenFiles.push_back(fullPath);
	}
	CResourceHandler::get()->updateFilteredFiles([](const std::string & mount) { return boost::algorithm::starts_with(mount, "MAPS/"); });
	return "Maps/" + stem;
}

void BattleOnlyMap::cleanup()
{
	std::lock_guard lock(writtenFilesMutex);
	for(const auto & file : writtenFiles)
	{
		boost::system::error_code ec;
		boost::filesystem::remove(file, ec);
	}
	writtenFiles.clear();
}
