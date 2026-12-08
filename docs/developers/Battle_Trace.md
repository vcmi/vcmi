# iOS battle diagnostics

The iOS client records `[battle-trace]` in `VCMI_Client_log.txt` at the existing `info` level. The iOS local server shares the log with the client. Durations use monotonic clocks and are reported in microseconds. Request IDs, battle IDs and stack IDs are local to the session.

## Waiting and changing stacks

- `client.wait.input` records that the Wait callback ran and whether it could dispatch. Its `input_ns` matches the release in `[touch-trace]`. A zero value means the callback has no synchronous touch release. `event_age_us` is the SDL event age at dispatch entry. `dispatch_us` includes the work performed inside the touch callback.
- `client.send`, `server.action.begin`, `server.action.end` and `client.response` share a `request` ID. `accepted` is the result of the local server action. `applied` is the existing acknowledgement flag in the network pack. A request can lack server stages if it was rejected before entering the action handler or only handled on a remote server.
- `server.next_stack` and `client.next_stack.received` record stack selection and receipt. The `reason` is the existing `BattleUnitTurnReason`. `client.control_ready` records completion of local UI activation for a controllable stack. An enemy or automatic turn can produce intervening actions before the next `client.control_ready`.

## Animation and rendering

- `client.action.begin`, `client.move.begin` and `client.move.end` show the order of client animations. `duration_us` on `client.move.end` covers the movement handler including its blocking animation wait. Teleports can enqueue work that drains later.
- `client.action.end` reports time spent draining the remaining animation queue and time spent on subsequent UI updates separately.
- `client.battlefield` reports cumulative background, object and projectile drawing times and the slowest draw over an interval of at least two seconds. `draws` counts battlefield paints and can include more than one paint per displayed frame. `animated` counts paints during queued animations.
- `client.slow_frame` reports the renderable client frame update and screen presentation separately. It samples at most once per second when their combined time reaches 50 ms. The update includes waiting for the interface lock. The timings exclude deliberate frame pacing sleep.

## Battle result

- `client.result.begin` and `client.result.pushed` mark result handling and the point at which the result window is pushed. Spectator or replay cases can skip the result window.
- `video.open` records the video resource and whether its first frame was decoded. A `first-frame-ready` record confirms decoding; display still needs a device observation.
