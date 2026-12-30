# Battle

Battlefield query interface. The handle scripts receive whenever they are passed a battle context — enumerate units and obstacles, test hex accessibility and shooting penalties, inspect wall state on siege maps. Read-only; mutations go through Server.

### getTacticDistance

Returns the available tactic phase distance, or 0 if the tactic phase has ended.

- returns `integer`

### getAvailableHex

Returns an empty hex next to desired location that the creature can be placed on.

- param `creature`: [`Creature`](Creature.md) — Creature template whose footprint is being placed.
- param `side`: [`BattleSide`](BattleSide.md) — Side whose deployment area to search.
- param `hex`: [`BattleHex?`](BattleHex.md) — Preferred origin hex; nil falls back to a side-appropriate default.

- returns [`BattleHex`](BattleHex.md) — Empty hex closest to the desired location that fits the creature, or INVALID if none.

### getUnitsIf

Returns all units for which the predicate returns true.

- param `predicate`: `fun(u: Unit): boolean` — Selector — called for each unit on the battlefield; unit is kept when it returns true.

- returns [`Unit[]`](Unit.md) — Units for which the predicate returned true.

### isAccessibleForUnit

True if the given hex is reachable by the given unit either on current turn or on any future turns.

- param `unit`: [`Unit`](Unit.md) — Unit whose movement model is consulted.
- param `hex`: [`BattleHex`](BattleHex.md) — Hex to test for reachability.

- returns `boolean`

### isAccessibleForNewUnit

True if a unit of the given creature could be placed on the given hex. Use before summoning a unit; unlike `isAccessibleForUnit` it needs no existing unit to ask about.

- param `hex`: [`BattleHex`](BattleHex.md) — Hex the unit would be placed on. For a double-wide creature this is its front hex.
- param `creature`: [`Creature`](Creature.md) — Creature that would be placed there.
- param `side`: [`BattleSide`](BattleSide.md) — Battle side the unit would belong to, which decides where its second hex goes.

- returns `boolean`

### canAddUnit

False if the side has reached the `combat.maxUnitsPerSide` limit. Check before summoning or cloning a unit.

- param `side`: [`BattleSide`](BattleSide.md) — Battle side that would receive the new unit.

- returns `boolean`

### getFieldWidth

Returns the number of hex columns on the battlefield, including the two edge columns that units cannot stand on.

- returns `integer`

### hasPenaltyOnLine

True if a ranged attack along this line crosses a wall or moat (per the flags).

- param `from`: [`BattleHex`](BattleHex.md) — Origin hex of the ranged attack.
- param `dest`: [`BattleHex`](BattleHex.md) — Target hex of the ranged attack.
- param `checkWall`: `boolean` — Pass true to count crossing a wall as a penalty source.
- param `checkMoat`: `boolean` — Pass true to count crossing a moat as a penalty source.

- returns `boolean`

### isMeleeAttackPossible

True if the attacker stands where it could hit the defender in melee. False for units that an area attack reached without being adjacent to them, such as a dragon breath's second target.

- param `attacker`: [`Unit`](Unit.md) — Unit that would strike.
- param `defender`: [`Unit`](Unit.md) — Unit that would be struck.
- param `attackerHex`: [`BattleHex?`](BattleHex.md) — Position the attacker would strike from, or nil for its current one.

- returns `boolean`

### hasDistancePenalty

True if the shooter is too far from the target for a full-strength shot. Optionally, perform calculation assuming that units are at specified positions instead of their current ones.

- param `shooter`: [`Unit`](Unit.md) — Unit making the ranged attack.
- param `target`: [`Unit`](Unit.md) — Unit being shot at.
- param `shooterHex`: [`BattleHex?`](BattleHex.md) — Hex to shoot from; nil uses where the shooter stands.
- param `targetHex`: [`BattleHex?`](BattleHex.md) — Hex to shoot at; nil uses where the target stands.

- returns `boolean`

### hasWallPenalty

