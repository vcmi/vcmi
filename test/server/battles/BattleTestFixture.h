/*
 * BattleTestFixture.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "mock/TinyMapGameTest.h"

#include "../../../server/IGameServer.h"
// every scenario reads the units it placed and the battle they are in, so the fixture brings both
#include "../../../lib/CStack.h"
#include "../../../lib/battle/BattleInfo.h"
#include "../../../lib/battle/BattleHex.h"
#include "../../../lib/battle/Destination.h"
#include "../../../lib/constants/EntityIdentifiers.h"
#include "../../../lib/networkPacks/PacksForClientBattle.h"

class ServerBattleAI;
class BattleAction;
class CArmedInstance;
class CGHeroInstance;
class CGTownInstance;
class MetaString;
struct ActionContext;
struct ActionOption;
struct ActionPreview;
struct SpellCreatedObstacle;
class CGameHandler;

/// Everything one spell cast produced, as the clients see it.
struct RecordedCast
{
	BattleSpellCast announcement;
	int64_t damage = 0;
	uint32_t killed = 0;
	std::vector<std::string> logLines;
};

/// Applies everything the game handler emits straight to the game state, which is the whole of
/// "being a server" that a battle needs, and keeps the packs that describe what happened.
class RecordingGameServer : public IGameServer
{
public:
	std::shared_ptr<CGameState> gameState;
	std::vector<RecordedCast> casts;
	std::vector<CatapultAttack> catapultAttacks;
	std::vector<BattleResult> battleResults;
	/// Runs AI of battles, absent unless created by a test
	std::shared_ptr<ServerBattleAI> battleAI;

	void setState(EServerState value) override { state = value; }
	EServerState getState() const override { return state; }
	bool isPlayerHost(const PlayerColor &) const override { return true; }
	bool hasPlayerAt(PlayerColor, GameConnectionID) const override { return true; }
	bool hasBothPlayersAtSameConnection(PlayerColor, PlayerColor) const override { return true; }
	void sendPack(CPackForClient &, GameConnectionID) override {}
	bool canSaveGame() const override { return false; }
	void applyPack(CPackForClient & pack) override;

	/// Casts of one spell, in the order they happened.
	std::vector<RecordedCast> castsOf(const SpellID & spell) const;

private:
	EServerState state = EServerState::GAMEPLAY;
	bool recording = false;

	void record(CPackForClient & pack);
};

/// A real game with two heroes and a battle between them, which is what tests of server-side
/// battle abilities need before they can do anything at all. Everything that could scale damage
/// on its own is stripped from both heroes, so a scenario measures only what it sets up.
class BattleTestFixture : public TinyMapGameTest
{
public:
	/// Free hexes in the middle of the field, away from the armies placed by the layout.
	static constexpr int leftHex = 5 * GameConstants::BFIELD_WIDTH + 7;
	static constexpr int rightHex = leftHex + 1;

	/// Fixes every roll of the battle, so that a failure can be reproduced.
	static constexpr int seed = 1337;

	void TearDown() override;

	/// Two heroes with a token army each, so that a battle between them is valid.
	void startGame();
	/// Sand is native to no faction, so by default no unit gets the native terrain bonus
	void startBattle(TerrainId terrain = ETerrainId::SAND);
	/// Same as startBattle, but the defender is a town with a fort and no hero, so the battlefield has walls.
	void startSiege();
	/// Ends the tactics phase, which fires the battle-start triggers and activates the first
	/// stack. Call once every unit a scenario needs is on the field.
	void beginCombat();

	BattleInfo * battle() const;

	/// Adds a stack and fails the test if placement fails
	CStack * addStack(BattleSide side, const CreatureID & creature, const BattleHex & position, int32_t count);
	void giveArtifact(const CGHeroInstance * hero, ArtifactID artifact, ArtifactPosition position);

	/// Applies a hero spell without creating a battle action
	bool castOn(const CGHeroInstance * hero, SpellID spellID, const CStack * target) const;
	/// Executes a hero spell battle action during an allied unit turn
	bool castAsHero(const CGHeroInstance * hero, const SpellID & spellID, const battle::Target & target);
	bool castAsHero(const CGHeroInstance * hero, const SpellID & spellID, const CStack * target);

	/// Melee attack of the given stack against whatever stands on `targetHex`.
	bool attack(const CStack * attacker, const BattleHex & targetHex);
	/// Moves the attacker to `fromHex` before attacking `targetHex`, with the attack option that clicking the target from there selects
	bool attackFrom(const CStack * attacker, const BattleHex & targetHex, const BattleHex & fromHex);
	/// Moves the stack to `destination`
	bool move(const CStack * stack, const BattleHex & destination);
	/// Executes a defend action
	bool defend(const CStack * stack);
	/// Sets the clone state used by clone-specific abilities
	void makeClone(CStack * stack);
	/// Executes a creature spell action; an invalid hex creates an empty target
	bool castAsUnit(const CStack * caster, const SpellID & spellID, const BattleHex & targetHex = BattleHex());
	/// Submits the action as the player controlling its stack, or of its side, making the stack it names the active one.
	bool act(const BattleAction & action);

	/// Options the client offers for the unit, which becomes the active one
	std::vector<ActionOption> optionsOf(const CStack * unit) const;
	/// Option of the given action type, failing the test if there is none
	ActionOption optionOf(const CStack * unit, BattleActionID actionType) const;
	bool isLegal(const ActionOption & option, const ActionContext & context) const;
	ActionPreview preview(const ActionOption & option, const ActionContext & context) const;
	/// Preview of the unit's option of the given action type on the hovered hex
	ActionPreview previewOf(const CStack * unit, BattleActionID actionType, const BattleHex & hex) const;

	/// Hidden quicksand of the defender, which stops a unit that walks into it.
	void addQuicksand(const BattleHex & hex);
	/// Castle moat, which stops a unit that walks into it and damages a unit that acts inside it.
	void addMoat(const BattleHex & hex);
	void addForceField(const BattleHex & hex);

	/// Takes health from the stack, killing it when the damage covers all it has.
	void injure(const CStack * stack, int64_t damage);
	/// Gives the hero a spellbook, the spell, and mana to cast it.
	void teachSpell(CGHeroInstance * hero, SpellID spell);
	/// Sets every magic school of the hero to `level`
	static void setMagicMastery(CGHeroInstance * hero, int level);
	/// Lets the unit cast `spell` once, at the given level, through `ability` - SPELLCASTER or ADJACENT_SPELLCASTER.
	static void grantSpell(CStack * unit, BonusType ability, SpellID spell, int level);
	/// Waits out the current round with every unit defending, leaving the battle in the next one.
	void endRound();

	/// Removes the stack's ability to retaliate, which would otherwise injure the attacker and
	/// shrink the attacking stack that most of these abilities scale with.
	static void blockRetaliation(CStack * stack);
	/// Collapses the stack's damage range onto its maximum, the way Bless does. Granted directly
	/// rather than cast, because some of the creatures that need it are undead and refuse the spell.
	static void forceMaximumDamage(CStack * stack);
	/// Hands the stack over to the opposing player, the way Hypnotize does
	static void hypnotize(CStack * stack);

	/// Text IDs that the text is made of, in order. Lets a test check a text without depending on the language of the game
	static std::vector<std::string> textIDsOf(const MetaString & text);
	/// Numbers that the text shows, in order
	static std::vector<int64_t> numbersOf(const MetaString & text);
	/// Text ID of the plural name of the creature
	static std::string pluralNameOf(CreatureID creature);

	/// Resolves a mod entity by its full identifier, for example `vcmi-test:testSoulStealer`
	static CreatureID creatureByName(const std::string & name);
	static SpellID spellByName(const std::string & name);
	static SecondarySkill skillByName(const std::string & name);
	static ScriptID scriptByName(const std::string & name);

	/// Shared rather than unique so that tests need not see the definition of the game handler
	/// only in order to destroy one.
	std::shared_ptr<CGameHandler> gameHandler;
	RecordingGameServer server;

	/// Hero of the side that starts on the left of the battlefield, and its opponent.
	CGHeroInstance * attackerSideHero = nullptr;
	CGHeroInstance * defenderSideHero = nullptr;

protected:
	/// A battle runs real game logic, which the mocked services cannot answer.
	const Services * gameServices() override;

private:
	static void makeNeutral(CGHeroInstance * hero);
	void setupBattle(BattleSideArray<const CGHeroInstance *> heroes, BattleSideArray<const CArmedInstance *> armies, const CGTownInstance * town, TerrainId terrain);
	void addObstacle(SpellCreatedObstacle & obstacle);
};
