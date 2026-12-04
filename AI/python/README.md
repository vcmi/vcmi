# Python bots for ExternalAI

Drive a VCMI player from Python over a local socket. The C++ side is `AI/ExternalAI`, a thin socket front end over the shared AI core in `AI/AICore`. This folder was the separate `vcmi-bridge` repository until it moved into the fork (its history is kept). The plan for model opponents is `docs/ai/PLAN-ai-opponents.md`.

Licence: GPL-2.0-or-later, like the rest of the fork.

Paths: `run_match.py` starts `vcmiclient` from `build/bin` of this checkout (override with `VCMI_BIN`) and writes run folders to `build/ai-runs` (override with `VCMI_RUNS_DIR`). Maps are looked up in VCMI's data folder, e.g. `Maps/bench/s2p_seed1` for `~/Library/Application Support/vcmi/Maps/bench/s2p_seed1.vmap` on macOS.

## Run a match

From `AI/python`:

```sh
python3 run_match.py --map Maps/bench/s2p_seed1 --external red --max-days 60
```

Use `--external ""` for an all-Nullkiller2 game.

`run_match.py` opens a TCP server on 127.0.0.1, then starts `vcmiclient --headless --testmap ...` with:

- `--opponent red=external:7777`: the colour the Python bot plays (the others stay on Nullkiller2). More `--opponent` values pass through, e.g. `--opponent blue=litellm:mock/chat-large`; `--vcmi-arg` passes any other client flag.
- `--max-days 60`: after that many days the game ends with no winner for everyone still playing.
- `--results <run dir>/results.json`: written once every player's game has ended.

The same game without `run_match.py`: start `python3 serve_bot.py --port 7777`, then
`vcmiclient --headless --testmap Maps/bench/s2p_seed1 --opponent red=external:7777 --opponent blue=builtin:Nullkiller2 --max-days 60 --results out.json`.
The older env vars still work for a release: `VCMI_EXTERNAL_AI_PLAYERS=red` with `VCMI_EXTERNAL_AI_PORT`, `VCMI_MAX_DAYS` and `VCMI_RESULTS_FILE`.

`results.json` holds:

- `end_reason`: `victory`, `day_cap` or `all_lost`.
- `day`: the last day played.
- Per player: `color`, `controller` (`ExternalAI`, `ModelAI`, `Nullkiller2`, ...), `opponent` (the id, when one was chosen), `outcome` (`won`, `lost`, `draw`), `ended_day`, and for model players `ai`: calls, tokens, cost, actions the model picked, fallback actions and why calls were skipped.
- `ai_budget` (when a model played): the game's cap, spend, calls and refusals; the subscription call cap and calls; the 50/80/100 % `warnings` given; per player tokens, cost (split into `reported_usd` and `estimated_usd`), calls, failed calls and average latency. `ai_config`: the AI settings with their sources (keys only as set or missing).
- Per player `stats`, taken from VCMI's own statistics: towns, heroes, army strength, income, mines, battles, map explored, score, resources; and `strength_by_day`: army strength, income, towns, heroes, score and map explored on days 7, 14, 21, 28, 42, 56 and 84, while the player was alive.

`summary.json` in the same folder adds the bot's side: action counts, dialog and battle counts, and failed actions.

Flags `--auto-battles` and `--auto-dialogs` hand battles or dialogs back to VCMI.

## Evaluation batches

`eval_batch.py` plays headless games of one opponent against another and reports how it did:

```text
python3 eval_batch.py --model litellm:global.anthropic.claude-haiku-5-5 --versus builtin:Nullkiller2 \
    --maps Maps/bench/s2p_seed1 --seeds 1,2,3,4 --both-colours --max-days 60 --parallel 4
```

