# vcmi-bridge (prototype)

Drive a VCMI player from Python. The C++ side is `AI/ExternalAI` on the `external-ai` branch of the VCMI clone in `~/Documents/vcmi-work/vcmi`.

## Run a match

```bash
python3 run_match.py --map Maps/bench/s2p_seed1 --external red --max-days 60
```

Use `--external ""` for an all-Nullkiller2 game.

`run_match.py` opens a TCP server on 127.0.0.1, then starts `vcmiclient --headless --testmap ...` with:

- `VCMI_EXTERNAL_AI_PLAYERS=red` (comma separated colours driven by Python; the others stay on Nullkiller2)
- `VCMI_EXTERNAL_AI_PORT=7777`
- `VCMI_MAX_DAYS=60` (server side: after that many days, the game ends with no winner for everyone still playing)
- `VCMI_RESULTS_FILE=<run dir>/results.json` (client side: written once every player's game has ended)

`results.json` holds:
- `end_reason`: `victory`, `day_cap` or `all_lost`.
- `day`: the last day played.
- Per player: `color`, `controller` (`ExternalAI`, `Nullkiller2`, ...), `outcome` (`won`, `lost`, `draw`), `ended_day`.
- Per player `stats`, taken from VCMI's own statistics: towns, heroes, army strength, income, mines, battles, map explored, score, resources.

`summary.json` in the same folder adds the bot's side: action counts and failed actions.

## Protocol (one JSON object per line)

VCMI → Python:

| type | when | contents |
|---|---|---|
| `hello` | on connect | `player`, `protocol`, `map_size` |
| `state` | whenever it needs the next action | `day`, `resources`, `heroes`, `towns`, `objects`, `last_result` |
| `game_over` | any player wins or loses | `player`, `victory`, `me`, `day` |

Only what the player can see is sent (VCMI's fog-of-war callbacks).

- **Heroes:** `id`, `name`, `pos`, `movement`, `mana`, `level`, `army`, `in_town`, and `frontier` (up to 5 cheapest reachable tiles next to unexplored fog).
- **Towns:** `built`, `can_build` (with cost), `recruit` (with availability and cost), `garrison`, `built_today`.
- **Objects:** every visible visitable object, with `reach` keyed by hero id: `{turns, cost}`.

Python → VCMI, one action per `state`:

| action | fields |
|---|---|
| `move` | `hero`, `to: [x, y, z]`. Walks today's part of the path; the result says `steps` and `arrived` |
| `build` | `town`, `building` (id from `can_build`) |
| `recruit` | `town`, `creature` (`creature_id`), `amount` (clamped to what is available and affordable) |
| `transfer_army` | `town`, `hero`. Moves the town garrison into a hero visiting the town |
| `recruit_hero` | `town`, optional `hero_index` |
| `end_turn` | |

Battles go to VCMI's BattleAI. Dialogs (level-ups, yes/no visits, and so on) are answered with fixed defaults for now.

## Not yet

- Teleports and boats are not supported in `move`.
- No battle control or dialog choices from Python.
- `--max-seconds` is only a safety net now; `--max-days` is the real limit.
