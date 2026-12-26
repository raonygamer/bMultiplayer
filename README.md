# bMultiplayer

A native bFoundry mod for campaign networking on bRunner. The host assigns up to seven guest slots and routes participant traffic. One instance owns the UDP socket. Other mods access it through [the SDK](include/multiplayer/API.hpp).

## Running

Download the [universal bMultiplayer package](https://github.com/raonygamer/bMultiplayer/releases/latest) or build it locally. Use the same versions on each machine. Version 0.1.82 requires bRunner 1.1.1 and bFoundry 1.2.1 or newer with mod API 64. The [bRunner release](https://github.com/raonygamer/bRunner/releases/latest) includes bFoundry and offers a separate pack with the co-op mods.

Build with a recursive bRunner checkout adjacent to this repository. Set `BRUNNER_SOURCE_DIR` at configure time for a different checkout.

```sh
cmake --preset linux-release
cmake --build --preset linux-release --parallel "$(( $(nproc) * 4 / 5 ))"
out/build/linux-release/tests/brunner-tests --filter campaign
ctest --test-dir out/build/linux-release --output-on-failure
```

Import the resulting bmultiplayer .bmod through MODS. With no configuration it stays offline and opens no socket. Open **MULTIPLAYER** directly below the original campaign button. Choose **CREATE SERVER**, confirm the port and select a mission. Hosting through this menu listens on all IPv4 interfaces. On a trusted LAN, use **JOIN SERVER** and select an advertised game, or use **DIRECT CONNECT** with its IPv4 address and port. Select a field to type or paste an address such as `192.168.1.42:45410` or edit the port separately. Click to place the caret, drag or use Shift and the arrow keys to select, and press Enter to apply or Escape to cancel. On a controller, move around the keypad and select **OK** or press Start to apply. Back cancels the edit. **LEAVE SERVER** closes the session. The game keeps running when a host or guest window loses focus. Leaving the session restores your current pause preference.

The lobby starts with your operator name. Edit **CALLSIGN** to change it for this session. The title demo stays off while this menu is open. If players share a callsign, both the roster and mission markers add their seat numbers. Guests appear beside the host or on a clear part of the host’s trail, facing their teammate. Use **REGROUP** on the pause menu to rejoin a teammate in the same unit. In play, hold **J** or both stick clicks for one second. Rebind **REGROUP (HOLD)** in the keyboard or controller options. If someone falls, stand within 2.4 metres and hold **Interact** for 2.5 seconds. One hold can revive several teammates in reach. Each helper has independent progress, so stepping away only cancels your own hold. Downed players can watch their teammates and switch views using the weapon controls. Reaching the next checkpoint can also bring a teammate back. If the squad falls, the host chooses how to retry. Quitting as a guest leaves the party. When the host quits a mission, everyone returns to the room. After a win the host sends the final objective totals before each player finishes the normal results and save screens. Personal statistics stay local. The host can choose the next mission while the guests finish saving.

The host's pause stops the mission for the entire squad. Guests can still open the pause menu and change options. Closing it returns to **PAUSED BY HOST** until the host resumes. If the host resumes while you’re in a menu, the mission continues behind it. Opening a guest menu on its own always leaves the mission running.

Open **SERVER RULES** in the lobby or the host's pause menu. Only the host can change the rules. **INFINITE AMMO** applies immediately. **M16A2** controls the starting rifle on the next mission load. **CAMPAIGN** uses the host's existing reward settings. **EXCLUSIVE PICKUPS** assigns each physical item to the first player to collect it. You can change that behavior separately for weapons, ammunition, health kits and suppressors. Mission objectives always count for the squad.

**FRIENDLY FIRE** starts off. Turning it on permits shots, melee and explosives between players. Campaign allies keep their existing protection. **ENEMY DAMAGE** scales attacks on players. **ENEMY HEALTH** applies when a soldier spawns. Both range from 0.25× to 4×.

**ENEMY WAVES** ranges from 0.25× to 3×. At 2×, clear an extra wave, then face the original attack after a 2.5 second break. At 3× there are two extra waves. The host preserves the timing between arrivals. Only the original attack fires the mission's death triggers. Fractional settings apply across whole waves. Reducing the multiplier never skips a scripted objective. Unlimited spawns stay under campaign control. A blocked point or full AI pool can limit extra arrivals. Use the same build on every machine.

Press **I** or **Back + D-pad Up** to open the inventory during a mission. Select a weapon, ammo box, grenade, kit or detached suppressor and confirm to drop it. **B** or **Back + D-pad Down** puts away and drops your current weapon directly. Both actions can be rebound under **INPUT**. Keep one weapon equipped. Use **Interact** to take a weapon. Walk over supplies to collect them. The inventory leaves the world running.

For scripted testing, create `mods/data/bmultiplayer/session.json` before launching.

```json
{"role":"host","address":"127.0.0.1","port":45410,"name":"Host"}
```

The host can also set `"infinite_ammo"`, `"m16a2"`, `"friendly_fire"` and `"exclusive_pickups"` to `true` or `false`. Omit a reward to use the campaign setting. Physical items are exclusive by default. The numeric keys are `"enemy_damage"`, `"enemy_health"` and `"enemy_count"` (the wave multiplier).

Use `"role":"guest"` on the other copy with a different name. For trusted LAN tests use the host's LAN IPv4 address in both files. The host binds that interface. Use separate profiles. After profile selection both copies go directly to the configured room. Both copies need the same retail revision. A room marked **DIFFERENT REGION** uses the other release of BLACK. **NO RESPONSE** means no admission reply in five seconds. Guests retry automatically, including while a server is full. Do not expose this port to the Internet. UDP traffic is unauthenticated and unencrypted.

## Scope

A guest on the title menu follows the host into the active level. The regular campaign button leaves the session and keeps the original mission selector. The mod samples BLACK's pose, motion, equipped weapon, streaming state and mission metadata. Player and enemy poses share a 30 Hz schedule. Each send uses the current frame, with at most one update per rendered frame. Other mods can read the latest remote state. The host responds to discovery, repeats the roster every 500 ms and releases silent slots after 15 seconds. Guests reconnect automatically. A downed guest waits for the same host during an interruption and can still be revived when play resumes. A replacement host starts a fresh load even at the same address and checkpoint. Samples expire after two seconds without updates.

The host runs AI. A guest holds its last enemy positions if the host pauses or character updates stall for 250 ms. It only resumes local AI after losing authority for that mission area. Enemy updates carry the streaming unit and both players’ load numbers so a late packet cannot bring back enemies from the last checkpoint attempt. Guests drive corresponding native actors from 30 Hz snapshots by script key. While connected, guests defer local spawns to the host and use loaded mission definitions to fill missing actors. Disconnecting restores local AI and spawning.

Each game reserves seven additional controllers, behaviours and collision registrations for the other players. All sixteen mission AI slots remain available. BLACK still constructs the characters, registers them with the solver and processes their collisions. Leaving the room returns the original living list. On a build without the required sites, partners borrow spare slots and give them back to mission spawns. Squad bodies are excluded from enemy searches even in missions with only hostile models.

Partners send their camera and first-person wrist poses. Each machine places the hands on the world weapon and solves the soldier’s elbows locally. The leg animation keeps its strafe direction while the gun follows the sights. Enemy and squad actions use first-person firing and reload tracks read from the local disc. A missing track keeps the native animation. Hit reactions, melee and grenade throws stay under BLACK’s control.

Primary bullets use the original spread and the receiving game's own weapon definitions. Remote shots use the partner’s voice and the gun’s animated muzzle for flashes and tracers. Hit detection keeps the original pellet paths. Enemy hearing runs on the host. On a counted magazine the guest stops firing at the host's remaining round count. The host sends confirmed deaths back through BLACK's native death handler. The firing player gets kill credit, including the original category for melee, headshots and explosions. When BLACK reuses a spawn, a late death or melee request only affects its original occupant.

Mission restarts and unit changes follow the host. One-shot scripts follow the host's firing order when a guest arrives after the team has left the trigger. Guests restore the host's objective table, mission counters and collected items before accepting new world events. Each secondary objective action counts once across the party. Health and ammunition stay local.

Hand grenades, launcher rounds and rockets use each game’s native projectile pool. Each projectile launches immediately. BLACK calculates its flight, bounces and fuse. The host confirms the explosion point. A guest that hits something first waits up to 320 ms of simulation time for the answer, then uses its own contact. Late replies cannot detonate a reused slot. The host verifies guest melee against live enemy positions. Broken objects persist for late joiners and stream back in with their unit. When a teammate reaches the next area, the other copies activate it too. An advance waits for the remaining players before unloading the previous area. Backing out through the doorway cancels the request. Downed players rejoin at a clear landing by a surviving teammate. There is no public matchmaking service.

## Live campaign tests

Tests use a Linux bRunner checkout, Python 3, gamescope, Xwayland and XTest. Each player gets a private display and disposable copy of the profile. Tests use loopback by default. The native menu tests host on all IPv4 interfaces. Run them on a trusted, isolated network.

When you supply archives, the test takes one private, read-only copy of each file and hard-links it into each player's mods folder where supported. Settings, caches and saves stay separate. Set `TMPDIR` to a larger filesystem if your temporary directory cannot hold the packages.

To test the unpacked Release build, use a profile with a mission to continue. The `release` scenario leaves debugger writes off and starts both players without a session file. It loads bAudio and bGraphics when present, using low graphics settings. Omit `--gameplay` to run without Gameplay+.

```sh
python3 -B tests/coop/campaign.py --scenario release --mods ../bRunner/run/mods --gameplay
```

For an archive run, pass trusted first-party files directly. Include bFoundry and bMultiplayer once each. The test enables the supplied mods, including Gameplay+ when present. It checks the startup versions and verifies that the loader left the archives in place without extracting mod directories.

```sh
python3 -B tests/coop/campaign.py --scenario release --mods /path/to/runner-mods.bpack /path/to/baudio.bmod
```

All other scenarios require a separate Linux Release staging directory with `-DBMULTIPLAYER_BUILD_SCENARIOS=ON`. This adds a write-enabled debugger command for tests only. Keep it off in distributed builds.

```sh
python3 -B tests/coop/campaign.py --mods /path/to/staged/mods
python3 -B tests/coop/campaign.py --mods /path/to/staged/mods --gameplay
python3 -B tests/coop/campaign.py --mods /path/to/staged/mods --scenario launch --guest-fps 20
```

Add `--gameplay` to load Gameplay+ from a staging directory. Use `--runner` for a non-adjacent bRunner checkout. The disc and profile paths default to `run/game.iso` and `run/storage` there. Override them with `--game` and `--profiles`.

### Choosing a scenario

Pass one name to `--scenario`. For example, run `--scenario story --level 3` to finish Naszran Foundry. The story tests use debugger movement, invulnerability and scripted damage to exercise the native areas, objectives, results and save flow. They compare the live counters before either player leaves the mission.

| Campaign | What the test checks |
| --- | --- |
| `first-run` | Use two empty profiles, connect by address on a custom port, finish Veblensk and restart each copy to verify its own save. Allow about five minutes for the opening credits and the mission. |
| `campaign` | Create a LAN room through MULTIPLAYER and finish all eight missions on Easy without restarting either copy. Use a profile with all missions open and allow about ten minutes. |
| `campaign-link` | Host on a custom port. Route the guest through loopback with 9% packet loss, duplicates, reordering and 12–79 ms of one-way delay for all eight missions and saves. |
| `story` | Finish one mission. Treneska runs its three defence waves. Spetriniv starts the final objective in the adjoining unit and goes through the ending movie and credits. |
| `waves` | Defend Treneska at 2×. Match both appearances of all twenty attackers on the host and guest, then finish the mission. |
| `travel` | Cross the native streaming doors with alternating leaders. Check both resident units at the finale. |
| `street`, `finish` | Let the guest or host reach Veblensk’s exit through nine areas while the other stays at spawn. Check for duplicate credit during the fade. |
| `black-ops` | Split all eight Veblensk secondary objectives and finish on Black Ops. |
| `demolition` | Join Foundry after the targets are destroyed. Check their states, lead the exit and save all three profiles. |
| `scripts`, `late` | Share one-shot scripts, join after everyone leaves the trigger and join again at a blocked doorway. |
| `checkpoint` | Regroup a downed player at a streaming boundary while the other is waiting for another unit. |
| `boundary-loss` | Lose contact while a guest waits at a door, restore the patrol and verify that leaving the session releases the host. |
| `door-regroup` | Regroup away from a door, send the host through alone, then cross together. The host must wait for a fresh guest crossing. |
| `scenery`, `compound` | Replay more destruction than fits in a single reliable window. Verify component indices after a piece breaks. |

Use `--level` with `story` or `travel`. The mission IDs in campaign order are 0, 1, 5, 3, 4, 6, 7 and 8. Level 0 has no streaming doors.

| Room and recovery | What the test checks |
| --- | --- |
| `release` | Use the actual title, mission and pause menus. Leave and rejoin an active mission twice, once through discovery and once by address. Check guest placement, uninterrupted host play and a shared return to the room. |
| `lobby`, `idle`, `configured` | Enter through the native title menu or a session file. Wait past the demo timer, then check that the host can launch and the demo returns after leaving. |
| `revision` | Supply `--other-game /path/to/other-release.iso`. A different retail release stays visible on LAN, cannot take a seat and gets a reason on direct join. |
| `full-room` | Fill the lobby before the host selects Foundry. Check the simultaneous load and all 23 characters after the final wave spawns. Requires Foundry unlocked. |
| `squad` | Start eight copies and a ninth waiting player. Check 16 enemies, 23 physics registrations, landing positions, departures and slot reuse. |
| `squad-story` | Finish Foundry with eight players. Vary the last player at each door and verify all eight saves. |
| `recovery` (default), `team-rescue` | Recover from a wipe, interrupt a second helper, revive two teammates together and handle a late landing collision. |
| `continuation`, `retry-loss` | Choose Continue Mission after a three-player wipe. Withhold the retry message from a late joiner until the new attempt is playable. |
| `regroup`, `focus` | Verify the landing heading, pause menu, health-pack key and remapped hold controls. Verify background play and the return of offline pause. |
| `quit`, `abandon` | Leave play or the failure screen, reuse the room and let a guest leave independently. |
| `results`, `wait` | Save in both orders, including a host starting the next mission before the guest finishes. |
| `link` | Lose, reorder and duplicate packets, resume a downed player and recover a missing completion message. |
| `silence` | Delay the first enemy snapshot until the guest opens a menu under host pause. Check that new actors stay still, then interrupt enemy updates and all downstream traffic separately. |
| `replacement` | Restart the host on the same port while a guest is down. |
| `collection`, `crossing` | Collect intel or enter and leave the exit during an outage. Verify the recovered event and check the intel with a fresh profile. |

Run only one of `campaign`, `release`, `lobby`, `idle` and `revision` at a time. These tests use LAN discovery on UDP port 45410. The `first-run`, `campaign-link` and `full-room` tests host through the menu on an available port and connect over loopback.

| Combat | What the test checks |
| --- | --- |
| `rules` | Clear two waves of six in Foundry. Verify the last kill gates the next wave, friendly fire in both directions and host rules across unit boundaries. |
| `contact`, `firefight`, `strike` | Exercise autonomous targeting, lethal fire and field rescue on Hard, a two-way firefight and guest melee. |
| `retarget` | Alternate the two exposed players in Veblensk. Check the enemy's choice, actual shots, replicated aim and ammunition. |
| `pressure` | Exercise enemy scans, expired formation links and the native behaviour pool. |
| `launch`, `grenades`, `explosives`, `debris`, `blast-loss` | Compare flight and exact impact coordinates across three games, swap shooters, hit a target beside a falling body and delay a rocket verdict past its timeout. Check for a duplicate blast and verify who gets credit. |
| `credit`, `respawn` | Delay death records until the victim disappears or a replacement occupies the same spawn. |
| `gunfire`, `pause` | Count flash, sound, hearing and tracer submissions on three copies. Check live fire through a guest menu, blocked movement and both orders of host and guest pause. |
| `pause-join` | Join and quit a paused mission while a second guest is changing options. Verify that the host still controls both clocks. |
| `voices`, `squad-voices` | Check that all 17 weapons reach positional playback with positive gain. Fire as the guest and trigger the native report on stationary enemy and squad characters. |
| `inventory` | Exchange a partial ammo stack and a gun, race for a mission kit and let a late joiner pick up that kit after a drop. |
| `retained` | Drop a gun at a streaming door, cross, join late and recover the original magazine. |
| `readmission` | Time out with a dropped weapon on the ground and recover a single copy on reconnect. |
| `drops` | Follow a thrown weapon to rest beside first aid. Check full health, Interact and knockdown while delaying grants. Verify the surviving teammate can recover the kit. |
| `interrupted-drop` | Knock down a guest mid-drop. Check that the host releases the reservation and the guest keeps both weapons and their rounds. |
| `enemy-loot`, `host-loot` | Fill the pickup pool, then have the guest or host kill an enemy far from the other player. Compare the drops after a late join. For a host kill, have the distant guest collect the rifle and verify its magazine and ownership on all three copies. |
| `soldier` | Replace a Veblensk patrol rifle with a pistol. Observe the shot, detached magazine, return to a two-handed grip and next shot on both machines. |
| `gestures`, `loadouts` | Check fire, reload, melee and throw requests on the animation rig. Switch through all 17 guns and check models, voices and wrist placement. |

## SDK

`bMultiplayer::SDK` gives native mods the [public headers](include/multiplayer) and the shared library that owns the live session. Use the query API for session access. Code that calls C++ helpers directly, such as [JointTrack](include/multiplayer/campaign/JointTrack.hpp) or [PlayerTrack](include/multiplayer/campaign/PlayerTrack.hpp), should use the same SDK revision and toolchain as the installed mod.

Build the bMultiplayer target first, link `bMultiplayer::SDK` and declare a required dependency on `bmultiplayer` version `^0.1.53`. Call `MultiplayerQueryAPI(multiplayer::ABIVersion)` at startup. The pointer is borrowed through the dependent mod's Stop. All calls run on the title thread or during startup and teardown. Poll GetRoom and GetPlayer for current membership and snapshots. Use GetParticipant to distinguish successive occupants of a slot, GetSampleAge for the time since a snapshot arrived and GetPath to read any movement samples between updates.

Use [PartnerSlot and IsPartner](include/multiplayer/Partner.hpp) with a character’s script key to distinguish squadmates from AI. A mission may reuse an enemy model for a partner. GetParticipant identifies the current occupant of the returned slot.

To browse LAN rooms, call Start with Role::Discover, the target IPv4 address (255.255.255.255 for LAN broadcast), port and a local nickname. GetOffers returns up to 32 matching hosts. Copy your selection, call Stop and use Start with Role::Guest. No discovery packets are sent in normal offline play.

Publish and GetValue provide up to 16 distinct host-owned channels per session, each with up to 256 bytes. Choose a stable nonzero channel ID and version the payload. The campaign reserves four additional IDs. `0x41524500` and `0x41524501` hold the two resident units’ script histories, `0x574F4C46` carries mission decisions and `0x43525353` advertises support for guest crossings. Empty values withdraw state. Guests cannot publish. Snapshots repeat for late joins and losses.

Before a guest loads a mission, the runtime publishes [MissionJoining](include/multiplayer/Mission.hpp) on bFoundry's event bus. Use the host sample and GetValue to prepare any rules that affect resource loading. If the matching values have yet to arrive, set Defer and return. The loader keeps servicing the network and tries again for up to 1.5 seconds. When Final is true, use local defaults for missing values. The retail silver and bonus M16A2 flags already follow the host.

Send and Receive operate on the campaign wire records described by [Packet.hpp](include/multiplayer/protocol/Packet.hpp). Shots and World accept one little-endian record without its leading four-byte serial. Each peer has a 32-record queue per direction and stream. A full queue applies backpressure. NPC carries up to 16 records of 76 bytes each. A full cast uses a 1244-byte UDP datagram. Older builds capped at 1170 bytes cannot receive that snapshot. Mission carries a host baseline up to 256 KiB in acknowledged 1100-byte chunks. Both require a ready peer on the same level. Read into a caller-owned buffer. A short buffer returns the required size without consuming data. Validate gameplay semantics and load epochs before applying records.

## Protocol credits

The campaign wire format and routing follow [BLACK-XBEMultiplayer, revision 646bf86](https://github.com/Peterson047/BLACK-XBEMultiplayer/tree/646bf860be6d7cfa8611f817df3a59ad59f26183/src/game/seamless) by Peterson Alves and [black-seamless-coop](https://github.com/MuriloDagustin/black-seamless-coop) by Murilo D'agustin. Their MIT notices ship under [licenses](licenses/). bMultiplayer adds host mod values as packet 128. Hosts advertise support for reliable area crossings on the `CRSS` channel. Only guests that receive this advertisement send world operation 7 with the script key and both endpoints. The host checks the mission, unit and trigger before testing that movement in BLACK.

Peers set `Player::ImpactReports` in the state record to accept world operation 8. The host sends the contact point and, for rockets, the impact direction and effect selection. The tag combines the shooter’s session identity and a counter shared by both projectile pools. A host also publishes `GRND` when it handles grenade contacts. A guest that sees only rocket support continues to simulate grenades locally. The transport targets BKCO v19. Full cross-client play with the reference executable remains unverified.
