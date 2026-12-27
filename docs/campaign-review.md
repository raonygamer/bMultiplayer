# Campaign server decisions

**bMultiplayer 0.2.9 is for trusted LAN play.** See the [running instructions](../README.md#running) for the current build. The decisions below describe the intended behavior. Only the last column describes what 0.2.9 implements.

All modes require the same BLACK revision, protocol, bRunner, bJIT, bKRNL, bFoundry, bMultiplayer and loaded mod versions. Matching self-reported versions does not authenticate a player.

## Dedicated server

| Decision | Selected behavior | In 0.2.9 |
| --- | --- | --- |
| 1. Mission start | **Manual by default.** The console or an operator selects and starts a mission. Allow automatic start on the first join. The server console can grant and revoke operator status with `op` and `deop`. | The first admitted guest starts the configured mission. |
| 2. Squad wipe | **Retry the latest checkpoint by default.** Restart the mission if no checkpoint exists. Allow a full restart or an operator decision instead. | The mission restarts from the beginning. |
| 3. Victory | Make the next mission configurable. Support campaign order, repeating the mission, returning to operator selection and an operator-defined playlist. Let guests finish saving. | The server repeats the configured mission while guests save. |
| 4. Empty server | Make the policy configurable. Allow pausing for a grace period before a reset, pausing indefinitely, resetting immediately or leaving the world running. Keep the room reachable. | The room stays open and the simulation continues. |

## Players and networking

| Decision | Selected behavior | In 0.2.9 |
| --- | --- | --- |
| 5. Capacity | Support **eight human players** on both server types. Separate the simulation identity, seat limit and actor capacity so the protocol can grow beyond eight. | A player host plus seven guests, or seven humans on a dedicated server. The simulation occupies route zero. |
| 6. Unit transitions | Always wait for the squad before unloading the previous area. Keep the existing rules for downed players. | The party waits at the streaming boundary. |
| 7. Movement | Prioritize server authority. The server simulates player inputs and resolves collisions. Clients predict movement and reconcile with server updates. | The server checks positions against 7.5 m/s horizontally and 24 m/s vertically, with up to two seconds of catch-up. It cannot verify the full collision path. |
| 8. Regroup | Let the server disable manual regroup or configure its delay. Enforce the policy for both the shortcut and the pause menu. Have the server choose a safe landing beside a living teammate. | The client times the one-second shortcut. The menu acts immediately. The server checks a four-metre landing radius and a 1.8-second cooldown. |
| 9. Access | Support trusted LAN, encrypted invite-only games over LAN or Internet, and encrypted public servers with player authentication and moderation controls. | Trusted LAN only. The transport has no encryption or player authentication. |

## Proposed defaults still open for review

- **Victory** — Queue the next campaign mission and respect the start mode. A manual server waits for the console or an operator.
- **Empty server** — Pause for ten minutes, then reset to the lobby if nobody rejoins.
- **Regroup** — Enable it with a one-second delay for both ways of requesting it.
- **Access** — Start in LAN mode. Require the operator to enable Internet access explicitly.
