# iOS input diagnostics

The diagnostic client records touch delivery and map gestures with the `[touch-trace]` prefix on iOS.

- `queued-down` / `queued-up`: SDL input entered the client queue.
- `down` / `up`: the touch recognizer processed the finger ID and its state transition.
- `motion`: received-motion count, recognizer state and gesture type, reported at most once per second.
- `app`: application background/foreground boundary.
- `map-gesture-start` / `map-gesture-end` / `map-gesture-cancel`: the map received a gesture boundary.
- `map-pan`: delivered panning count and accumulated relative displacement, reported at most once per second.
- `[process-memory] reclaim ... duration_us`: elapsed owner-thread reclamation time before diagnostic formatting.

These diagnostics do not reset gestures, consume lifecycle events, change the map, alter image quality or modify saved games. Allocation failure in diagnostic formatting does not interrupt input processing. Absolute touch coordinates and system-wide input are not recorded.

For a reproduction, open and close the hero window, then pan the map. Compare queued finger boundaries, recognizer state, delivered map gestures and reclamation duration. If panning stops, also record whether other game buttons respond. Background/foreground recovery is evidence to compare with these boundaries; it does not by itself identify a missing finger-up event.
