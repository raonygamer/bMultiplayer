# bMultiplayer

A native bFoundry mod for campaign networking on bRunner. The host assigns up to seven guest slots and routes participant traffic. One instance owns the UDP socket. Other mods access it through [the SDK](include/multiplayer/API.hpp).

## Running

Build with a recursive bRunner checkout adjacent to this repository. Set `BRUNNER_SOURCE_DIR` at configure time for a different checkout.

```sh
cmake --preset linux-release
cmake --build --preset linux-release --parallel "$(( $(nproc) * 4 / 5 ))"
ctest --test-dir out/build/linux-release --output-on-failure
```

Import the resulting bmultiplayer .bmod through MODS. With no configuration it stays offline and opens no socket. Open **MULTIPLAYER** directly below the original campaign button. Choose **CREATE SERVER**, confirm the port and select a mission. Hosting through this menu listens on all IPv4 interfaces. On a trusted LAN, use **JOIN SERVER** and select an advertised game, or use **DIRECT CONNECT** with its IPv4 address and port. To edit a number, confirm it, move left or right between digits and change digits with up or down. Confirm to apply, Back to cancel. **LEAVE SERVER** closes the session. The game keeps running when a host or guest window loses focus. Leaving the session restores your current pause preference.

Guests regroup near the host when the mission loads. Use **REGROUP** on the pause menu to rejoin a teammate in the same unit. If someone falls, stand within 2.4 metres and hold **Interact** for 2.5 seconds. Moving out of reach or releasing the button cancels the rescue. Downed players can watch their teammates and switch views using the weapon controls. Reaching the next checkpoint can also bring a teammate back. If the squad falls, the host chooses how to retry. Quitting as a guest leaves the party. When the host quits a mission, everyone returns to the room. After a win the host sends the final objective totals before each player finishes the normal results and save screens. Personal statistics stay local. The host can choose the next mission while the guests finish saving.

For scripted testing, create `mods/data/bmultiplayer/session.json` before launching.

```json
{"role":"host","address":"127.0.0.1","port":45410,"name":"Host"}
```

Use `"role":"guest"` on the other copy with a different name. For trusted LAN tests use the host's LAN IPv4 address in both files. The host binds that interface. Use separate profiles. Both copies need the same retail revision. Do not expose this port to the Internet. UDP traffic is unauthenticated and unencrypted.

## Scope

A guest on the title menu follows the host into the active level. The regular campaign button leaves the session and keeps the original mission selector. The mod samples BLACK's pose, motion, equipped weapon, streaming state and mission metadata. Player and enemy poses share a 30 Hz schedule. Each send uses the current frame, with at most one update per rendered frame. Other mods can read the latest remote state. The host responds to discovery, repeats the roster every 500 ms and releases silent slots after 15 seconds. Guests reconnect automatically. An interruption preserves the attached mission, while a replacement host starts a fresh load even at the same address and checkpoint. Samples expire after two seconds without updates.

The host runs AI. Guests drive corresponding native actors from 30 Hz snapshots by script key. While connected, guests defer local spawns to the host and use loaded mission definitions to fill missing actors. Disconnecting restores local AI and spawning. Each game reserves seven additional controllers, behaviours and collision registrations for the other players. All sixteen mission AI slots remain available. BLACK still constructs the characters, registers them with the solver and processes their collisions. Leaving the room returns the original living list. On a build without the required sites, partners borrow spare slots and give them back to mission spawns. Squad bodies are excluded from enemy searches even in missions with only hostile models. Primary bullets use the original spread and the receiving game's own weapon definitions. Remote shots use the partner's voice, third-person flash and tracer. Enemy hearing runs on the host. On a counted magazine the guest stops firing at the host's remaining round count. The host sends confirmed deaths back through BLACK's native death handler. Mission restarts and unit changes follow the host. One-shot scripts follow the host's firing order when a guest arrives after the team has left the trigger. Guests restore the host's objective table, mission counters and collected items before accepting new world events. Each secondary objective action counts once across the party. Health and ammunition stay local. Hand grenades, launcher rounds and rockets run through each game’s projectile pool. The host verifies guest melee against live enemy positions. Broken objects persist for late joiners and stream back in with their unit. When a teammate reaches the next area, the other copies activate it too. An advance waits for the remaining players before unloading the previous area. Backing out through the doorway cancels the request. Downed players rejoin at a clear landing by a surviving teammate. There is no public matchmaking service.

## Live campaign tests

Use a separate Linux Release staging directory with `-DBMULTIPLAYER_BUILD_SCENARIOS=ON`. This adds a write-enabled debugger command for tests only. Keep it off in distributed builds. The test uses a Linux bRunner checkout, Python 3, gamescope, Xwayland and XTest. It copies an existing player profile, uses private displays and defaults to loopback. The opt-in `--scenario lobby` test exercises the real title, LAN browser, direct address editor, leave, rejoin and mission selection. Run it alone on an isolated network with port 45410 free. It binds the host to all interfaces and broadcasts like a player hosting from the menu. It needs a profile with a mission to continue.

```sh
python3 -B tests/coop/campaign.py --mods /path/to/staged/mods
python3 -B tests/coop/campaign.py --mods /path/to/staged/mods --gameplay
```

