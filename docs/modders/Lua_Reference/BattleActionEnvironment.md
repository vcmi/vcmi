# BattleActionEnvironment

Server operations available to a battle action while it is applied, bound to the battle of the action. Passed to the `apply` function of a battle action script.

### meleeAttack

Makes the strikes of a melee attack, with first strike and extra attacks, and retaliation if it is allowed.

- param `attacker`: [`Unit`](Unit.md) — Unit that strikes.
- param `defender`: [`Unit`](Unit.md) — Unit that is struck.
- param `targetHex`: [`BattleHex`](BattleHex.md) — Hex of the defender that is struck, which decides the units hit by breath and similar abilities.
- param `distance`: `integer` — Number of hexes the attacker moved before the attack.
- param `retaliation`: `boolean` — True if the defender may retaliate.

### rangedAttack

Makes the shots of a ranged attack at the hex, with first strike, ranged retaliation and extra shots.

- param `attacker`: [`Unit`](Unit.md) — Unit that shoots.
- param `destination`: [`BattleHex`](BattleHex.md) — Hex the unit shoots at.

### castSpell

Casts the spell of the unit at the target, with its animation, its effects and the battle log line.

- param `caster`: [`Unit`](Unit.md) — Unit whose ability casts the spell.
- param `spell`: [`Spell`](Spell.md) — Spell to cast.
- param `mode`: [`SpellMode`](SpellMode.md) — Way the spell is cast, from `ENUM.SpellMode`.
- param `level`: `integer` — Mastery level of the spell.
- param `target`: `Destination[]` — Destinations the spell is aimed at.

### fireBattleEvent

Runs the battle event scripts of the unit and of every other unit reacting to the event.

- param `event`: [`BattleEvent`](BattleEvent.md) — Event to fire, from `ENUM.BattleEvent`.
- param `unit`: [`Unit`](Unit.md) — Unit the event happens to.
- param `other`: [`Unit`](Unit.md) — Other unit of the event, or nil.
- param `spell`: [`Spell`](Spell.md) — Spell the event is about, or nil.

### moveUnit

Moves the unit to the position, stopping early at obstacles on the way. Fires the battle events of the move, which scripts handle with `onBeforeMove` and `onAfterMove`.

- param `unit`: [`Unit`](Unit.md) — Unit that moves.
- param `destination`: [`BattleHex`](BattleHex.md) — Position the unit moves to.

- returns [`UnitMoveResult`](UnitMoveResult.md) — How far the unit moved, and whether it got there.

### triggerObstaclesUnder

Triggers the obstacles on the hexes the unit occupies.

- param `unit`: [`Unit`](Unit.md) — Unit whose hexes are checked.

### useShots

Spends shots of the unit. Does nothing if the unit has unlimited ammunition, such as from an Ammo Cart.

- param `unit`: [`Unit`](Unit.md) — Unit that spends the shots.
- param `amount`: `integer` — Number of shots to spend.

### rngInt

Returns a random integer from the random generator of the server.

- param `low`: `integer` — Inclusive lower bound.
- param `high`: `integer` — Inclusive upper bound.

- returns `integer` — Random integer in [low, high].

### addBattleLogLine

Adds a line to the battle log of every client.

- param `line`: [`MetaString`](MetaString.md) — Text of the line.

### updateUnitBonuses

Adds the bonuses to the unit.

- param `unit`: [`Unit`](Unit.md) — Unit that receives the bonuses.
- param `bonuses`: [`BonusDescriptor[]`](BonusDescriptor.md) — Bonuses to add.
