# ActionPreview

Cursor and status bar text that the client shows for an option of a battle action on the hovered hex. Returned by the `preview` function of a battle action script.

### cursor

Identifier of the cursor from `config/cursors.json`.

- type: `string`

### text

Status bar text.

- type: [`MetaString`](MetaString.md)

### shadedHexes

Hexes highlighted on the battlefield, such as where the unit ends up.

- type: [`BattleHexArray`](BattleHexArray.md)

### affectedUnits

Units affected besides the one on the hovered hex, which the client highlights.

- type: [`Unit[]`](Unit.md)