The second command also loads the local Gameplay+ multiplayer branch. Use `--scenario quit` or `--scenario abandon` to leave from play or the failed page, reuse the room and then have a guest leave alone. Use `--scenario results` or `--scenario wait` to let the host or guest finish saving first. Use `--scenario squad` to open eight games and a waiting ninth player, fill the mission's sixteen enemy slots, check all 23 physics registrations and landing positions, reuse a slot and remove the departing body on all copies. Use `--scenario link` for lossy loopback, one-way timeouts, a reconnect in each direction, duplicate shots and results when the reliable completion message is lost. Use `--scenario focus` to check background play and restore offline pause. Use `--scenario replacement` to relaunch the host on the same port while a guest is down. Use `--scenario collection` to share Veblensk objectives before and after joining and then reconnect with a fresh profile. The default scenario covers recovery and retry. Add `--scenario strike` for AI replication and melee in Veblensk, `--scenario firefight` for a two-way exchange with a host enemy, `--scenario contact` for autonomous enemy targeting, lethal fire and a field rescue, or `--scenario launch` to test explosives with two guests in Naszran Foundry. Use `--scenario pressure` to exercise both enemy scans, expired formation links and the native behaviour pool. Use `--scenario pause` to check that paused games skip old shots on resume. Use `--scenario gunfire` to count flash, sound, hearing and tracer submissions across three copies. `--scenario loadouts` switches a guest through all 17 guns and checks the host's hand attachments. Use `--scenario scenery` to replay more destruction than fits in a single reliable window and `--scenario compound` to check parts that move when a piece breaks. Use `--scenario scripts` for one-shot volumes, `--scenario late` to join after the team has left those volumes and again at a blocked doorway, or `--scenario checkpoint` for recovery at a streaming boundary. The `--scenario travel --level N` test moves the team through the mission's native streaming triggers. It checks both resident units at the finale. Level 0 has no streaming doors. Use `--runner` for a non-adjacent bRunner checkout. The disc and profile paths default to `run/game.iso` and `run/storage` there. Override them with `--game` and `--profiles`.

## SDK

Build the bMultiplayer target first, link `bMultiplayer::SDK` and declare a required dependency on `bmultiplayer` version `^0.1.28`. Call `MultiplayerQueryAPI(multiplayer::ABIVersion)` at startup. The pointer is borrowed through the dependent mod's Stop. All calls run on the title thread or during startup and teardown. Poll GetRoom and GetPlayer for current membership and snapshots. Use GetParticipant to distinguish successive occupants of a slot, GetSampleAge for the time since a snapshot arrived and GetPath to read any movement samples between updates.

Use [PartnerSlot and IsPartner](include/multiplayer/Partner.hpp) with a character’s script key to distinguish squadmates from AI. A mission may reuse an enemy model for a partner. GetParticipant identifies the current occupant of the returned slot.

To browse LAN rooms, call Start with Role::Discover, the target IPv4 address (255.255.255.255 for LAN broadcast), port and a local nickname. GetOffers returns up to 32 matching hosts. Copy your selection, call Stop and use Start with Role::Guest. No discovery packets are sent in normal offline play.

Publish and GetValue provide up to 16 distinct host-owned channels per session, each with up to 256 bytes. Choose a stable nonzero channel ID and version the payload. Two additional channels, `0x41524500` and `0x41524501`, are reserved for the current and adjacent units’ script histories. Empty values withdraw state. Guests cannot publish. Snapshots repeat for late joins and losses.

Before a guest loads a mission, the runtime publishes [MissionJoining](include/multiplayer/Mission.hpp) on bFoundry's event bus. Use the host sample and GetValue to prepare any rules that affect resource loading. If the matching values have yet to arrive, set Defer and return. The loader keeps servicing the network and tries again for up to 1.5 seconds. When Final is true, use local defaults for missing values. The retail silver and bonus M16A2 flags already follow the host.

Send and Receive operate on the campaign wire records described by [Packet.hpp](include/multiplayer/protocol/Packet.hpp). Shots and World accept one little-endian record without its leading four-byte serial. Each peer has a 32-record queue per direction and stream. A full queue applies backpressure. NPC carries up to 16 records of 76 bytes each. A full cast uses a 1244-byte UDP datagram. Older builds capped at 1170 bytes cannot receive that snapshot. Mission carries a host baseline up to 256 KiB in acknowledged 1100-byte chunks. Both require a ready peer on the same level. Read into a caller-owned buffer. A short buffer returns the required size without consuming data. Validate gameplay semantics and load epochs before applying records.

## Protocol credits

The campaign wire format and routing follow [BLACK-XBEMultiplayer, revision 646bf86](https://github.com/Peterson047/BLACK-XBEMultiplayer/tree/646bf860be6d7cfa8611f817df3a59ad59f26183/src/game/seamless) by Peterson Alves and [black-seamless-coop](https://github.com/MuriloDagustin/black-seamless-coop) by Murilo D'agustin. Their MIT notices ship under [licenses](licenses/). bMultiplayer adds host mod values as packet 128. The transport targets BKCO v19. Full cross-client campaign play has not been verified.
