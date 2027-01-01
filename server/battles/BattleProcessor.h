/*
 * BattleProcessor.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../../lib/constants/EntityIdentifiers.h"
#include "../../lib/constants/Enumerations.h"
#include "../../lib/battle/BattleSide.h"

class CGHeroInstance;
class CGTownInstance;
class CArmedInstance;
class BattleAction;
class int3;
class CBattleInfoCallback;
struct AutocombatPreferences;
struct BattleResult;
struct BattleLayout;
struct BattleStackAttacked;
struct BattleUnitsChanged;
class BattleID;

namespace battle
{
class Unit;
class CUnitState;
}

class CGameHandler;
class BattleActivity;

namespace spells
{
class Spell;
}

class BattleActionProcessor;
class BattleFlowProcessor;
class BattleResultProcessor;
class BattleInfo;

/// Main class for battle handling. Contains all public interface for battles that is accessible from outside, e.g. for CGameHandler
class BattleProcessor : boost::noncopyable
{
	friend class BattleActionProcessor;
	friend class BattleFlowProcessor;
	friend class BattleResultProcessor;

	CGameHandler * gameHandler;
	std::unique_ptr<BattleActionProcessor> actionsProcessor;
	std::unique_ptr<BattleFlowProcessor> flowProcessor;
	std::unique_ptr<BattleResultProcessor> resultProcessor;

	void updateGateState(const CBattleInfoCallback & battle);
	void engageIntoBattle(PlayerColor player);

	bool checkBattleStateChanges(const CBattleInfoCallback & battle);
	BattleID setupBattle(int3 tile, BattleSideArray<const CArmedInstance *> armies, BattleSideArray<const CGHeroInstance *> heroes, const BattleLayout & layout, const CGTownInstance *town);

	bool makeAutomaticBattleAction(const CBattleInfoCallback & battle, const BattleAction & ba);

	void setBattleResult(const CBattleInfoCallback & battle, EBattleResult resultType, BattleSide victoriusSide);

public:
	/// The battle activity, wherever it is on either belligerent's stack. One activity is
	/// shared by both sides and a player is in at most one battle, so the side that still
	/// holds it refers to the same activity. It need not be on top, e.g. a player may have
	/// paused the game mid-battle.
	BattleActivity * findBattleActivity(const CBattleInfoCallback & battle) const;
	BattleActivity & getBattleActivity(const CBattleInfoCallback & battle) const;

	explicit BattleProcessor(CGameHandler * gameHandler);
	~BattleProcessor();

	/// Starts battle with specified parameters
	void startBattle(const CArmedInstance *army1, const CArmedInstance *army2, int3 tile, const CGHeroInstance *hero1, const CGHeroInstance *hero2, const BattleLayout & layout, const CGTownInstance *town, bool restarted = false);
	/// Starts battle between two armies (which can also be heroes) at position of 2nd object
	void startBattle(const CArmedInstance *army1, const CArmedInstance *army2);
	/// Restart ongoing battle and end previous battle
	void restartBattle(const BattleID & battleID, const CArmedInstance *army1, const CArmedInstance *army2, int3 tile, const CGHeroInstance *hero1, const CGHeroInstance *hero2, const BattleLayout & layout, const CGTownInstance *town);
	void tryLearnEnemySpellsPreBattle(const BattleInfo * battle, BattleSide side);

	/// Processing of incoming battle action netpack
	bool makePlayerBattleAction(const BattleID & battleID, PlayerColor player, const BattleAction & ba);
	/// Transfers control of the side of this player to server-side AI. Returns false if player is not in this battle, or if both sides are human
	bool finishBattleWithAI(const BattleID & battleID, const PlayerColor & player, const AutocombatPreferences & preferences);
	/// Returns true if server-side AI controls the side of this player in its current battle
	bool isControlledByAI(const PlayerColor & player) const;
	/// Dispatches one battle event to the given unit
	void processBattleEventTriggers(const CBattleInfoCallback & battle, BattleEventType event, const battle::Unit * target, const battle::Unit * secondary);
	/// Dispatches SPELL_HIT to all affected units after a deliberate cast
	void spellHasHit(const CBattleInfoCallback & battle, const spells::Spell & spell, const battle::Unit * casterUnit, const std::vector<std::shared_ptr<const battle::CUnitState>> & unitsBefore);
	/// Queues UNIT_DEATH events from the given casualties
	void noteDeaths(const CBattleInfoCallback & battle, const std::vector<BattleStackAttacked> & casualties);
	/// Queues BATTLE_SETUP for units added by the given change
	void noteSpawns(const CBattleInfoCallback & battle, const BattleUnitsChanged & changes);
	/// Dispatches queued BATTLE_SETUP and UNIT_DEATH events outside a battle action
	void flushPendingEvents(const CBattleInfoCallback & battle);
	/// Kills the opposing army and resolves the current battle in player's favor
	void cheatBattleVictory(PlayerColor player);

	/// Applies results of a battle once player agrees to them
	void endBattleConfirm(const BattleID & battleID);

	template <typename Handler> void serialize(Handler &h)
	{

	}
};
