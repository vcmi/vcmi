# Battle Action Scripts

Declared with `"implements" : "battleAction"` in the [scripts](Script_Types.md) section of a mod. This script type holds the rules of a battle action of a unit, such as the built-in `core:heal`. The action itself is declared in the `battleActions` section of a mod and names its script.

## Declaring an action

An action entry in the `battleActions` section:

- `script` - identifier of the `battleAction` script with the rules of the action
- `trigger` - bonus types that grant the action, as `{ "type" : "HEALER" }` or `{ "type" : [ "TYPE_A", "TYPE_B" ] }`. A unit gets one option of the action per distinct subtype of these bonuses; bonuses with the same subtype, or with none, give one option. Without a trigger, the action is offered to every unit
- `priority` - order in which the client tries the actions of a unit for a hovered hex, lower first. Used when the script returns no priority of its own
- `button` - optional button of the unit action panel that selects the action, with `order` (position in the panel, lower first), `icon` and `tooltip`. A tooltip starting with `@` is the identifier of an existing text. Options of the tactics phase have no button
- `turnStatus` - turn status of the unit once the action starts: `acted` (default), `waiting`, `defended`, or `keep` to leave it as it is
- `usesUnitSpellcast` - the action uses up the spellcasting of the unit for the turn
- `tacticsAction` - the action is allowed during the tactics phase

```json
"battleActions" : {
	"heal" : {
		"script" : "healAction",
		"trigger" : { "type" : "HEALER" },
		"priority" : 12
	}
},
"scripts" : {
	"healAction" : {
		"implements" : "battleAction",
		"script" : "battleAction/heal",
		"patches" : [ ],
		"schema" : { "properties" : {}, "additionalProperties" : false }
	}
}
```

Action and script identifiers are separate: `core:heal` is the action, `core:healAction` its script, and `core:heal` among scripts is a spell effect.

A new action of a mod usually declares its own bonus type as its trigger, in the `bonuses` section of the mod, so that the creature window shows the ability with its description and icon.

## Writing a script

Scripts are kept in `scripts/battleAction/`. A script derives from the base script `battleAction/unitAction`, which provides a default for every function, and overrides the functions it needs:

```lua
local Base = require("battleAction/unitAction")
local Script = setmetatable({}, {__index = Base})
Script.__index = Script

function Script:isAvailable(battle, unit, option)
	return battle:getTacticDistance() == 0
end

return Script
```

Call other functions of the script through `self`, never through `Base` or a local function, so that a script derived from yours can override them. A script may derive from another action script in the same way, for example `require("battleAction/heal")`.

The base script also provides helpers for derived scripts:

- `addProblem(problem, textID)` - adds the text to the problem, if a problem is given
- `getDestinationUnit(battle, destination)` - unit named by the destination, or the living unit on its hex
- `getTriggerSpell(bonuses)` - spell named by the subtype of the trigger bonuses, or nil

The functions receive the battle as [Battle](../Lua_Reference/Battle.md), units as [Unit](../Lua_Reference/Unit.md), and the other data as tables: [ActionOption](../Lua_Reference/ActionOption.md), [ActionContext](../Lua_Reference/ActionContext.md) and [BattleAction](../Lua_Reference/BattleAction.md). Changes to these tables have no effect on the game.

## Preview texts

The module `damageEstimationTexts` builds the status bar texts of attack and heal previews as [MetaString](../Lua_Reference/MetaString.md) tables: `meleeAttack(estimation, target)`, `rangedAttack(estimation, targetNameTextID, shotsLeft)`, `rangedAttackAt(estimation, target, shotsLeft)`, `retaliation(estimation, mayBeKilled)` and `healthGain(amount, baseTextID)`. `lines(...)` joins texts with line breaks. A text made of several parts uses the `steps` of MetaString, which append text and replace tokens in order.

```lua
local Texts = require("damageEstimationTexts")
```

## Trigger bonuses

`option.bonuses` and `action.bonuses` are the trigger bonuses of the unit that grant the option or the action, all with the same subtype, as a [BonusList](../Lua_Reference/BonusList.md). A script reads the parameters of its ability from them: for example, first aid casts the spell named by the subtype. Only the action type and the subtype are sent over the network, and the server collects the bonuses again.

## Assumptions and guarantees

- the game calls the functions in any order and any number of times: on the client for every hovered hex, on the server for every action, and in AI for estimates
- `validate` is called only for a unit that exists, is alive, may act now and has the trigger bonuses of the action
- `apply` is called only for an action that passed `validate`
- the global state of the script is not kept between calls

## Functions

### isAvailable

Signature: `function Script:isAvailable(battle, unit, option)`

Returns true if the option is available to the unit on its turn. Called only for the options that the trigger gives the unit. Default: true.

### getPriority

Signature: `function Script:getPriority(battle, option, unit, target)`

Returns the order in which the client tries the options of the unit for a hovered hex, lower first. `target` is the unit on the hovered hex, or nil. Default: nil, which uses `priority` of the action.

### getApproaches

Signature: `function Script:getApproaches(battle, option, unit, hex)`

Returns the ways for the unit to reach the hovered hex, as an array of [ActionApproach](../Lua_Reference/ActionApproach.md), for an action that the unit makes from another hex, such as a melee attack. The player selects between them with the cursor position, and `context.approach` of the other functions is the selected one. Default: an empty array, for an action without approaches.

### isMeleeAttackFrom

