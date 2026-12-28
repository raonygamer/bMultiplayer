# Campaign server decisions

**bMultiplayer 0.3.26 defaults to trusted LAN play.** See the [running instructions](../README.md#running) for the current build. The decisions below describe the intended behavior. The last column tracks implementation on dev.

All modes require the same BLACK revision, protocol, bRunner, bJIT, bKRNL, bFoundry, bMultiplayer and loaded mod versions. Matching self-reported versions does not authenticate a player.

## Dedicated server

| Decision | Selected behavior | On dev |
| --- | --- | --- |
| 1. Mission start | **Manual by default.** The console or an operator selects and starts a mission. Allow automatic start on the first join. The server console can grant and revoke operator status with `op` and `deop`. | Implemented with console commands, private operator grants and a native SERVER CONTROL menu. |
| 2. Squad wipe | **Retry the latest checkpoint by default.** Restart the mission if no checkpoint exists. Allow a full restart or an operator decision instead. | Implemented via the title’s checkpoint and restart paths. |
| 3. Victory | **Queue the next campaign mission by default.** Let guests finish saving and respect the manual or automatic start setting. After the finale, return to the lobby and wait for the console or an operator, even in automatic mode. Operators can instead choose to repeat a mission, select one manually or use a playlist. | Implemented with the title's mission order and optional operator playlists. |
| 4. Empty server | **Pause indefinitely by default.** When the last player disconnects mid-mission, keep the room reachable and resume when a player rejoins. Operators can instead reset after a grace period, reset immediately or keep the mission running. | Implemented using the title’s pause request. Rejoining continues the same attempt. |

## Players and networking

| Decision | Selected behavior | On dev |
| --- | --- | --- |
| 5. Capacity | Support **eight human players** on both server types. Separate the simulation identity, seat limit and actor capacity so the protocol can grow beyond eight. | Both modes admit eight humans. The dedicated server keeps route zero for simulation and reserves eight partner slots alongside the sixteen mission AI controllers. |
| 6. Unit transitions | Always wait for the squad before unloading the previous area. Keep the existing rules for downed players. | The server holds the streaming boundary and confirms each player’s arrival, including players it landed beside a waiting teammate. A silent guest retains their place, and the server waits for contact or departure before unloading the area. |
| 7. Movement | Prioritize server authority. The server simulates player inputs and resolves collisions. Clients predict movement and reconcile with server updates. | The server drives a separate native character from each admitted guest's inputs. The guest reconciles its own prediction against the server's collision result. |
| 8. Regroup | **Enabled by default with a one-second delay** for both the shortcut and the pause menu. The server enforces the delay and chooses a safe landing beside a living teammate. Operators can change the delay or disable manual regroup. | The host times both requests and tests floor, clearance and occupancy. Change REGROUP in SERVER RULES or set `regroup` and `regroup_delay_ms` in the server configuration. |
| 9. Access | **Trusted LAN only by default.** Internet access requires explicit opt-in. Support encrypted invite-only games over LAN or Internet and encrypted public servers with player authentication and moderation controls. | Private and public rooms use bFoundry’s authenticated TLS and DTLS connections. The host can disconnect a guest or ban an installation key. See [network access](../README.md#network-access). |
