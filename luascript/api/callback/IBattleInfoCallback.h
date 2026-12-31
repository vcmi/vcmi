/*
 * IBattleInfoCallback.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#pragma once

#include <vcmi/scripting/Service.h>
#include "../../../lib/battle/IBattleInfoCallback.h"
#include "../../../lib/battle/Destination.h"

#include "../../LuaWrapper.h"
#include "../MethodRegistrar.h"

struct CObstacleInstance;
class CBattleInfoCallback;
class CGTownInstance;
class Creature;

namespace spells
{
class Problem;
class Spell;
enum class Mode;
}

namespace scripting::api
{

struct ActionApproachPayload;
struct AttackEstimationPayload;
struct DamageEstimationPayload;
struct SpellAreaPayload;

class IBattleInfoCallbackProxy : public RawPointerWrapper<const IBattleInfoCallback, IBattleInfoCallbackProxy>
{
public:
	static constexpr std::string_view luaName = "Battle";
	static constexpr std::string_view luaDescription =
		"Battlefield query interface. The handle scripts receive whenever they are passed a "
		"battle context — enumerate units and obstacles, test hex accessibility and shooting "
		"penalties, inspect wall state on siege maps. Read-only; mutations go through Server.";

	static void registerMethods(MethodRegistrar & R);

	static int getAvailableHex(lua_State * L);
	static int getUnitsIf(lua_State * L);
	static bool isAccessibleForUnit(const IBattleInfoCallback & object, const battle::Unit & unit, BattleHex hex);
	static bool isAccessibleForNewUnit(const IBattleInfoCallback & object, BattleHex hex, const Creature & creature, BattleSide side);
	static bool canAddUnit(const IBattleInfoCallback & object, BattleSide side);
	static int getFieldWidth(const IBattleInfoCallback & object);
	static bool hasPenaltyOnLine(const IBattleInfoCallback & object, BattleHex from, BattleHex dest, bool checkWall, bool checkMoat);
	static bool isMeleeAttackPossible(const IBattleInfoCallback & object, const battle::Unit & attacker, const battle::Unit & defender, std::optional<BattleHex> attackerHex);
	static bool isLongWeaponAttack(const IBattleInfoCallback & object, const battle::Unit & attacker, const battle::Unit & defender, BattleHex attackerHex);
	static std::vector<ActionApproachPayload> getMeleeApproaches(const IBattleInfoCallback & object, const battle::Unit & unit, BattleHex hex);
	static std::vector<ActionApproachPayload> getLongWeaponApproaches(const IBattleInfoCallback & object, const battle::Unit & unit, BattleHex hex);
	static std::vector<const battle::Unit *> getAttackedUnits(const IBattleInfoCallback & object, const battle::Unit & attacker, BattleHex targetHex, BattleHex attackerHex);
	static bool canAttackUnit(const IBattleInfoCallback & object, const battle::Unit & attacker, const battle::Unit & defender);
	static bool isReachable(const IBattleInfoCallback & object, const battle::Unit & unit, BattleHex hex);
	static BattleHexArray getPath(const IBattleInfoCallback & object, const battle::Unit & unit, BattleHex to);
	static bool hasDistancePenalty(const IBattleInfoCallback & object, const battle::Unit & shooter, const battle::Unit & target, std::optional<BattleHex> shooterHex, std::optional<BattleHex> targetHex);
	static bool hasWallPenalty(const IBattleInfoCallback & object, const battle::Unit & shooter, const battle::Unit & target, std::optional<BattleHex> shooterHex, std::optional<BattleHex> targetHex);
	static const CGTownInstance * getDefendedTown(const IBattleInfoCallback & object);
	static bool isToReverse(const IBattleInfoCallback & object, const battle::Unit & attacker, const battle::Unit & defender, std::optional<BattleHex> attackerHex, std::optional<BattleHex> defenderHex);
	static const battle::Unit * getUnitByPos(const IBattleInfoCallback & object, BattleHex hex, bool onlyAlive);
	static const battle::Unit * getUnitByID(const IBattleInfoCallback & object, uint32_t id);
	static PlayerColor getUnitController(const IBattleInfoCallback & object, const battle::Unit & unit);
	static bool isHostile(const IBattleInfoCallback & object, const battle::Unit & actor, const battle::Unit & target);
	static std::vector<std::shared_ptr<const CObstacleInstance>> getAllObstacles(const IBattleInfoCallback & object);
	static std::vector<std::shared_ptr<const CObstacleInstance>> getObstaclesOnPos(const IBattleInfoCallback & object, BattleHex hex, bool onlyBlocking);
	static bool hasFortifications(const IBattleInfoCallback & object);
	static bool hasMoat(const IBattleInfoCallback & object);
	static bool hasNativeStack(const IBattleInfoCallback & object, BattleSide side);
	static BattleHexArray getAllPossibleHexes(const IBattleInfoCallback & object);
	static std::optional<int> getWallState(const IBattleInfoCallback & object, EWallPart part);
	static bool isWallPartAttackable(const IBattleInfoCallback & object, EWallPart part);
	static BattleHex wallPartToBattleHex(const IBattleInfoCallback & object, EWallPart part);
	static EWallPart hexToWallPart(const IBattleInfoCallback & object, BattleHex hex);
	static BattleHex getTowerShooterHex(const IBattleInfoCallback & object, EWallPart part);
	static BattleHexArray getAttackableWallParts(const IBattleInfoCallback & object);
	static bool hasHero(const IBattleInfoCallback & object, BattleSide side);
	static BattleHex toWhichHexMove(const IBattleInfoCallback & object, const battle::Unit & unit, BattleHex hex);
	static bool canShoot(const IBattleInfoCallback & object, const battle::Unit & shooter, std::optional<BattleHex> hex);
	static bool canTargetEmptyHex(const IBattleInfoCallback & object, const battle::Unit & shooter);
	static bool hasShootingPenalty(const IBattleInfoCallback & object, const battle::Unit & shooter, BattleHex hex);
	static AttackEstimationPayload estimateAttack(const IBattleInfoCallback & object, const battle::Unit & attacker, const battle::Unit & defender, std::optional<BattleHex> attackerHex, bool ranged, bool withRetaliation);
	static DamageEstimationPayload estimateSpellLikeAttack(const IBattleInfoCallback & object, const battle::Unit & shooter, const spells::Spell & spell, BattleHex hex);
	static SpellAreaPayload getSpellArea(const IBattleInfoCallback & object, const battle::Unit & caster, const spells::Spell & spell, spells::Mode mode, int level, BattleHex hex);
	static int64_t getFirstAidHealValue(const IBattleInfoCallback & object, const battle::Unit & healer, const battle::Unit & target);
	static bool canCastAt(const IBattleInfoCallback & object, const battle::Unit & caster, const spells::Spell & spell, spells::Mode mode, const std::vector<battle::Destination> & target, spells::Problem * problem);
	static bool isReceptive(const IBattleInfoCallback & object, const battle::Unit & caster, const spells::Spell & spell, spells::Mode mode, const battle::Unit & unit);
};

}