Signature: `function Script:isMeleeAttackFrom(battle, option, unit, targetHex, attackFrom)`

Returns true if the option makes a melee attack at the unit on `targetHex` from `attackFrom`. Automatic actions, such as the attack of a berserk unit, and AI take the attack with the best priority among the options for which it is true. Default: false.

### preview

Signature: `function Script:preview(battle, option, context)`

Returns the [ActionPreview](../Lua_Reference/ActionPreview.md) that the client shows for the option on the hovered hex. `context.legal` is true if clicking the hex makes an action that passes `validate`. Default: the `combatBlocked` cursor for a hex that is not legal, and `combatPointer` otherwise.

### buildTarget

Signature: `function Script:buildTarget(battle, option, context)`

Returns the destinations of the action made by clicking the hovered hex, as a `Destination[]`, or nil if the option has no action for the hex. Default: nil.

### validate

Signature: `function Script:validate(battle, action, problem)`

Returns true if the side may make the action. Otherwise, adds the reason to `problem`, a [SpellProblem](../Lua_Reference/SpellProblem.md). Runs on the server for every action, and on the client to check hovered hexes. Default: false.

### apply

Signature: `function Script:apply(env, battle, action)`

Applies the action through `env`, a [BattleActionEnvironment](../Lua_Reference/BattleActionEnvironment.md). Runs only on the server. Default: does nothing.

## Built-in actions

### move

`core:move`, script `battleAction/move`. Walks or flies the unit to the hovered hex, or as close to it as a two-hex unit fits. Allowed during the tactics phase.

### meleeAttack

`core:meleeAttack`, script `battleAction/meleeAttack`. Moves the unit next to the unit on the hovered hex and strikes it. The base of melee attacks, with these functions for derived scripts and patches:

- `findApproaches(battle, unit, hex)` - approaches to the hex that the unit can reach, before `canStrikeFrom` checks them
- `canStrikeFrom(battle, attacker, defender, from)` - true if the attacker can strike the defender from the position
- `allowsRetaliation(battle, attacker, defender)` - true if the defender may retaliate
- `getSplashUnits(battle, attacker, targetHex, from)` - units that the preview shows as struck, such as by breath, with their kills included. Overriding it changes only the preview: the server picks the struck units with the rules of `Battle:getAttackedUnits`
- `estimate(battle, attacker, defender, from, withRetaliation)` - estimated outcome of the strike, an [AttackEstimation](../Lua_Reference/AttackEstimation.md)
- `afterStrike(env, battle, action, strike)` - called after the strikes, with `strike.startPosition` and `strike.startMovementRange` of the attacker before it moved; does nothing by default

### meleeAttackAndReturn

`core:meleeAttackAndReturn`, script `battleAction/meleeAttackAndReturn`, trigger `RETURN_AFTER_STRIKE`. A melee attack after which the unit moves back to the position it attacked from. If the attack reduced the movement range of the unit, the way back is shorter by the same number of hexes. Overrides `afterStrike`. Its priority value is lower than that of `meleeAttack`, so a returning unit returns unless its player selects the plain attack.

### longWeaponAttack

`core:longWeaponAttack`, script `battleAction/longWeaponAttack`, trigger `LONG_WEAPON`. A melee attack over one free hex between the units, which is not retaliated and strikes no other unit. Overrides `findApproaches`, `canStrikeFrom` and `allowsRetaliation`.

### rangedAttack

`core:rangedAttack`, script `battleAction/rangedAttack`. Shoots at the unit on the hovered hex. A unit with a `SPELL_LIKE_ATTACK` bonus shoots an area attack with the spell of the bonus, which `getAreaShotSpell` returns, and the preview shades its area. Offered while `battle:canShoot(unit)` is true.

### wait

`core:wait`, script `battleAction/wait`. The unit acts again later in the round. Selected with the wait button of the battle window, so it offers no option on a hovered hex.

### defend

`core:defend`, script `battleAction/defend`. Raises the defence of the unit until its next turn, by 20% plus the value of its `DEFENSIVE_STANCE` bonuses, and by at least one point. `getDefenceBonuses` returns the bonuses and the defence they add; a patch overrides it to change the stance. Selected with the defend button of the battle window.

### heal

`core:heal`, script `battleAction/heal`, trigger `HEALER`. Casts the spell named by the subtype of the bonus at a wounded unit of the own side, such as the first aid of the First Aid Tent. Without a target, heals the unit that has lost the most health.

### catapult

`core:catapult`, script `battleAction/catapult`, trigger `CATAPULT`. Casts the spell named by the subtype of the bonus at a wall section, at the level given by the `CATAPULT_EXTRA_SHOTS` bonuses with the same subtype. Without a target, the spell selects the wall section at random.

### randomSpell

`core:randomSpell`, script `battleAction/randomSpell`, trigger `RANDOM_SPELLCASTER`. Casts a spell that is of use to the target at another living unit of the own side; the server picks the spell at random. The candidate spells come from `getCandidateSpells`. A mod adds a spell to them with a patch of the `core:randomSpellAction` script:

```lua
local Script = setmetatable({}, {__index = Base})
Script.__index = Script

function Script:getCandidateSpells()
	local candidates = Base.getCandidateSpells(self)
	table.insert(candidates, { spell = "mymod:inspiration" })
	return candidates
end

return Script
```

A candidate is used when the target is not already under its effect, it can be cast at the target, and its optional `check(self, battle, caster, subject)` returns true.
