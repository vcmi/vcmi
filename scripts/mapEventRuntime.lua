-- Runtime layer stacked over a map's event-handler table (available here as the global Base).
-- Decorates the raw AdventureServer proxy with the blocking actions (showQuestion /
-- showRewardsMessage / giveExperience / startBattle / grantCreatures) and drives handlers as coroutines so those
-- actions can pause the script until the player replies. Returns a {run, resume} driver; other lookups (e.g. init)
-- fall through to the handler table via __index.

local threads = {}
local nextId = 0

-- host is the visited object of an object visit, town is the town of a town event; both are nil for player events
local function wrapServer(raw, player, host, town)
	local server = {}
	function server:showQuestion(opts)
		-- A question between two images is answered by picking one of them, and can be cancelled if it has an exit option.
		-- Images without a matching component are missing from the list, such question is shown as a yes/no one
		if opts.selection and opts.components and #opts.components == 2 then
			raw:spawnDialog(player, opts.text, opts.onCancel and 3 or 2, opts.components or {})
			local answer = coroutine.yield()
			if answer == 1 then
				if opts.onYes then opts.onYes() end
			elseif answer == 2 then
				if opts.onNo then opts.onNo() end
			else
				if opts.onCancel then opts.onCancel() end
			end
			return
		end

		raw:spawnDialog(player, opts.text, 1, opts.components or {})
		local answer = coroutine.yield()
		if answer == 1 then
			if opts.onYes then opts.onYes() end
		elseif answer == 0 then
			if opts.onNo then opts.onNo() end
		else
			if opts.onCancel then opts.onCancel() end
		end
	end
	function server:showRewardsMessage(messagePlayer, text, reward)
		raw:spawnDialog(messagePlayer, text, 0, {})
		coroutine.yield()
		if reward then reward() end
	end
	function server:giveExperience(hero, amount)
		raw:giveExperience(hero, amount)
		-- A dialog or battle that follows must wait until the hero has chosen skills of the new levels.
		-- Level-ups of a hero of another player do not pause this script, so nothing would resume it
		if hero:getOwner() == player then
			coroutine.yield()
		end
	end
	function server:startBattle(hero, slots)
		-- Reuses the visited event/pandora (an armed instance) as the opposing army: its garrison is
		-- replaced with the event's creatures and a battle starts. The coroutine pauses until it ends.
		raw:spawnBattle(host, hero, slots)
		coroutine.yield()
	end
	-- MOD COMPATIBILITY: remove after 1.8 release - name used before the release, by maps and saves converted then
	server.startCombat = server.startBattle
	function server:grantCreatures(hero, creature, count)
		-- Creatures that do not fit into the hero's army wait in the visited object or in the town garrison
		-- while a garrison window is open. The coroutine pauses until it closes.
		if host then
			if raw:spawnCreatureGrant(host, hero, creature, count) then
				coroutine.yield()
				raw:discardArmy(host)
			end
		elseif town then
			if raw:spawnTownCreatureGrant(town, hero, creature, count) then
				coroutine.yield()
			end
		else
			raw:grantCreatures(hero, creature, count)
		end
	end
	-- Forward every other call to the real server proxy, rebinding self to the raw userdata.
	return setmetatable(server, {__index = function(_, key)
		local field = raw[key]
		if type(field) == "function" then
			return function(_, ...) return field(raw, ...) end
		end
		return field
	end})
end

local function step(id, answer)
	local co = threads[id]
	if not co then return 0 end
	local ok, err = coroutine.resume(co, answer)
	if not ok then
		threads[id] = nil
		error(err)
	end
	if coroutine.status(co) == "dead" then
		threads[id] = nil
		return 0
	end
	return id
end

-- __index = Base lets non-driver lookups (init and any other handler the engine calls directly)
-- resolve to the map's own table, so this layer only adds run/resume.
return setmetatable({
	run = function(handlerName, player, host, town, game, raw, extra1, extra2)
		local server = wrapServer(raw, player, host, town)
		nextId = nextId + 1
		local id = nextId
		threads[id] = coroutine.create(function()
			Base[handlerName](Base, game, server, extra1, extra2)
		end)
		return step(id, nil)
	end,
	resume = function(id, answer)
		return step(id, answer)
	end,
}, {__index = Base})