True if a town wall stands between the shooter and the target. Optionally, perform calculation assuming that units are at specified positions instead of their current ones.

- param `shooter`: [`Unit`](Unit.md) — Unit making the ranged attack.
- param `target`: [`Unit`](Unit.md) — Unit being shot at.
- param `shooterHex`: [`BattleHex?`](BattleHex.md) — Hex to shoot from; nil uses where the shooter stands.
- param `targetHex`: [`BattleHex?`](BattleHex.md) — Hex to shoot at; nil uses where the target stands.

- returns `boolean`

### isToReverse

True if the attacker would have to turn around to strike the defender. Optionally, perform calculation assuming that units are at specified positions instead of their current ones.

- param `attacker`: [`Unit`](Unit.md) — Unit that would strike.
- param `defender`: [`Unit`](Unit.md) — Unit that would be struck.
- param `attackerHex`: [`BattleHex?`](BattleHex.md) — Hex to strike from; nil uses where the attacker stands.
- param `defenderHex`: [`BattleHex?`](BattleHex.md) — Hex to strike at; nil uses where the defender stands.

- returns `boolean`

### getDefendedTown

Returns the town being defended in this battle.

- returns [`TownInstance`](TownInstance.md) — The besieged town, or nil when the battle is no siege.

### getUnitByPos

Returns the unit covering the given hex, or nil.

- param `hex`: [`BattleHex`](BattleHex.md) — Hex to inspect for a unit.
- param `onlyAlive`: `boolean` — Pass true to skip dead-but-resurrectable stacks.

- returns [`Unit`](Unit.md)

### getUnitByID

Returns the unit with the ID, dead or alive, or nil if the battle has none.

- param `id`: `integer` — Unit ID, as Unit:unitID returns it.

- returns [`Unit`](Unit.md)

### getUnitController

Returns the player currently controlling the unit. Unlike Unit:getOwner, this accounts for Hypnotize, which hands a unit over to the opposing player.

- param `unit`: [`Unit`](Unit.md) — Unit whose controller is queried.

- returns `integer`

### isHostile

True if the actor treats the target as an enemy. Accounts for Hypnotize: a hypnotized unit fights its own army, which still counts it as one of their own.

- param `actor`: [`Unit`](Unit.md) — Unit that acts, e.g. attacks or casts a spell.
- param `target`: [`Unit`](Unit.md) — Unit the action is aimed at.

- returns `boolean`

### getAllObstacles

Returns all obstacles on the battlefield, including ones hidden from the caller.

- returns [`Obstacle[]`](Obstacle.md)

### getObstaclesOnPos

Returns the obstacles on the given hex, including ones hidden from the caller.

- param `hex`: [`BattleHex`](BattleHex.md) — Hex whose obstacles are queried.
- param `onlyBlocking`: `boolean` — Pass true to limit results to obstacles that block movement.

- returns [`Obstacle[]`](Obstacle.md)

### hasFortifications

True if the battle is a siege with fortifications present.

- returns `boolean`

### hasMoat

True if the battlefield has a moat.

- returns `boolean`

### hasNativeStack

True if the given side has at least one native-terrain stack.

- param `side`: [`BattleSide`](BattleSide.md) — Battle side to inspect (attacker or defender).

- returns `boolean`

### getAllPossibleHexes

Returns every valid battlefield hex.

- returns [`BattleHexArray`](BattleHexArray.md)

### getWallState

Returns the number of hitpoints that the given wall section has left, or nil if the town has no such section. Section with no hitpoints left has been destroyed.

- param `part`: [`WallPart`](WallPart.md) — Wall section to query.

- returns `integer?`

### isWallPartAttackable

True if the given wall section can be targeted by an attack.

- param `part`: [`WallPart`](WallPart.md) — Wall section to test.

- returns `boolean`

### wallPartToBattleHex

Returns the battle hex corresponding to the given wall section.

- param `part`: [`WallPart`](WallPart.md) — Wall section to look up.

- returns [`BattleHex`](BattleHex.md)

### hexToWallPart

