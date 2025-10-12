# Bonus Types

The bonuses were grouped according to their original purpose. The bonus system allows them to propagate freely between the nodes, however they may not be recognized properly beyond the scope of original use.

## General-purpose bonuses

### NONE

Bonus placeholder that gives no effect

### MORALE

Changes morale of affected units

- val: change in morale, eg. 1, -2

### LUCK

Changes luck of affected units

- val: change in luck

### MAGIC_SCHOOL_SKILL

Changes mastery level of spells of affected heroes and units. Examples are magic plains terrain and magic school secondary skills

- subtype: school of magic
- val: level
- addInfo: optional, `true` - also affects spells cast by creature abilities (like Magic Plains)

### ON_COMBAT_EVENT

DEPRECATED. Use [BATTLE_EVENT_TRIGGER](#battle_event_trigger) instead, which handles the same events through a [battle event script](../Lua/Battle_Event_Scripts.md) and is not limited to the two predefined actions below. Existing content declaring this bonus keeps working.

Allows to execute an action when specific event happens with affected unit

Subtypes:

- combatEventBeforeAttack: executed before unit attack another unit
- combatEventAfterAttack: executed after unit attack another unit
- combatEventBeforeAttacked: executed before unit is attacked by another unit
- combatEventAfterAttacked: executed after unit is attacked by another unit
- combatEventWait: executed when unit waits
- combatEventDefend: executed when unit defends
- combatEventBeforeMove: executed before unit starts movement
- combatEventAfterMove: executed after unit ends movement
- combatEventCast: executed after unit casts a spell

Bonus action:

- `targetEnemy`: if set to true, bonus will be added to opponent unit, if exists
- `bonus`: bonus to give. See bonus format. WARNING: make sure to correctly set bonus duration of such bonus

Spell action:

- `targetEnemy`: if set to true, spell will be casts on opponent unit, if exists
- `spell`: identifier of spell to cast
- `mastery`: mastery level with which to cast the spell

Example:

```json
{
	"type" : "ON_COMBAT_EVENT",
	"subtype" : "combatEventDefend",
	"addInfo" : {
		"effect" : [
			{
				"action" : "bonus"
				"targetEnemy" : false,
				"bonus" : {
					"type" : "STACKS_SPEED",
					"val" : -1,
					"duration" : "N_TURNS",
					"turns" : 1
				}				
			},
			{
				"action" : "spell",
				"spell" : "bless",
				"mastery" : 0,
				"targetEnemy" : false
			}
		]
	}
}
```

### BATTLE_EVENT_TRIGGER

Assigns a [battle event script](../Lua/Battle_Event_Scripts.md) to affected units.

The subtype selects a script, not an event. Matching handlers execute for all supported events, including battle and round starts unsupported by [ON_COMBAT_EVENT](#on_combat_event).

- subtype: battle event script identifier
- val: script-defined ability value
- addInfo: optional json object used to initialize the script. Values are read-only; persistent state requires a separate bonus.

When several scripts handle the same event, their `priority` fields determine execution order.

Example:

```json
{
	"type" : "BATTLE_EVENT_TRIGGER",
	"subtype" : "spikes",
	"val" : 10,
	"addInfo" : {
		"poison" : true
	}
}
```

## Player bonuses

Intended to be setup as global effect, AI cheat etc.

### RESOURCES_CONSTANT_BOOST

Bonus that does not account for propagation and gives specific amount of extra resources per day

- subtype: resource identifier
- val: - resource amount

### RESOURCES_TOWN_MULTIPLYING_BOOST

Bonus that does not account for propagation and gives extra resources per day with amount multiplied by number of owned towns

- subtype: resource identifier
- val: - base resource amount to be multiplied times number of owned towns

## Hero bonuses

### MOVEMENT

Increases amount of movement points available to affected hero on new turn

- subtype:
  - heroMovementLand: only land movement will be affected
  - heroMovementSea: only sea movement will be affected
- val: number of movement points (100 points for a tile)

### WATER_WALKING

Allows movement over water for affected heroes

- val: Penalty to movement, in percent (Basic Water Walk - 40, Advanced Water Walk - 20)

### FLYING_MOVEMENT

Allows flying movement for affected heroes

- val: Penalty to movement, in percent

### NO_TERRAIN_PENALTY

Eliminates terrain penalty on certain terrain types for affected heroes (Nomads ability), same as having army native to that terrain.

- subtype: type of terrain, eg `sand`. If not set, affects all terrains

### TERRAIN_NATIVE

Affected units will view any terrain as native. This means army containing these creature will have no movement penalty, and will be able to see Mines and Quick Sand in battle.

### PRIMARY_SKILL

Changes selected primary skill for affected heroes and units

- subtype: primary skill
- addInfo: 1 - only for melee attacks, 2 - only for ranged attacks

### SIGHT_RADIUS

Reveal area of fog of war around affected heroes when hero is recruited or moves

- val: radius in tiles

### DARKNESS

On each turn, hides area in fog of war around affected objects for all players other than town owner. Areas within scouting range of owned objects are not affected

NOTE: when used by heroes, effect would still activate only on new turn, and not on every hero movement

- val: radius in tiles
- addInfo: optional, activation period (e.g. 7 = weekly, 28 = monthly)

### FULL_MAP_SCOUTING

On each turn, reveals entire map for owner of the bonus

- addInfo: optional, activation period (e.g. 7 = weekly, 28 = monthly)

### FULL_MAP_DARKNESS

On each turn, hides entire map in fog of war for all players other than town owner. Areas within scouting range of owned objects are not affected

- addInfo: optional, activation period (e.g. 7 = weekly, 28 = monthly)

### MANA_REGENERATION

Restores specific amount of mana points for affected heroes on new turn

- val: amount of spell points to restore

### MANA_PERCENTAGE_REGENERATION

Restores specific percentage of mana pool for affected heroes on new turn. If hero has both MANA_REGENERATION and MANA_PERCENTAGE_REGENERATION, only bonus that gives more mana points will be active

- val: percentage of spell points to restore

### SKELETON_TRANSFORMER_TARGET

Unit affected by this bonus will be transformed into creature other than Skeleton when placed into Skeleton Transformer

- subtype: type of creature to which this unit should be converted

### ALIGNMENT_MIX

Allows mixing of creatures of different factions in affected armies without penalty to morale. All mixable alignments count as a single one, so such army also receives the morale bonus for troops of one alignment

- subtype: alignment that can be mixed - `alignmentGood`, `alignmentEvil`, `alignmentNeutral` or `alignmentNone`. Factions that declare `none` as their alignment, such as neutral creatures, belong to `alignmentNone`

Use one bonus per alignment that should be mixable. Angelic Alliance uses `alignmentGood` and `alignmentNeutral`, Temple of Loyalty uses all four.

Replaces `NONEVIL_ALIGNMENT_MIX`, which is deprecated but still supported and acts as `alignmentGood` plus `alignmentNeutral`.

### SURRENDER_DISCOUNT

Changes surrender cost for affected heroes

- val: decrease in cost, in percentage

### IMPROVED_NECROMANCY

Bonus allows the hero to raise specific creatures from corpses after battle.

If the hero has multiple bonuses of the same type, the game will select the unit with the higher level. If the units have the same level, the game will select the unit with the higher market value (the total cost of the unit in gold, including converted resources).

If the hero has no free space for the target creature but has space for its upgrade (including subsequent upgrades), the upgraded unit will be raised instead at a rate of two-thirds.

- subtype: creature raised
- val: Necromancer power
- addInfo: Requried total level of Necromancer power for this bonus to be active (val of all bonuses of this type)

Example (from Cloak Of The Undead King):

```json
{
    "type" : "IMPROVED_NECROMANCY",
    "subtype" : "creature.walkingDead",
    "addInfo" : 1, // requires 1 val of IMPROVED_NECROMANCY from other source, e.g. skill
    "val" : 0 // does not provides levels of necromancer power on its own
}
```

### LEARN_BATTLE_SPELL_CHANCE

Determines chance for affected heroes to learn spell cast by enemy hero after battle

- val: chance to learn spell, percentage

### LEARN_BATTLE_SPELL_LEVEL_LIMIT

Allows affected heroes to learn spell cast by enemy hero after battle

- val: maximal level of spell that can be learned

### LEARN_BATTLE_SPELL_CHANCE_PRE_BATTLE

Determines chance for affected heroes to learn spells from enemy hero spellbook at battle start (before first turn)

- val: chance to learn each spell, percentage

### LEARN_BATTLE_SPELL_LEVEL_LIMIT_PRE_BATTLE

Allows affected heroes to learn spells from enemy hero spellbook at battle start (before first turn)

- val: maximal level of spell that can be learned

### LEARN_MEETING_SPELL_LIMIT

Allows affected heroes to learn spells from each other during hero exchange

- val: maximal level of spell that can be learned

### ROUGH_TERRAIN_DISCOUNT

Reduces movement point penalty when moving on terrain with movement cost higher than base movement cost Cannot reduce movement cost lower than base movement cost. See the `movementCostBase` parameter in the game config and the `BASE_TILE_MOVEMENT_COST` bonus type. Used for the Pathfinding skill

- val: penalty reduction, in movement points per tile.

### BASE_TILE_MOVEMENT_COST

Change the minimum cost required to move from one tile to another while off-road by the specified value. Has no effect on road movement. Used for pathfinding in HotA

- val: positive value increases the minimum cost, negative value decreases it.

### WANDERING_CREATURES_JOIN_BONUS

Increases probability for wandering monsters to join army of affected heroes

- val: change in disposition factor when calculating join chance

### BEFORE_BATTLE_REPOSITION

Allows affected heroes to position army before start of battle (Tactics)

- val: distance within which hero can reposition his troops

### BEFORE_BATTLE_REPOSITION_BLOCK

Reduces distance in which enemy hero can reposition. Counters [BEFORE_BATTLE_REPOSITION](#before_battle_reposition) bonus

- val: distance within which hero can reposition his troops

### HERO_EXPERIENCE_GAIN_PERCENT

Increases experience gain from all sources by affected heroes

- val: additional experience bonus, percentage

### STACK_EXPERIENCE_GAIN_PERCENT

Increases experience gain from combat by affected units. No effect if stack experience is off. Has no effect on commanders

- val: additional experience bonus, percentage

### UNDEAD_RAISE_PERCENTAGE

Defines percentage of enemy troops that will be raised after battle into own army (Necromancy). Raised unit is determined by [IMPROVED_NECROMANCY](#improved_necromancy) bonus

- val: percentage of raised troops

### MANA_PER_KNOWLEDGE_PERCENTAGE

Defines percentage of mana points that hero gains per each point of knowledge (Intelligence)

- val: percentage of mana points per knowledge

### HERO_GRANTS_ATTACKS

DEPRECATED. Configs and saves convert this bonus to [ADDITIONAL_ATTACK](#additional_attack) limited to the creature from its subtype during loading. Use `ADDITIONAL_ATTACK` in new content.

```json
{
	"type" : "ADDITIONAL_ATTACK",
	"val" : 1,
	"limiters" : [ { "type" : "CREATURE_TYPE_LIMITER", "creature" : "ballista" } ]
}
```

### BONUS_DAMAGE_CHANCE

Gives specific creature in affected army chance to deal additional damage (Artillery)

- subtype: creature to give additional damage chance
- val: chance to deal additional damage, percentage

### BONUS_DAMAGE_PERCENTAGE

Defines additional damage dealt for creatures affected by BONUS_DAMAGE_CHANCE bonus (Artillery)

- subtype: creature to give additional damage percentage
- val: bonus damage, percentage

### MAX_LEARNABLE_SPELL_LEVEL

Defines maximum level of spells than hero can learn from any source (Wisdom)

- val: maximal level to learn

### COMBAT_MANA_BONUS

Grants affected hero additional mana for the duration of combat. Bonus may give total mana above mana limit. Any additional mana not spent during combat will be lost.

- val: amount of additional mana

### SPELL_CAST_COUNTER

Internal bonus, do not use

## Hero specialties

### SPECIAL_SPELL_LEV

Gives additional bonus to effect of specific spell based on level of creature it is cast on. Applies to `damage`, `heal` and `demonSummon` effects. Uses multiply-first rounding (`floor(val * heroLevel / targetLevel)`) and is kept only for backward compatibility - prefer [SPECIAL_SPELL_SCALING](#special_spell_scaling), or the `spellScalingPercentage` hero specialty shortcut, for new content.

- subtype: identifier of affected spell
- val: bonus to spell effect, percentage; expected to be combined with the `TIMES_HERO_LEVEL` updater

### SPECIAL_SPELL_SCALING

Same purpose as [SPECIAL_SPELL_LEV](#special_spell_lev), but with H3-correct rounding (`val * floor(heroLevel / targetLevel)`) and no hero-level updater - the hero level scaling is applied internally. Applies to `damage` and `heal` effects, and to buff/debuff magnitudes placed by `timed` effects (Shield, Frenzy, Forgetfulness, ...). Usually configured through the `spellScalingPercentage` hero specialty shortcut.

- subtype: identifier of affected spell
- val: bonus to spell effect per step, percentage

### SPELL_DAMAGE

Gives additional bonus to effect of all spells of selected school

- subtype: affected spell school
- val: spell effect bonus, percentage

### SPECIFIC_SPELL_DAMAGE

For `damage`, `heal` and `demonSummon` spell effects, increases spell power by specific percentage

- subtype: identifier of affected spell
- val: bonus to spell effect, percentage

### SPECIAL_PECULIAR_ENCHANT

Gives creature under effect of this spell an additional bonus that depends on the creature tier.

- subtype: affected spell identifier, ie. `spell.haste`
- addInfo: per-level bonus values, as an array indexed by creature level; the last element is reused for levels beyond its length. If not set, defaults to `3/3/2/2/1/1/0` tier bracket (H3-style specialty).

### SPECIAL_ADD_VALUE_ENCHANT

Modifies 'val' parameter of spell effects that give bonuses by specified value. For example, Aenain makes Disrupting Ray decrease target's defense by additional 2 points:

```json
"disruptingRay" : {
    "addInfo" : -2,
    "subtype" : "spell.disruptingRay",
    "type" : "SPECIAL_ADD_VALUE_ENCHANT"
}
```

- subtype: affected spell identifier
- addInfo: value to modify 'val' parameter of targeted spell effects by

### SPECIAL_FIXED_VALUE_ENCHANT

Changes 'val' parameter of spell effects that give bonuses to a specified value. For example, Fortune cast by Melody always modifies luck by +3:

```json
"fortune" : {
    "addInfo" : 3,
    "subtype" : "spell.fortune",
    "type" : "SPECIAL_FIXED_VALUE_ENCHANT"
}
```

- subtype: affected spell identifier
- addInfo: value to set 'val' parameter of targeted spell effects to

### SPECIAL_UPGRADE

Allows a creature to be upgraded to another creature (Gelu, Dracon).

- subtype: **deprecated** identifier of the exact creature that can be upgraded. Still supported for backward compatibility, but limiters are recommended for new configurations
- addInfo: identifier of the creature to upgrade into
- val: modifies the upgrade cost relative to the default 100% cost. If omitted or set to `0`, the cost is unchanged; negative values provide a discount, while positive values increase the upgrade cost
- if subtype is omitted, the bonus must have a limiter; normal bonus limiter rules determine which creature stacks receive the configured upgrade
- `CREATURE_TYPE_LIMITER` with `includeUpgrades: true` can be used to apply one `SPECIAL_UPGRADE` to a base creature and its upgrades
- a subtype-less `SPECIAL_UPGRADE` without a limiter does not create an upgrade offer
- limiter-based applicability does not create native creature upgrade-chain offers; it only controls which stacks receive the configured `addInfo` target

Example bonus entry for Gelu's Archer family:

```json
"archer2sharpshooter": {
    "type": "SPECIAL_UPGRADE",
    "addInfo": "sharpshooter",
    "limiters": [
        {
            "type": "CREATURE_TYPE_LIMITER",
            "creature": "archer",
            "includeUpgrades": true
        }
    ]
}
```

This allows both Archers and Marksmen to upgrade directly to Sharpshooters. It does not create an additional Archer-to-Marksman upgrade offer.

## Artifact bonuses

### SPELL_DURATION

Changes duration of timed spells cast by affected hero

- val: additional duration, turns
- subtype: optional, identifier of affected spells, or all if not set

### SPELL

Allows affected heroes to cast specified spell, even if this spell is banned in map options or set to "special". Hero must have a spellbook, unless addInfo is set to true or game setting `h3BugAdventureSpellsWithoutSpellbook` allows casting adventure spells without it.

- subtype: spell identifier
- val: skill level mastery (0 - 3)
- addInfo: optional, if true, spell can be cast without spellbook

### SPELLS_OF_LEVEL

Allows affected heroes to cast any spell of specified level. Does not grant spells banned in map options. Hero must have a spellbook, except for adventure spells when game setting `h3BugAdventureSpellsWithoutSpellbook` is enabled.

- subtype: spell level, in form "spellLevelX" where X is desired level (1-5)

### SPELLS_OF_SCHOOL

Allows affected heroes to cast any spell of specified school. Does not grant spells banned in map options. Hero must have a spellbook, except for adventure spells when game setting `h3BugAdventureSpellsWithoutSpellbook` is enabled.

- subtype: spell school

### GENERATE_RESOURCE

Affected heroes will add specified resources amounts to player treasure on new day

- subtype: resource identifier
- val: additional daily income

### CREATURE_GROWTH

Increases weekly growth of creatures in affected towns (Legion artifacts)

- val: number of additional weekly creatures
- subtype: dwelling level, in form `creatureLevelX` where X is desired level (1-7)

### CREATURE_GROWTH_PERCENT

Increases weekly growth of creatures in affected towns (Statue of Legion)

- val: additional growth, percentage

### BATTLE_CAN_FLEE

Controls whether affected hero can retreat from combat. Values of all bonuses of this type are summed up, and retreating is blocked if the sum is negative. When defending a town, bonuses of the town are summed up as well - Village Hall provides -10, locking the defender in. Casting a spell in first combat rounds as attacker subtracts another 10.

- val: -100 blocks retreating in a way that can not be overcome by any bonus (Shackles of War), -10 blocks a single case, +10 allows to overcome a single restriction (Escape Tunnel)

### BATTLE_CAN_SURRENDER

Controls whether affected hero can surrender. Works in the same way as `BATTLE_CAN_FLEE`, with an additional restriction of 10 if enemy army has no hero to negotiate with. Hero that can not retreat can never surrender either.

- val: see `BATTLE_CAN_FLEE`

### NEGATE_ALL_NATURAL_IMMUNITIES

Negates all natural immunities for affected stacks. (Orb of Vulnerability)

- subtype:
  - immunityBattleWide: affected units lose natural immunities against spells cast by their enemies. Use with `BATTLE_WIDE` propagator
  - immunityEnemyHero: affected units lose natural immunities against spells from any caster, including their own side

### OPENING_BATTLE_SPELL

In battle, army affected by this bonus will cast spell at the very start of the battle. Spell is always cast at expert level.

- subtype: spell identifier
- val: duration of the spell, in rounds
- addInfo - spell mastery level (1 - Basic, 3 - Expert)

### FREE_SHIP_BOARDING

Heroes affected by this bonus will not lose all movement points when embarking or disembarking a ship. Movement points are converted depending on maximum land and ship movement range.

- subtype: ship movement layer, `shipBoardingSail` or `shipBoardingAviate`. If omitted, `shipBoardingSail` is used for compatibility.

### WHIRLPOOL_PROTECTION

Heroes affected by this bonus won't lose army when moving through whirlpool

### FORCE_NEUTRAL_ENCOUNTER_STACK_COUNT

When the hero engages neutral creatures, this bonus forces the number of stacks that the neutral army will be split into.

- val: the neutral army will be split into (0 – enable weighted mode using addInfo)
- addInfo – [W1, W2, W3, W4, W5, W6, W7]
- W1–W7 – weights for generating 1–7 stacks when val = 0; missing entries are treated as 0.

## Creature bonuses

### STACK_HEALTH

Increases maximum hit point of affected units

- val: additional hit points to gain

### STACKS_SPEED

Increases movement speed of units in battle

- val: additional movement speed points

### STACKS_INITIATIVE

Increases initiative of units in battle. Has no effect on creatures without their own initiative, since they act according to their speed

- val: additional initiative points

### CREATURE_DAMAGE

Increases base damage of creature in battle

- subtype:
  - creatureDamageMin: increases only minimal damage
  - creatureDamageMax: increases only maximal damage
  - creatureDamageBoth: increases both minimal and maximal damage
- val: additional damage points

### SHOTS

Increases starting amount of shots that unit has in battle

- val: additional shots

## Creature abilities

## Creature Natures

### LIVING

Affected unit is considered to be alive. Automatically granted to any unit that does not have any other creature nature bonus

Living units can be affected by TRANSMUTATION, and by the lifeDrain and soulSteal battle event scripts

### NON_LIVING

Creature nature bonus. Affected unit is considered to not be alive and not affected by morale and certain spells

### MECHANICAL

Creature nature bonus. Affected unit is considered to not be alive and not affected by morale and certain spells but should be repairable from engineers (HotA Factory).

### GARGOYLE

Creature nature bonus. Affected unit is considered to be a gargoyle and not affected by certain spells

### UNDEAD

Creature nature bonus. Affected unit is considered to be undead, which makes it immune to many effects, not affected by morale, and also reduce morale of allied living units.

### SIEGE_WEAPON

Creature nature bonus. Affected unit is considered to be a siege machine and can not be raised, healed, have morale or move. All War Machines should have this bonus.

## Static abilities and immunities

### DRAGON_NATURE

Affected unit is dragon. This bonus provides no effects on its own, but is used as limiter for Mutare specialty

### KING

Affected unit will take more damage from units under Slayer spell effect

- val: required skill mastery of Slayer spell to affect this unit

### NO_LUCK

Affected units can not receive good or bad luck

### NO_MORALE

Affected units can not receive good or bad morale

### CPU_CONTROLLED

Player cannot control the affected unit by default. Note: uses custom behavior logic that is not coming from battle AI.

## Combat abilities

### FLYING

Affected unit can fly on the battlefield

- subtype:
  - movementFlying: creature will fly (slowly move across battlefield)
  - movementTeleporting: creature will instantly teleport to destination, skipping movement animation.

### SHOOTER

Affected unit can shoot

### CHARGE_IMMUNITY

Affected unit is immune to JOUSTING ability of (ie. Champions).

### ADDITIONAL_ATTACK

Affected unit can perform additional attacks. Attacked unit will retaliate after each attack if able.

- val: number of additional attacks to perform

### UNLIMITED_RETALIATIONS

Affected unit will always retaliate if able (Royal Griffin)

### ADDITIONAL_RETALIATION

Affected unit can retaliate multiple times per turn (basic Griffin)

- val: number of additional retaliations

### JOUSTING

Affected unit will deal more damage based on movement distance (Champions)

- val: additional damage per passed tile, percentage

### VULNERABLE_FROM_BACK

DEPRECATED. Mods should instead define similar bonus on their own and provide script identical or similar to `damage/vulnerableFromBack.lua`

When affected unit is attacked from behind, it will receive more damage when attacked and will not turn around to face the attacker

- val: additional damage for attacks from behind, percentage (0-100)

### HATE

Affected unit will deal more damage when attacking specific creature

- subtype - identifier of hated creature, ie. `genie`
- val - additional damage, percentage

### HATES_TRAIT

DEPRECATED. Mods should instead define similar bonus on their own and provide script identical or similar to `damage/hatesTrait.lua`

Affected unit will deal more damage when attacking unit that has specific bonus. Note that this bonus has no assigned description. To make it visible in creature window UI, make sure to provide custom description for such bonus.

- subtype - identifier of hated bonus, ie. `UNDEAD`
- val - additional damage, percentage

Example: Unit deals 50% more damage to any target that has UNDEAD bonus

```json
	"hatesUndead" : {
		"type" : "HATES_TRAIT",
		"subtype" : "UNDEAD",
		"val" : 50
	}
```

### SPELL_LIKE_ATTACK

Affected unit ranged attack will use animation and range of specified spell (Magog, Lich)

- subtype: spell identifier
- val: spell mastery level

### ATTACKS_ALL_ADJACENT

The affected unit attacks all adjacent units (Hydra). Only the unit that has been directly targeted will attempt to retaliate. If the unit is hypnotised, it will attack its former allies instead.

### THREE_HEADED_ATTACK

The affected unit will attack units located on the hexed to the left and right of the targeted tile (Cerberus). Only the unit that has been directly targeted will attempt to retaliate.
Potentially deprecated. Consider using the more flexible [MULTIHEX_ENEMY_ATTACK](#multihex_unit_attack) instead with custom icon and description.

### TWO_HEX_ATTACK_BREATH

The affected unit will also attack the hex located directly behind the targeted hex (Dragons). Only the unit that has been directly targeted will attempt to retaliate.
Potentially deprecated. Consider using the more flexible [MULTIHEX_UNIT_ATTACK](#multihex_unit_attack) instead with custom icon and description.

### WIDE_BREATH

The affected unit will attack any units in the hexes surrounding the attacked hex.
Deprecated. Please use [MULTIHEX_UNIT_ATTACK](#multihex_unit_attack) instead with custom icon and description.

### PRISM_HEX_ATTACK_BREATH

Similar to `TWO_HEX_ATTACK_BREATH`, but affecting two additional hexes in a triangular formation from the target hex.
Deprecated. Please use [MULTIHEX_UNIT_ATTACK](#multihex_unit_attack) instead with custom icon and description.

### LONG_WEAPON

The affected unit will always perform a melee attack from two hexes away as long as there is exactly one empty hex between attacker and target (`attacker -> empty hex -> victim`).

- If attacker is adjacent to the defender, this bonus does **not** extend range and attack is resolved as normal melee.
- Attacks performed at two-hex range do **not** allow retaliation.

### MULTIHEX_UNIT_ATTACK

The affected unit attacks all units, friendly or not, located on specified hexes in addition to the primary target. Only the unit that has been directly targeted will attempt to retaliate.

- addInfo: A list of strings describing which hexes this unit will attack, computed from the attacker's position. The possible values are: `F` (front), `L` (left), `R` (right), `B` (back). See below for more examples.

Examples:

- H3 Dragon Breath: `[ "FF" ]` – dragons also attack the hex located two hexes in front of the dragon's head.
- H3 Cerberus three-headed attack: `[ "L", "R" ]` - Cerberus also attacks the hexes one hex to the left and right of itself.
- Prism Breath (mods): `[ "FL", "FF", "FR" ]` — a more powerful version of Dragon Breath; all units behind the target are attacked.

This is how all tiles can be referenced in the event of a frontal attack (green is the attacker and red is the defender). The hex on which defender is located is always included unconditionally.

![MULTIHEX_UNIT_ATTACK frontal attack hexes indexing](../../images/Bonus_Multihex_Attack_Horizontal.svg)

In the case of a double-wide unit that can attack hexes to the left and right (e.g. Cerberi), the left or right hex may end up inside the attacker in certain attack configurations. To avoid this, the hex that ends up inside the unit will be 'pushed' one hex forward. This does not affect single-wide units. See below for reference:

![MULTIHEX_UNIT_ATTACK vertical attack hexes indexing](../../images/Bonus_Multihex_Attack_Vertical.svg)

### MULTIHEX_ENEMY_ATTACK

The affected unit will attack all enemies located on the specified hexes, in addition to its primary target. Only the unit that has been directly targeted will attempt to retaliate. If the unit is hypnotised, it will attack its former allies instead.

- addInfo: see [MULTIHEX_UNIT_ATTACK](#multihex_unit_attack) for a detailed description.

### MULTIHEX_ANIMATION

The bonus does not affect the mechanics. If the affected unit hits any non-primary targets located on the specified tiles, the unit will play an alternative attack animation if one is present.

If this bonus is not present, the unit will always use the alternative attack animation whenever its attack hits any unit other than the primary target.

- addInfo: see [MULTIHEX_UNIT_ATTACK](#multihex_unit_attack) for a detailed description.

### RETURN_AFTER_STRIKE

Affected unit can return to his starting location after attack (Harpies)

### ENEMY_DEFENCE_REDUCTION

Affected unit will ignore specified percentage of attacked unit defense (Behemoth)

- val: amount of defense points to ignore, percentage

### GENERAL_DAMAGE_REDUCTION

Affected units will receive reduced damage from attacks by other units

- val: damage reduction, percentage
- subtype:
  - damageTypeMelee: only melee damage will be reduced
  - damageTypeRanged: only ranged damage will be reduced
  - damageTypeAll: all damage will be reduced

### DAMAGE_RECEIVED_CAP

DEPRECATED. Mods should instead define similar bonus on their own and provide script identical or similar to `damage/damageReceivedCap.lua`

Limits maximal damage received by affected units based on max hp (HotA war machines)

- val: maximal damage limit, percentage of max hp

### PERCENTAGE_DAMAGE_BOOST

Affected units will deal increased damage when attacking other units

- val: damage increase, percentage
- subtype:
  - damageTypeMelee: only melee damage will increased
  - damageTypeRanged: only ranged damage will increased

### GENERAL_ATTACK_REDUCTION

Affected units will deal reduced damage when attacking other units (Blind or Paralyze spells)

- val: damage reduction, percentage

### DEFENSIVE_STANCE

Affected units will receive increased bonus to defense while defending

- val: additional bonus to defense, in skill points

### NO_DISTANCE_PENALTY

Affected unit will have no distance penalty when shooting. Does not negates wall penalties in sieges

### NO_MELEE_PENALTY

Affected ranged unit will deal full damage in melee attacks

### NO_WALL_PENALTY

Affected unit will deal full damage when shooting over walls in sieges. Does not negates distance penalty

### FREE_SHOOTING

Affected unit can use ranged attack even when blocked by enemy unit, like with Bow of the Sharpshooter relic

- subtype: `bonusSubtype.freeShootingNoPenalty` (default) - unit may also shoot at units standing next to it, like with Bow of the Sharpshooter relic
- subtype: `bonusSubtype.freeShootingExceptAdjacent` - units standing next to affected unit can only be attacked in melee, like HotA Steel Elves

If unit has both variants of this bonus, `bonusSubtype.freeShootingNoPenalty` takes priority. Bonus with no subtype set behaves as `bonusSubtype.freeShootingNoPenalty`.

### BLOCKS_RETALIATION

Affected unit will never receive retaliations when attacking

### SOUL_STEAL

DEPRECATED. Configs and saves declaring it are converted to the [soulSteal](../Lua/Battle_Event_Scripts.md#soulsteal) battle event script on load, so existing content keeps working, but new content should declare the script directly:

```json
{
	"type" : "BATTLE_EVENT_TRIGGER",
	"subtype" : "soulSteal",
	"val" : 1,
	"addInfo" : { "permanent" : true }
}
```

`val` keeps its meaning, and `permanent` replaces the `soulStealPermanent` / `soulStealBattle` subtypes. Two such bonuses now both take effect, where the two subtypes used to be mutually exclusive.

### TRANSMUTATION

DEPRECATED. Configs and saves declaring it are converted to the [transmutation](../Lua/Battle_Event_Scripts.md#transmutation) battle event script on load, so existing content keeps working, but new content should declare the script directly:

```json
{
	"type" : "BATTLE_EVENT_TRIGGER",
	"subtype" : "transmutation",
	"val" : 40,
	"addInfo" : { "transmuteBy" : "health", "creature" : "core:goldGolem" }
}
```

`val` keeps its meaning, `transmuteBy` of `"health"` / `"count"` replaces the `transmutationPerHealth` / `transmutationPerUnit` subtypes, and `creature` replaces `addInfo`. Without `creature` the victim is transformed into the creature of the attacker, as before.

### TRANSMUTATION_IMMUNITY

Affected unit can not be transmuted by the `transmutation` battle event script

### SUMMON_GUARDIANS

DEPRECATED. Configs and saves declaring it are converted to the [summonGuardians](../Lua/Battle_Event_Scripts.md#summonguardians) battle event script on load, so existing content keeps working, but new content should declare the script directly:

```json
{
	"type" : "BATTLE_EVENT_TRIGGER",
	"subtype" : "summonGuardians",
	"val" : 50,
	"addInfo" : { "creature" : "core:woodElf" }
}
```

`creature` replaces the old subtype, while `val` keeps its meaning.

### RANGED_RETALIATION

Affected units will retaliate against ranged attacks, if able

### BLOCKS_RANGED_RETALIATION

Affected unit will never receive counterattack in ranged attacks. Counters RANGED_RETALIATION bonus

### FIRST_STRIKE

Affected unit will retaliate before enemy attacks, if able

- subtype:
  - damageTypeMelee: only melee attacks affected
  - damageTypeRanged: only ranged attacks affected. Note that unit also requires ability to retaliate in ranged, such as RANGED_RETALIATION bonus
  - damageTypeAll: any attacks are affected

### SHOOTS_ALL_ADJACENT

Affected unit will attack units on all hexes that surround attacked hex in ranged attacks

### DESTRUCTION

DEPRECATED. Configs and saves declaring it are converted to the [destruction](../Lua/Battle_Event_Scripts.md#destruction) battle event script on load, so existing content keeps working, but new content should declare the script directly:

```json
{
	"type" : "BATTLE_EVENT_TRIGGER",
	"subtype" : "destruction",
	"val" : 20,
	"addInfo" : { "killBy" : "percentage", "amount" : 10 }
}
```

`val` keeps its meaning. The old subtype becomes `killBy` - `destructionKillPercentage` maps to `"percentage"` and `destructionKillAmount` to `"count"` - and the old `addInfo` becomes `amount`.

### LIMITED_SHOOTING_RANGE

Affected unit can use ranged attacks only within specified range

- val: max shooting range in hexes
- addInfo: optional, range at which ranged penalty will trigger (default is 10)

### FEROCITY

Affected unit will attack additional times if killed creatures in target unit during attacking (including ADDITIONAL_ATTACK bonus attacks)

- val: amount of additional attacks (negative number will reduce number of unperformed attacks if any left)
- addInfo: optional, amount of creatures needed to kill (default is 1)

### ENEMY_ATTACK_REDUCTION

DEPRECATED. Mods should instead define similar bonus on their own and provide script identical or similar to `damage/enemyAttackReduction.lua`

Affected unit will ignore specified percentage of attacked unit attack (Nix)

- val: amount of attack points to ignore, percentage

### REVENGE

DEPRECATED. Mods should instead define similar bonus on their own and provide script identical or similar to `damage/revenge.lua`

Affected unit will deal more damage based on percentage of self health lost compared to amount on start of battle (formula: `square_root((total_unit_count + 1) * 1_creature_max_health / (current_whole_unit_health + 1_creature_max_health) - 1)`. Result is then multiplied separately by min and max base damage of unit and result is additive bonus to total damage at end of calculation)

## Special abilities

### CATAPULT

Affected unit can attack walls during siege battles (Cyclops)

- subtype: spell that describes attack parameters

### CATAPULT_EXTRA_SHOTS

Defines spell mastery level for spell used by CATAPULT bonus

- subtype: affected spell
- val: spell mastery level to use

### MANUAL_CONTROL

Hero can control war machine affected by this bonus

- subtype: creature identifier of affected war machine
- val: chance to control unit, percentage

### CHANGES_SPELL_COST_FOR_ALLY

Affected units will decrease spell cost for their hero (Mage). If multiple units have this bonus only best value will be used

- val: reduction in mana points.

### CHANGES_SPELL_COST_FOR_ENEMY

Affected units will increase spell cost for enemy hero (Silver Pegasus). If multiple units have this bonus only best value will be used

- val: increase in mana points.

### SPELL_RESISTANCE_AURA

All units adjacent to affected unit will receive additional spell resistance bonus. If multiple adjacent units have this bonus only best value will be used

- val: additional resistance bonus, percentage

### HP_REGENERATION

Affected unit will regenerate portion of its health points on its turn.

- val: amount of health points gained per round

### MANA_DRAIN

Affected unit will drain specified amount of mana points from enemy hero on each turn

val: spell points per turn to take

### MANA_CHANNELING

Affected unit will give his hero specified portion of mana points spent by enemy hero

- val: spell points to give, percentage

### LIFE_DRAIN

DEPRECATED. Configs and saves declaring it are converted to the [lifeDrain](../Lua/Battle_Event_Scripts.md#lifedrain) battle event script on load, so existing content keeps working, but new content should declare the script directly:

```json
{
	"type" : "BATTLE_EVENT_TRIGGER",
	"subtype" : "lifeDrain",
	"val" : 100
}
```

### DOUBLE_DAMAGE_CHANCE

Affected unit has chance to deal double damage on attack (Death Knight)

- val: chance to trigger, percentage

### FEARFUL

Affected unit has chance to freeze in fear and entirely skip its turn (Azure Dragons)

- val: chance for the unit to freeze in fear

### HEALER

Affected unit acts as healing tent and can heal allied units on each turn

- subtype: identifier of spell that will be used for healing action

### FIRE_SHIELD

DEPRECATED. Configs and saves declaring it are converted to the [fireShield](../Lua/Battle_Event_Scripts.md#fireshield) battle event script on load, so existing content keeps working, but new content should declare the script directly:

```json
{
	"type" : "BATTLE_EVENT_TRIGGER",
	"subtype" : "fireShield",
	"val" : 20,
	"stacking" : "fireShield"
}
```

`val` keeps its meaning. The `stacking` group is what core content uses to keep a unit that has fire shield twice - from its own ability and from the spell - burning attackers only for the stronger of the two.

### MAGIC_MIRROR

If affected unit is targeted by a spell it will reflect spell to a random enemy unit

- val: chance to trigger, percentage

### ACID_BREATH

REMOVED. The engine no longer implements it and, unlike the other retired abilities, declaring it is **not** converted automatically - a bonus of this type does nothing and is reported as a warning on load. Two existing bonuses replace it, and the pair has to be declared by hand:

```json
"acidBreath" : {
    "type" : "SPELL_AFTER_ATTACK",
	"subtype" : "acidBreathDamage",
	"val" : 20
},
"acidBreathDamage" : {
    "type" : "SPECIFIC_SPELL_POWER",
	"subtype" : "acidBreathDamage",
	"val" : 25
}
```

The old `addInfo` (chance to trigger) becomes the `val` of the SPELL_AFTER_ATTACK bonus, and the old `val` (damage per creature) becomes the `val` of the SPECIFIC_SPELL_POWER bonus, which the spell multiplies by the size of the attacking stack exactly as the ability used to.

Note that the defence reduction half of the rust dragon's acid breath was always separate, and is unaffected - it is a SPELL_AFTER_ATTACK bonus for the `acidBreath` spell.

### DEATH_STARE

DEPRECATED. Configs and saves declaring it are converted to the [deathStare](../Lua/Battle_Event_Scripts.md#deathstare) battle event script on load, so existing content keeps working, but new content should declare the script directly:

```json
{
	"type" : "BATTLE_EVENT_TRIGGER",
	"subtype" : "deathStare",
	"val" : 10,
	"addInfo" : { "situation" : "melee" }
}
```

`val` keeps its meaning. The old subtype becomes the `situation` parameter and the old `addInfo` becomes `spell`:

| Old subtype | `situation` |
| ----------- | ----------- |
| `deathStareGorgon` | `"melee"` |
| `deathStareNoRangePenalty` | `"ranged"` |
| `deathStareRangePenalty` | `"rangedDistancePenalty"` |
| `deathStareObstaclePenalty` | `"rangedWallPenalty"` |
| `deathStareRangeObstaclePenalty` | `"rangedDistanceAndWallPenalty"` |
| `deathStareCommander` | `"commander"` |

### SPECIAL_CRYSTAL_GENERATION

If player has affected unit under his control in any army, he will receive additional 3 crystals on new week (Crystal Dragons)

### NO_SPELLCAST_BY_DEFAULT

Affected unit will not use spellcast as default attack option

## Creature spellcasting and activated abilities

### SPELLCASTER

Affected units can cast a spell as targeted action (Archangel, Faerie Dragon). Use CASTS bonus to specify how many times per combat creature can use spellcasting (counter is shared with other bonuses like ADJACENT_SPELLCASTER). Use SPECIFIC_SPELL_POWER, CREATURE_SPELL_POWER or CREATURE_ENCHANT_POWER bonuses to set spell power. SPECIFIC_SPELL_RANGE bonus can be used to limit range of spell.

- subtype: spell identifier
- val: spell mastery level
- addInfo: weighted chance to select this spell. Can be omitted for always available spells

### ENCHANTER

Affected unit will cast specified spell before his turn (Enchanter)

- val - spell mastery level
- subtype - spell identifier
- addInfo - cooldown before next cast, in number of turns. Can also be a struct with parameters `cooldown` and `weight`, where weight is relative chance to select this spell among spells that can be cast (default is 1)

### RANDOM_SPELLCASTER

Affected unit can cast randomly selected beneficial spell on its turn (Master Genie)

- val - spell mastery level

### ADJACENT_SPELLCASTER

Affected units can walk and cast spell at target unit (like HotA engineers). Empty hexes are not currently supported. Use CASTS bonus to specify how many times per combat creature can cast spell (counter is shared with other bonuses like SPELLCASTER). Use SPECIFIC_SPELL_POWER, CREATURE_SPELL_POWER or CREATURE_ENCHANT_POWER bonuses to set spell power.

- subtype: spell identifier
- val: spell mastery level

### CASTS

Determines how many times per combat affected creature can cast its targeted spell

- val: number of casts available per combat

### SPELL_AFTER_ATTACK

- subtype - spell id, eg. spell.iceBolt
- val - chance (percent)
- addInfo - \[X, Y, Z\]
  - X - spell mastery level (1 - Basic, 3 - Expert)
  - Y = 0 - all attacks, 1 - shot only, 2 - melee only
  - Z (optional) - layer for multiple SPELL_AFTER_ATTACK bonuses and multi-turn casting. Empty or value less than 0 = not participating in layering. When enabled - spells from specific layer will not be cast until target has all spells from previous layer on him. Spell from last layer is on repeat if none of spells on lower layers expired.

### SPELL_BEFORE_ATTACK

- subtype - spell id
- val - chance %
- addInfo - \[X, Y, Z\]
  - X - spell mastery level (1 - Basic, 3 - Expert)
  - Y = 0 - all attacks, 1 - shot only, 2 - melee only
  - Z (optional) - layer for multiple SPELL_BEFORE_ATTACK bonuses and multi-turn casting. Empty or value less than 0 = not participating in layering. When enabled - spells from specific layer will not be cast until target has all spells from previous layer on him. Spell from last layer is on repeat if none of spells on lower layers expired.

### SPECIFIC_SPELL_POWER

- value: Used for Thunderbolt and Resurrection cast by units (multiplied by stack size). Also used for Healing secondary skill (for core:spell.firstAid used by First Aid tent)
- subtype - spell id

### SPECIFIC_SPELL_RANGE

- value: Can be used to limit range of spells casted by creatures.
- subtype - spell id

### CREATURE_SPELL_POWER

- value: Spell Power of offensive spell cast unit, multiplied by 100. ie. Faerie Dragons have value fo 500, which gives them 5 Spell Power for each unit in the stack.

### CREATURE_ENCHANT_POWER

- val: Total duration of spells cast by creature, in turns

### REBIRTH

DEPRECATED. Configs and saves declaring it are converted to the [rebirth](../Lua/Battle_Event_Scripts.md#rebirth) battle event script on load, so existing content keeps working, but new content should declare the script directly:

```json
{
	"type" : "BATTLE_EVENT_TRIGGER",
	"subtype" : "rebirth",
	"val" : 20,
	"addInfo" : { "guaranteed" : true }
}
```

- `guaranteed`: true for the old `rebirthSpecial` subtype; false for `rebirthRegular`

The converted ability resurrects the stack at most once per battle and ignores `CASTS` of the creature, while the old bonus spent one cast per rebirth. Several rebirth bonuses on one creature, for example from its ability and from stack experience, no longer add up: only one of them takes effect.

### ENCHANTED

DEPRECATED. Configs and saves declaring it are converted to the [enchanted](../Lua/Battle_Event_Scripts.md#enchanted) battle event script on load, so existing content keeps working, but new content should declare the script directly:

```json
{
	"type" : "BATTLE_EVENT_TRIGGER",
	"subtype" : "enchanted",
	"val" : 2,
	"addInfo" : { "spell" : "core:bless", "massive" : true }
}
```

`spell` replaces the old subtype. `val` is still the mastery level, but no longer packs the mass effect: old values above 3 become `val - 3` with `massive` set to true. Several such bonuses for the same spell each apply at their own level, where the bonus took the highest level of the group for all of them.

Since mastery stays in `val`, stack experience can raise it by rank as before:

```json
"stackExperience" : [
	{
		"bonus" : { "type" : "BATTLE_EVENT_TRIGGER", "subtype" : "enchanted", "addInfo" : { "spell" : "core:shield" } },
		"values" : [ 0, 0, 1, 1, 1, 2, 2, 2, 3, 3 ]
	}
]
```

## Spell immunities

### LEVEL_SPELL_IMMUNITY

Affected unit is immune to all spell with level below or equal to value of this bonus

- val: level of spell up to which this unit is immune to
- addInfo: if set to 1, this will be "absolute immunity" that can not be negated by Orb of Vulnerability

### MAGIC_RESISTANCE

Affected unit has a chance to resist hostile spell and avoid its effects

- val: chance to trigger, percentage

### SPELL_DAMAGE_REDUCTION

Affected unit receives decreased damage from spells of specific school (Golems)

- val: reduction to damage, percentage
- subtype - spell school identifier

### MORE_DAMAGE_FROM_SPELL

Affected unit receives increased damage from specific spell

- val: increase to damage, percentage
- subtype: spell identifier

### MIND_IMMUNITY

Affected creature is immune to all mind spells and receives reduced damage from Mind Elemental

### SPELL_IMMUNITY

Affected unit is completely immune to effects of specific spell

- subtype: identifier of spell to which unit is immune

### SPELL_SCHOOL_IMMUNITY

Affected unit is immune to all spells of a specified spell school

- subtype: spell school to which this unit is immune to

### RECEPTIVE

Affected unit can be affected by all friendly spells even it would be normally immune to such spell.

## Spell effects

### POISON

Unit affected by poison will lose 10% of max health every combat turn, up to `val`. After that, effect ends.

- val - max health penalty from poison possible

### SLAYER

Affected unit will deal increased damage to creatures with KING bonus

- val: attack bonus against affected creatures
- addInfo: skill mastery of Slayer spell, only creatures with lower or equal value of KING bonus are affected

### FORGETFULL

Affected unit has its ranged attack power reduced (Forgetfulness)

- val: percentage by which ranged damage is reduced. A value of 100 disables ranged attacks entirely

### NOT_ACTIVE

Affected unit can not act and is excluded from turn order (Blind, Stone Gaze, Paralyze)

- subtype: spell that caused this effect, optional

### ALWAYS_MINIMUM_DAMAGE

Affected creature always deals its minimum damage

- val: additional decrease to unit's minimum damage, points. Can not reduce damage to zero

### ALWAYS_MAXIMUM_DAMAGE

Affected creature always deals its maximum damage. If unit is also affected by ALWAYS_MINIMUM_DAMAGE then only additional bonus to damage will be applied

- val: additional increase to unit's maximum damage, points

### ATTACKS_NEAREST_CREATURE

Affected unit can not be controlled by player and instead it will attempt to move and attack nearest unit, friend or foe

### IN_FRENZY

Affected unit's defense is reduced to 0 and is transferred to attack with specified multiplier

- val: multiplier factor with which defense is transferred to attack (percentage)

### HYPNOTIZED

Affected unit is considered to be hypnotized and will be controlled by enemy player

### NO_RETALIATION

Affected unit will never retaliate to an attack (Blind, Paralyze)

## Others

### NEGATIVE_EFFECTS_IMMUNITY

Affected unit is immune to all negative spells of specified spell school

- subtype: affected spell school

### BLOCK_MAGIC_ABOVE

Blocks casting spells of the level above specified one in battles affected by this bonus

- val: level above which spellcasting is blocked

### BLOCK_ALL_MAGIC

Blocks casting of all spells in battles affected by this bonus

### BLOCK_CREATURE_MAGIC

Blocks casting of all magical spells and abilities by creatures in battles affected by this bonus. Non-magical abilities, such as Death Stare, are not affected

### BLOCK_NATIVE_TERRAIN_BONUS

Prevents creatures from receiving bonuses of their native terrain in battles affected by this bonus, eg. Cursed Ground

### GENERAL_DAMAGE_PREMY

Affected unit will deal more damage in all attacks (Adela specialty)

- val: additional damage, percentage

### DISGUISED

Affected heroes will be under effect of Disguise spell, hiding some of their information from opposing players

- val: spell mastery level

### VISIONS

Affected heroes will be under effect of Visions spell, revealing information of enemy objects in specific range

- val: multiplier to effect range. Information is revealed within (val \* hero spell power) range
- subtype:
  - visionsMonsters: reveal information on monsters,
  - visionsHeroes: reveal information on heroes,
  - visionsTowns: reveal information on towns

### BLOCK_MAGIC_BELOW

Blocks casting spells of the level below specified one in battles affected by this bonus

- val: level below which spellcasting is blocked

### BIND_EFFECT

Dummy bonus that acts as marker for Dendroid's Bind ability

- addInfo: ID of stack that have bound the unit

### THIEVES_GUILD_ACCESS

Increases amount of information available in affected thieves guild (in town or in adventure map tavern). Does not affects adventure map object "Den of Thieves". You may want to use PLAYER_PROPAGATOR with this bonus to make its effect player wide.

- val: additional number of 'levels' of information to grant access to

### ARTIFACT_GROWING

Internal bonus, do not use

### ARTIFACT_CHARGE

Consumable bonus. Used to perform actions specified by a charged artifact.

- val: number of charges

### DISINTEGRATE

When a unit affected by this bonus dies, no corpse is left behind

### INVINCIBLE

The unit affected by this bonus cannot be targeted by attacks or affected by negative spells.

### UNIT_DEFENDING

Bonus that is automatically granted to unit whenever unit uses defend action in battle. Has no gameplay effects, however mods can use presence of this bonus to provide abilities that are active while unit is defending using limiter

### MARKETPLACE_ACCESS

Increases amount of counted marketplaces when trading in town. You may want to use PLAYER_PROPAGATOR with this bonus to make its effect player wide.

- val: additional number of 'marketplaces' to reduce costs

### SURRENDER_MARKETPLACE_ACCESS

Allows affected hero or player to open a marketplace after failing to pay surrender cost, sell resources, and retry surrender payment. This can be granted by artifacts, global/per-hero game config bonuses, or other bonus sources.

### DIPLOMACY_ARMY_STRENGTH_MULTIPLIER

Changes army strength of affected hero as seen by neutral creatures deciding whether to join or to flee, and as reported by Thieves Guild. Actual army strength of the hero remains unchanged.

- val: army strength multiplier, in percentage. 100 - unchanged, 300 - three times stronger, 50 - two times weaker. Multiple bonuses of this type are multiplied with each other

### DEITYOFFIRE

Enforce the "week of" to a special creature. If this bonus is existing multiple times, it's randomly selected from all bonus sources.

- val: how many additional creatures should generated
- subtype - id of creature

### GRANTS_SPELLBOOK

When this bonus is present on a worn artifact, the artifact grants a Spell Book to its hero if the hero does not already have one. Has no effect while the artifact is in the backpack.