- Each (map, seed, colour) game gets `vcmiclient --game-seed <seed>`, so every opponent starts from the same towns, heroes, monsters and treasure; later turns differ with the players' choices.
- On 2-player maps the model plays red, the other opponent blue, and the reverse with `--both-colours` (the bench maps are not symmetric). On larger maps every other colour gets `--versus`.
- The report (`<runs>/<name>/eval.md` and `eval.json`): wins, losses, draws, days survived, army strength, income and map explored against the strongest other player on days 7, 14 and 28 (from the results file's `strength_by_day`), and cost, calls and fallback turns per game.
- Against the mock router: add `--vcmi-arg=--ai-env-file=<an empty file> --vcmi-arg=--ai-router-url=http://127.0.0.1:<port>`.

`tests/regression_batch.py` runs the regression batch the AI pull requests are checked with: 8 bot games, 4 all-Nullkiller2 games, the teleport and boat probes, the exchange and garrison probe (`tests/probe_exchange_garrison.py`) and the random-options bot.

## Writing a bot

Subclass `vcmi_bridge.controller.BaseBot` and override what you want to control:

| method | called for | return |
| --- | --- | --- |
| `config()` | `hello` | `{"type": "config", "battles": "external" or "auto", "dialogs": "external" or "auto"}` |
| `act(state)` | `state` | an adventure-map action |
| `answer(question)` | `question` (only with `dialogs: external`) | `{"value": ...}`, one of `question["choices"]` |
| `battle(battle)` | `battle` (only with `battles: external`) | a battle action, or `{"type": "auto"}` |
| `notify(message)` | `game_over`, `battle_end` | nothing |

`vcmi_bridge/greedy.py` is a worked example that controls all four.

## Protocol v2 (one JSON object per line)

Every VCMI message that needs a reply gets exactly one, in order. Only what the player can see is sent (VCMI's fog-of-war callbacks).

| VCMI sends | reply | contents |
| --- | --- | --- |
| `hello` | `config` | `player`, `protocol`, `map_size` |
| `state` | adventure action | `day`, `resources`, `income`, `days_without_town`, `game`, `heroes`, `towns`, `objects`, `options`, `last_result` |
| `question` | `{"value": ...}` | `kind`, `choices: [{value, label}]`, `default`, plus kind-specific fields |
| `battle` | battle action | the battlefield and the active unit's legal options |
| `battle_end` | none | `battle_id`, `won`, `server_rejected_actions` (battle actions the server refused this game so far; should stay 0) |
| `game_over` | none | `player`, `victory`, `me`, `day` |

### Adventure map

- **Game:** facts that hold for the whole game: `map_size`, `victory` and `defeat` (the map's text), `days_without_town_limit` (when the map's defeat condition has one), `enemies` and `allies` (colours still playing), `day_limit` (when `--max-days` is set), `hero_cap`, `hero_cost`, `buildings_per_day`.
- **Income and days without a town:** `income` is what the player's towns, mines and other owned objects produce per day; `days_without_town` counts days in a row without a town.
- **Heroes:** `id`, `name`, `pos`, `movement`, `mana`, `level`, `army`, `strength` (sum of the creatures' AI values), `in_town`, `in_boat`, and `frontier`: per compass direction (and level), the cheapest tile within 3 days that borders unexplored fog, with `turns`, `cost`, `movement_left`, `direction` and `unexplored` (fog tiles within 3 tiles of it).
- **Towns:** `built`, `can_build` (with `cost`, `income_change` per day when it changes the town's income, and `dwelling: {creature, growth, upgrade}` for creature dwellings), `recruit` (with availability and cost), `garrison`, `garrison_strength`, `built_today`, `has_shipyard`.
- **Objects:** every visible visitable object, with `reach` keyed by hero id: `{turns, cost, movement_left}` (`movement_left`: points the hero has on arrival), `strength` for monsters, heroes, towns and other objects with an army, and `visited: true` for objects the player has visited.
- **Options:** the actions the server would accept right now, built from the same state. Each option is itself a valid action (send it back as is) plus `id` (stable within the state, e.g. `move:h12:o345`, `build:t3:b11`), `desc` (one line) and hints for moves (`target`, `target_type`, `turns`, `cost`). Covered: builds and recruits you can afford, hero hiring, boats, garrison transfers, moves to objects within 3 days of travel (30 per hero, the nearest of each kind of object in turn) and to the `frontier` tiles, and `end_turn`. A move further than today walks today's part of the path. Decision models choose from this list; `tests/random_options_bot.py` checks that none is rejected.

Actions are checked against `ActionExecutor::definitions()` (types and parameters) before anything else; chat models get their tools from the same list.

| action | fields |
| --- | --- |
| `move` | `hero`, `to: [x, y, z]`. Walks today's part of the path, including boarding and leaving boats and going through monoliths and subterranean gates (the exit the path planned is taken). The result says `steps` and `arrived` |
| `build` | `town`, `building` (id from `can_build`) |
| `recruit` | `town`, `creature` (`creature_id`), `amount` (clamped to what is available and affordable) |
| `transfer_army` | `town`, `hero`. Moves the town garrison into a hero visiting the town |
| `recruit_hero` | `town`, optional `hero_index` |
| `build_boat` | `object`: a town with a shipyard, or a shipyard you own |
| `exchange` | `hero`, `other`, optional `army` and `artifacts` (`give`, `take` or `none`; default `give`). `hero` walks onto `other` (or both are in one town) and troops and artifacts move in the exchange window; a hero that gives everything keeps one creature. Result: `stacks_moved`, `artifacts_moved` |
| `swap_garrison` | `town`. Swaps the visiting and garrison heroes; with one of them, it moves into or out of the garrison |
| `leave_army` | `town`, `hero`. The visiting hero leaves all but its strongest stack in the garrison |
| `end_turn` | |

### Questions (`dialogs: external`)

| kind | when | choices |
| --- | --- | --- |
| `level_up` | a hero levels up | one per offered secondary skill (`label` is the skill) |
| `commander_level_up` | a commander levels up | one per option |
| `yes_no` | e.g. "fight the guards?" | `1` yes, `0` no |
| `choose` | e.g. treasure chest: gold or experience | the `components`, numbered from 1; `0` declines when allowed |
| `acknowledge` | an information message | `0` |
| `teleport` | a hero steps onto a teleport without a planned exit | `-1` random, or an exit index (each with `pos`) |
| `recruit` | a hero visits a creature dwelling | `0` closes it. The reply may add `"recruit": [{"creature", "amount"}]` to hire first; `offers` lists what is for sale |

An answer that isn't one of the choices falls back to `default`. Market, university, tavern and hero-exchange windows, garrison dialogs and map-object selection are still closed automatically.

### Battles (`battles: external`)

One `battle` message per turn of each of your units:

- `my_side` and `active` (the unit to act).
- `units`: id, creature, side, `mine`, count, health, `pos` (hex), attack, defense, damage, speed, `shooter`, `waited`, `turret`.
- `moves`: reachable hexes.
- `melee`: `[{target, from}]` (move to `from` and attack).
- `ranged`: targets the unit can shoot.
- `spells`: hero spells castable now, each with `id`, `name`, `cost` and `targets: [{hex, unit}]`.
- `can_wait`, `can_retreat`, `hero_mana`.
- `last_result`: the outcome of your previous battle action.

Every listed option passes the check the server itself makes (`BattleActionType::validate`), and a reply is checked again before it is sent, so the server never refuses one (a refused action would cost the unit its turn). An invalid reply is reported in the next `last_result` and the battle AI plays that unit turn.

| action | fields |
| --- | --- |
| `move` | `hex` (from `moves`) |
| `melee` | `target`, `from` (a pair from `melee`) |
| `shoot` | `target` (from `ranged`) |
| `cast` | `spell`, `target_hex` (from that spell's `targets`). The same unit is then asked again for its own action |
| `wait`, `defend`, `retreat` | |
| `auto` | VCMI's BattleAI acts for this unit |

Every reply is checked against the listed options before it reaches the server. An invalid one is reported in the next `last_result` and that unit's turn goes to BattleAI, so a bad reply can't stall the game. Tactics phases, catapults and first aid tents always use BattleAI.

## Tests

Each test starts a headless game and prints a summary; all should report 0 failed actions.

```sh
python3 tests/probe_teleports_boats.py Maps/bench/l4p_seed2 7790 40 probe-l4p
python3 tests/probe_teleports_boats.py Maps/bench/w2p_islands 7791 90 probe-islands
python3 tests/random_options_bot.py Maps/bench/s2p_seed1 7792 30 random-options
```

`probe_teleports_boats.py` walks through monoliths and back, builds shipyards and boats and boards them. Boats are only boarded once the bot's island is explored, so use 90 days on `w2p_islands`.

### Mock AI router

`tests/mock_router.py` imitates the AI router endpoints that model opponents call (LiteLLM model list, model info and chat completions; OpenAI's `/v1/decisions`; Jev's `/api/alpha/decisions`), so tests cost nothing:

```sh
python3 tests/mock_router.py --port 4000          # then VCMI_AI_ROUTER_URL=http://127.0.0.1:4000
tests/run_cpp_tests.sh                            # C++ HttpClient and router tests (needs -DENABLE_TEST=ON)
```

Model names steer it: `error/...` fails with HTTP 500, `slow/...` waits, `refuse/...` refuses decisions, `nocost/...` omits the cost header (`error/chat` and `slow/chat` are listed, so a model opponent starts with them). See the docstring.

For model opponents (ModelAI) it answers like a model would, so whole games run for free:

- a turn plan is a `note`, one call of every offered action tool with values taken in turn from the tool's enums, and `end_turn`; dialog and battle calls pick an allowed value;
- `--replay <transcript.jsonl>` plays back the replies recorded in a ModelAI transcript, in order, separately for plans, dialogs and battles (a re-run of the same map usually diverges, because the map seed differs; ModelAI then re-plans around actions that no longer fit);
- `--fail-plans` fails only turn plans, so the scripted fallback walks around while dialog and battle calls still reach the model;
- `--decision-mode play` varies decision models' picks (ending the turn now and then, and answering with low confidence every seventh call), so decision-model and composite games run too, e.g. `--opponent red=litellm-decisions:openrouter/typesafe/jev-1.14` or `--opponent "red=composite:litellm:mock/chat-large+litellm-decisions:openrouter/typesafe/jev-1.14"`.

```sh
python3 tests/mock_router.py --port 4310 &
python3 run_match.py --external "" --max-days 30 --opponent red=litellm:mock/chat-large --opponent blue=builtin:Nullkiller2 \
  --vcmi-arg=--ai-env-file=/dev/null --vcmi-arg=--ai-router-url=http://127.0.0.1:4310
```

To test save and load headless, `vcmiclient --save-at-day 6 --save-name Saves/my-test` saves when that day's first turn starts, and `vcmiclient --headless --testsave Saves/my-test` loads it (and closes at the end, like `--testmap`).

## Not yet

- Location-targeted spells (fire wall, quicksand, land mine), creature spells and adventure-map spells.
- Trading at markets, hero-to-hero army exchange, garrison management, digging.
- `--max-seconds` is only a safety net; `--max-days` is the real limit.