Returns the wall section corresponding to the given battle hex.

- param `hex`: [`BattleHex`](BattleHex.md) — Hex to look up.

- returns [`WallPart`](WallPart.md)

### getTowerShooterHex

Returns the hex used by the tower shooter for the given wall section.

- param `part`: [`WallPart`](WallPart.md) — Wall section whose tower-shooter hex is queried.

- returns [`BattleHex`](BattleHex.md)

### getAttackableWallParts

Returns the hexes of the wall sections that can be targeted by an attack.

- returns [`BattleHexArray`](BattleHexArray.md)

### toWhichHexMove

Returns the position of a unit that moves onto the hex. A two-hex unit may stand with its front or back on it.

- param `unit`: [`Unit`](Unit.md) — Unit that moves.
- param `hex`: [`BattleHex`](BattleHex.md) — Hex the unit is to move to.

- returns [`BattleHex`](BattleHex.md) — Position the unit stands at after moving onto the hex, or an invalid hex if it can not reach it.

### canShoot

True if the unit can shoot now: it is a shooter with shots left and no enemy next to it. With a hex given, the hex must also hold a living vulnerable enemy, unless the unit can target empty hexes.

- param `shooter`: [`Unit`](Unit.md) — Unit that would shoot.
- param `hex`: [`BattleHex?`](BattleHex.md) — Hex to shoot at, or nil to ask whether the unit can shoot at all.

- returns `boolean`

### canTargetEmptyHex

True if the shots of the unit are area attacks that can be aimed at an empty hex.

- param `shooter`: [`Unit`](Unit.md) — Unit that would shoot.

- returns `boolean`

### hasShootingPenalty

True if a shot of the unit at the hex has a distance or wall penalty.

- param `shooter`: [`Unit`](Unit.md) — Unit that would shoot.
- param `hex`: [`BattleHex`](BattleHex.md) — Hex to shoot at.

- returns `boolean`

### estimateAttack

Estimates the damage of one attack, and of the retaliation to it.

- param `attacker`: [`Unit`](Unit.md) — Unit that attacks.
- param `defender`: [`Unit`](Unit.md) — Unit that is attacked.
- param `attackerHex`: [`BattleHex?`](BattleHex.md) — Hex the attacker strikes from, or nil for its position. A melee attacker that moves there first deals the damage of the distance it moves.
- param `ranged`: `boolean` — True for a shot, false for a melee strike.
- param `withRetaliation`: `boolean` — True to also estimate the retaliation.

- returns [`AttackEstimation`](AttackEstimation.md) — Estimated outcome of the attack, with at most every creature of the defender killed, and of the retaliation.

### estimateSpellLikeAttack

Estimates the damage of an area shot aimed at a hex.

- param `shooter`: [`Unit`](Unit.md) — Unit whose shot is an area attack.
- param `spell`: [`Spell`](Spell.md) — Spell of the area attack.
- param `hex`: [`BattleHex`](BattleHex.md) — Hex the shot is aimed at.

- returns [`DamageEstimation`](DamageEstimation.md) — Estimated outcome of the shot, summed over the units it hits.

### getSpellArea

Returns what a spell of the unit aimed at the hex covers, for a preview.

- param `caster`: [`Unit`](Unit.md) — Unit that casts the spell.
- param `spell`: [`Spell`](Spell.md) — Spell to cast.
- param `mode`: [`SpellMode`](SpellMode.md) — Way the spell is cast, from `ENUM.SpellMode`.
- param `level`: `integer` — Mastery level of the spell.
- param `hex`: [`BattleHex`](BattleHex.md) — Hex the spell is aimed at.

- returns [`SpellArea`](SpellArea.md) — Hexes and units of the spell aimed at the hex.

### isLongWeaponAttack

True if the attacker could strike the defender from the position over one free hex between them.

- param `attacker`: [`Unit`](Unit.md) — Unit with a LONG_WEAPON bonus that would strike.
- param `defender`: [`Unit`](Unit.md) — Unit that would be struck.
- param `attackerHex`: [`BattleHex`](BattleHex.md) — Position the attacker would strike from.

- returns `boolean`

### getMeleeApproaches

Returns the hexes next to the hex that the unit can stop at to strike it, with the side of the hex each one is on.

- param `unit`: [`Unit`](Unit.md) — Unit that would attack.
- param `hex`: [`BattleHex`](BattleHex.md) — Hex of the unit to attack.

- returns [`ActionApproach[]`](ActionApproach.md) — Approaches the unit can reach this turn, at most one per direction.

### getLongWeaponApproaches

Returns the hexes the unit can stop at to strike the hex over one free hex, with the side of the hex each one is on. In each direction, the unit's own position is preferred when it can strike from there.

- param `unit`: [`Unit`](Unit.md) — Unit with a LONG_WEAPON bonus that would attack.
- param `hex`: [`BattleHex`](BattleHex.md) — Hex of the unit to attack.

- returns [`ActionApproach[]`](ActionApproach.md) — Approaches the unit can reach this turn, at most one per direction.

### getAttackedUnits

Returns the units that a melee attack strikes, such as by breath or by an attack on all adjacent units, as the server picks them.

- param `attacker`: [`Unit`](Unit.md) — Unit that would attack.
- param `targetHex`: [`BattleHex`](BattleHex.md) — Hex of the unit to attack.
- param `attackerHex`: [`BattleHex`](BattleHex.md) — Position the attacker would strike from.

- returns [`Unit[]`](Unit.md) — Units that the melee attack strikes, which may include the unit on the target hex.

### canAttackUnit

True if the attacker may attack the defender, which is a living vulnerable unit of the other side. Distance is not checked.

- param `attacker`: [`Unit`](Unit.md) — Unit that would attack.
- param `defender`: [`Unit`](Unit.md) — Unit that would be attacked.

- returns `boolean`

### isReachable

True if the unit can reach the position this turn.

- param `unit`: [`Unit`](Unit.md) — Unit that would move.
- param `hex`: [`BattleHex`](BattleHex.md) — Position to reach.

- returns `boolean`

### getPath

Returns the path of the unit from its position to another one, in reverse order.

- param `unit`: [`Unit`](Unit.md) — Unit that would move.
- param `to`: [`BattleHex`](BattleHex.md) — Position the path ends at.

- returns [`BattleHexArray`](BattleHexArray.md) — Positions of the path, starting at `to` and ending next to the position of the unit. Empty if there is no path.

### hasHero

True if the given side has a hero.

- param `side`: [`BattleSide`](BattleSide.md) — Battle side to inspect.

- returns `boolean`

### getFirstAidHealValue

Returns the health that first aid of the healer restores to the target.

- param `healer`: [`Unit`](Unit.md) — Unit that applies first aid. The skills of the hero of its army raise the value.
- param `target`: [`Unit`](Unit.md) — Unit that would be healed.

- returns `integer`

### canCastAt

True if the unit can cast the spell at the target. Also true for units immune to the spell, on which it has no effect.

- param `caster`: [`Unit`](Unit.md) — Unit that would cast the spell.
- param `spell`: [`Spell`](Spell.md) — Spell to check.
- param `mode`: [`SpellMode`](SpellMode.md) — Way the spell would be cast, from `ENUM.SpellMode`.
- param `target`: `Destination[]` — Destinations the spell would be aimed at.
- param `problem`: [`SpellProblem`](SpellProblem.md) — Receives the reason when the spell can not be cast, or nil.

- returns `boolean`

### isReceptive

True if the spell cast by the unit would affect the given unit.

- param `caster`: [`Unit`](Unit.md) — Unit that would cast the spell.
- param `spell`: [`Spell`](Spell.md) — Spell to check.
- param `mode`: [`SpellMode`](SpellMode.md) — Way the spell would be cast, from `ENUM.SpellMode`.
- param `unit`: [`Unit`](Unit.md) — Unit that would be affected.

- returns `boolean`
