# bMultiplayer

Play BLACK’s campaign with up to eight people. One player can host while playing, or you can run a dedicated server with all eight seats available. Both modes work with stock BLACK and bFoundry.

## Running

Each player needs their own copy of BLACK, the same bRunner build and matching active mods. Use bFoundry 1.4.34 or a later 1.x release. bRunner 1.1.5 ships with 1.4.31, so install the newer bFoundry alongside bMultiplayer or use the matching mod pack. Put each `.bmod` in `mods/` or import it through **MODS**, then restart bRunner. Open **MULTIPLAYER** below the campaign option.

F7 requires `--cheats` at launch. Joining a room closes the workspace and disables F7, including for operators. A guest returns to the launch setting on disconnect. The authenticated loopback HTTP debugger has separate startup flags. The server checks gameplay requests even if a guest can edit local memory.

| What you want to do | Choose in MULTIPLAYER |
| --- | --- |
| Host on a trusted LAN | **CREATE SERVER → START SERVER → SELECT MISSION** |
| Find a local game | **JOIN SERVER** and select the host |
| Join by local address | **DIRECT CONNECT** and enter the host’s IPv4 address and port |
| Host a private game | **CREATE SERVER**, set **ACCESS** to **INVITE ONLY**, then **START SERVER → COPY INVITE** |
| Join with a link | **PASTE INVITE** or Ctrl+V, for both invites and public server links |

The host picks the mission. Guests follow automatically, including players who join during a mission. LAN is the default and uses unencrypted traffic on your local network. For Internet play, set **LINK ADDRESS** to a reachable IPv4 address and make the listening port reachable over TCP and UDP. No port changes are needed between machines that can already reach each other.

If a join fails with a version mismatch, compare the BLACK revision, bRunner, bJIT, bKRNL, bFoundry and the list of enabled mods with the host. Admission checks the campaign protocol and each loaded mod’s identity and version before assigning a seat. Disabled packages do not participate.

The mission results screen shows each player’s **K/D** beside the objectives. The host counts enemy kills and records one death each time a player goes down. Reviving a player keeps that death on the scorecard. A checkpoint retry keeps the totals. Restarting the mission clears them.

### Lobby controls

Hosting from the menu listens on all IPv4 interfaces using port 45410 by default. Staying offline opens no game socket. Select a field to type or paste an address such as `192.168.1.42:45410` or edit the port separately. Click to place the caret, drag or use Shift and the arrow keys to select, and press Enter to apply or Escape to cancel. On a controller, move around the keypad and select **OK** or press Start to apply. Back cancels the edit. **LEAVE SERVER** closes the session. The game keeps running when a host or guest window loses focus. Leaving the session restores your current pause preference.

The lobby starts with your operator name. Edit **CALLSIGN** to change it for this session. The title demo stays off while this menu is open. If players share a callsign, both the roster and mission markers add their seat numbers. Guests appear beside the host or on a clear part of the host’s trail, facing their teammate. Use **REGROUP** on the pause menu to rejoin a teammate in the same unit. In play, hold **J** or both stick clicks for one second. Rebind **REGROUP (HOLD)** in the keyboard or controller options. If someone falls, stand within 2.4 metres and hold **Interact** for 2.5 seconds. One hold can revive several teammates in reach. Each helper has independent progress, so stepping away only cancels your own hold. Downed players can watch their teammates and switch views using the weapon controls. Reaching the next checkpoint can also bring a teammate back. If the squad falls, the host chooses how to retry. Quitting as a guest leaves the party. When the host quits a mission, everyone returns to the room. After a win the host sends the final objective totals before each player finishes the normal results and save screens. Personal statistics stay local. The host can choose the next mission while the guests finish saving.

### Squad chat

Press **Y** to type or **/** to start a command. You can also select **SQUAD CHAT** in a room. During a mission, double-tap the touchpad to open the keypad or bind **SQUAD CHAT** to a controller button in the input menu. Move with the D-pad, select characters with A, send with Start and cancel with B. On a keyboard, use Enter to send and Escape to cancel. Chat leaves the mission running. Page Up, Page Down and the mouse wheel scroll the last 32 lines.

| Input | Effect |
| --- | --- |
| `/help`, `/players` | Show available commands or list the current players and their seat numbers. |
| `/w 1 ready` | Send “ready” to the player in seat 1. The server relays the whisper only to that player and the sender. |
| `/mute 1`, `/unmute 1` | Mute or restore that player's voice and chat locally. A replacement in the same seat starts unmuted. |
| `/clear` | Clear your own history. |
| `//text` | Send a line beginning with a literal slash. |
| `/kick 1`, `/ban 1` | Host only. A persistent ban requires an authenticated player key. |
| `/start [level] [difficulty]`, `/retry`, `/restart`, `/lobby` | Dedicated server operators can request mission changes. The server checks operator status before applying the request. |

The listen host is seat 0. Guests use seats 1–7, or 1–8 on a dedicated server. If the roster changes while you type, check `/players` before addressing a replacement. Messages are limited to 120 printable characters and 192 UTF-8 bytes in BLACK’s Western alphabet. Each player can send four lines in a burst, then one per second. Chat history ends when you leave. The server can read whispers, and LAN traffic is unencrypted.

### Squad radio

Hold **K** or the controller touchpad to talk. Rebind **PUSH TO TALK** in the input menu. **AUDIO → SQUAD RADIO** also offers **VOICE ACTIVATION** and **LISTEN ONLY**. Activation sends speech above the threshold, including the previous 40 ms. Choose a microphone under **INPUT DEVICE**. Voice works in the lobby, menus, inventory, spectator view and during a pause. Typing in a text field cannot key the microphone. Push-to-talk requires focus. With voice activation selected, **BACKGROUND MIC** is on by default, so the room can hear you while you use other apps. Turn it off to stop capture on focus loss. Leaving the room or switching to listen only always stops capture. Android asks for microphone access on first use.

A speaking teammate has three short bars beside their callsign. **RADIO** marks distant speech. Each marker shows the held weapon, health and up to three kits. A speaker without a marker appears in a separate line. Markers show metres at 10 m and beyond, and always show the distance to a downed or offscreen player.

Within 50 m in the same unit you hear each teammate from their position. Beyond that, their voice fades to a centered radio signal. Walk back within 45 m to return to directional speech. Both routes feed the listener’s current room effect. When BLACK leaves that effect muted, short collision probes around the listener select a voice-only response for open ground, partial cover, small rooms or large interiors. Adjust the range, microphone gain, threshold, playback volume, reverb and radio filter locally. Set the range to zero for radio only.

**RADIO FILTER** narrows the speech band for distant voices and uses the static before and after Treneska transmissions from your own disc. The opening ducks under the first word and a fresh transmission cuts off the closing burst. If neither recording matches, the filter passes speech without adding static. Nearby voices stay clear.

Voice goes to the whole squad through the host. A dedicated server relays the packets without opening an audio device. Use `/players` and `/mute 2` to silence one seat locally. Trusted LAN traffic includes unencrypted voice. Invite and public servers use the same protected links for radio as for gameplay.

Open **MANAGE SQUAD** in the lobby or pause menu. Select your own callsign to change radio settings, or select a teammate to adjust their volume or mute them. Muting hides their chat and silences their voice and shared audio for you. A new player taking the same seat starts at normal volume.

### Screen sharing

Open **MANAGE SQUAD → SCREEN SHARE**. Choose 360p, 720p, 1080p or 1440p and 15, 30 or 60 fps. Audio starts off. Enabling system audio may include sounds from other apps, even when you select a single window. Select **SHARE SCREEN**, then approve a window or display in the system picker. **STOP SHARING** releases the source. Leaving the room ends the share.

Choose a player marked **SHARING** and select **WATCH SCREEN**. **WATCH** plays the available tracks. **VIDEO ONLY** skips sound, and **AUDIO ONLY** leaves the video decoder idle. Use **STOP WATCHING** to unsubscribe. Fullscreen viewing works in the lobby, the pause menu and spectator mode. Confirm while watching to pin the picture so it stays visible during play. Choose one of four corners under **POSITION**. In the menu, the picture docks above the prompts.

The host forwards each track only to subscribers. With no viewers the encoder idles. A dedicated server forwards compressed media without decoding it. Use a trusted LAN or protected room, since a LAN room carries unencrypted media. The host can access all media it relays.

Linux uses the desktop portal, PipeWire and system FFmpeg. Release builds support libavcodec 60–63. Windows uses Windows Graphics Capture and Media Foundation. On Android, starting a share needs an APK with MediaProjection support. Replacing a mod cannot add its foreground service to an older APK. The source tries hardware H.264 encoding first. Available options depend on the system codecs and picker.

### Playing together

Press **Esc** or **Start** to open your own menu. The mission keeps running, even for the host. To stop the whole squad, the host selects **PAUSE GAME** below **CONTINUE**. Choose **CONTINUE** or go back to resume. Guests can still manage their squad and change options while the host has paused. Closing a guest menu returns to **PAUSED BY HOST** until the host resumes. If a guest stays in a menu, the mission resumes behind it.

Open **SERVER RULES** in the lobby or the host's pause menu. Only the host can change the rules. **INFINITE AMMO** applies immediately. **M16A2** controls the starting rifle on the next mission load. **CAMPAIGN** uses the host's existing reward settings. **EXCLUSIVE PICKUPS** assigns each physical item to the first player to collect it. You can change that behavior separately for weapons, ammunition, health kits and suppressors. Mission objectives always count for the squad.

**FRIENDLY FIRE** starts off. Turning it on permits shots, melee and explosives between players. Campaign allies keep their existing protection. **ENEMY DAMAGE** scales attacks on players. **ENEMY HEALTH** applies when a soldier spawns. Both range from 0.25× to 4×.

**ENEMY WAVES** ranges from 0.25× to 3×. The host groups entrances opened by the same script event. Opening formations share a mission counter. Lone guards and patrols with their own refill timers keep their normal schedule. At 2×, clear the entire extra wave, then face the original attack after a 2.5 second break. At 3× there are two extra waves. The host preserves the timing between arrivals. Only the original attack fires the mission's death triggers. Fractional settings apply across whole waves. Reducing the multiplier never skips a scripted objective. Unlimited spawns stay under campaign control. Use the same build on every machine.

A scripted attack keeps its reinforcements queued while soldiers in the same wave are fighting. If a player or another actor blocks an entrance for 2.5 seconds past the scheduled arrival, a bonus soldier can enter through a nearby cleared entrance from that same attack. The server checks for space again and keeps the soldier’s original equipment and orders. If no soldier from the wave is active and the entrance stays blocked for 20 seconds, the mission proceeds without that extra. Patrols wait up to five seconds.

Press **I** or **Back + D-pad Up** to open the inventory during a mission. Weapons show rounds loaded, magazine capacity and matching reserves. Suppressors name the weapon they fit. Select a stack to see how many units will drop and how many will stay. Confirm to drop the selected item. **B** or **Back + D-pad Down** puts away and drops your current weapon directly. Both actions can be rebound under **INPUT**. Keep one weapon equipped. Use **Interact** to take a weapon. Walk over supplies to collect them. The inventory leaves the world running.

When down, use **Fire** to cycle between the right shoulder, left shoulder and eye level. Spectating clears your own zoom even if you died aiming. The camera smooths movement and turns between network updates, moves in at walls and cuts directly to a new teammate. Use **Previous Weapon** and **Switch Weapon** to change teammates. **Reload** also advances to the next teammate. The spectator display follows your keyboard or controller bindings. Revival restores the HUD.

Under **SERVER RULES → RESPAWN HEALTH**, the host sets the percentage of maximum HP a downed player gets back from a teammate or checkpoint. The default is 100%. The menu moves in five-point steps. Hosts and dedicated servers can set any whole percentage from 1 to 100 with `"respawn_health_percent": 35` in `session.json`. The rule leaves starting health, living players and regrouping alone.

Leaving **SERVER RULES** saves the host’s choices in `mods/data/bmultiplayer/server_rules.json`. New rooms reuse them after a restart. Joining someone else’s room leaves those choices alone. Explicit values in `session.json` override the saved defaults for that launch.

For scripted testing, create `mods/data/bmultiplayer/session.json` before launching.

```json
{"role":"host","address":"127.0.0.1","port":45410,"name":"Host"}
```

Hold **J** or select **REGROUP** in the pause menu to move beside a living teammate in your unit. The server waits one second and checks the landing. Releasing the shortcut early cancels it. The host can change **REGROUP** under **SERVER RULES** or set `"regroup_delay_ms"` from 0 (instant) to 60000. Set `"regroup": false` to disable both controls. Revivals and mission spawns still work.

The host can also set `"infinite_ammo"`, `"m16a2"`, `"friendly_fire"` and `"exclusive_pickups"` to `true` or `false`. Omit a reward to use the campaign setting. Physical items are exclusive by default. Turn exclusivity off to give each player one share of a mission pickup or enemy drop. Passing a gun, ammo or a kit between players still transfers a single item. After a pickup has been reserved, changes to this rule apply to new items. The numeric keys are `"enemy_damage"`, `"enemy_health"` and `"enemy_count"` (the wave multiplier).

Each machine starts with 64 pickup slots. bFoundry adds pages of 64 as drops accumulate. The server tracks each drop by its own key so a guest can load the same item into a different slot. If the local pool cannot grow, the game first retires ordinary pickups left over from unloaded units. It can then put distant loose items aside, keeping their contents and ownership. The server considers every teammate’s position. A guest can make room locally even when the host still has free slots. Stored items return when a slot opens or a player comes within four metres. Active mission pickups, nearby drops and pending transfers stay in place. If every slot is protected, the player keeps the item and sees **NO SPACE FOR DROP**. If a falling pickup passes through solid ground, the host lifts it above the surface so it can settle. It keeps its slot, ownership and magazine.

Use `"role":"guest"` on the other copy with a different name. For trusted LAN tests use the host's LAN IPv4 address in both files. The host binds that interface. Use separate profiles. After profile selection both copies go directly to the configured room. Both copies need the same retail revision. A room marked **DIFFERENT REGION** uses the other release of BLACK. **NO RESPONSE** means no admission reply in five seconds. Guests retry automatically, including while a server is full. Leave `access` unset for trusted LAN play. Local discovery and direct IPv4 connections use plaintext and accept private, link-local or loopback addresses only.

## Network access

For private play, open **CREATE SERVER**, set **ACCESS** to **INVITE ONLY**, then select **START SERVER → COPY INVITE**. The guest opens **MULTIPLAYER → PASTE INVITE** or presses Ctrl+V. Public hosts use **COPY SERVER LINK**. The same paste action accepts either link. The game handles credentials automatically.

**LINK ADDRESS** defaults to a local address. Enter a reachable IPv4 address or `address:port` for Internet play. Clear it to return to automatic selection. **MANAGE PLAYERS** in the lobby or pause menu lets a host kick a guest, ban a player in a protected room or lift a ban. The pause page also offers a copy of the room link.

| Server `access` | How guests join | Who can connect |
| --- | --- | --- |
| `lan` (default) | LAN list or direct address | Players on a trusted private network |
| `invite` | Private invite | Anyone with this room's secret link |
| `public` | Server link | Anyone with the server address and public key fingerprint |

Both links connect directly to a player host or dedicated bRunner server. A public link can be shared with anyone. The game has no public directory or relay. Private and public servers skip LAN discovery.

bFoundry uses standalone Asio for sockets and Mbed TLS for TLS 1.3 over TCP and DTLS 1.2 over UDP. Each installation creates a key in its private profile on first use. The link carries the server fingerprint so guests can check the server before joining. Each server identifies guests by their authenticated keys across name changes and reconnects. A new installation key gives the player a new identity. Version checks compare the versions reported by peers and do not prove what code a peer is running.

To host privately from a dedicated process, use a configuration like this one.

```json
{"role":"dedicated","access":"invite","address":"0.0.0.0","port":45410,"name":"Squad"}
```

Type `invite` on the local console to print the link. Share a private invite only with intended teammates. It changes whenever you reopen the room. Treat console output and any guest configuration containing a private invite as secrets. For scripted joins, use `{"role":"guest","name":"Player","invite":"<entire link>"}`. Public servers use the same command and guest setting.

The link uses the listening address or the local route address for a wildcard bind. On a routed network set `advertise` to the reachable IPv4 address and, if the external port differs, set `advertise_port`. Both TCP and UDP must reach the listening port. No relay or port forwarding service runs in the game.

Use `players` for seat numbers and `kick 1` to disconnect the current occupant. In a protected room `ban 1` saves the verified key and current callsign to `mods/data/bmultiplayer/bans.txt` before removing the player. Use `bans` and `unban <full fingerprint>` to restore access. Callsigns help the host recognize players in the list. Only keys determine bans. A malformed list prevents a protected room from starting. Only the local server can change these permissions.

## Dedicated simulation

Give the server process its own storage and mods data directory. Set `mods/data/bmultiplayer/session.json` on that copy and launch it with `brunner --headless --game=/path/to/game.iso`. For example, this configuration selects level 3 on difficulty 1 and waits for a start command.

```json
{"role":"dedicated","address":"127.0.0.1","port":45410,"name":"Squad","level":3,"difficulty":1}
```

For LAN play set the server interface address and use that address on the guests. Allow both TCP and UDP on the configured port. Use the same rule fields as a normal host. The server runs BLACK through the regular runtime, so it still needs the game and its own storage. The server needs no display or GPU. It can start with empty storage. Running without `--headless` keeps a local view for observation. It assigns the native controller during boot and handles mission launch itself. Route zero carries simulation state. It has no player seat, inventory interaction or squad marker. Players use seats one through eight. On a player-hosted game the host uses seat zero and guests use seats one through seven.

Type `players` on the server console for seat numbers, then `op 1` to delegate mission control to the current occupant of seat 1. **SERVER CONTROL** appears in that player's lobby and pause menu. Use `deop 1` to revoke the grant. Leaving the session also revokes it. Only the local console can grant or revoke access. Use `status` for the current selection and `help` for commands.

* `start` queues the selected mission until a player is present. `start 5 2` selects Naszran Town on Hard and queues it. The story order is `0, 1, 5, 3, 4, 6, 7, 8`. Difficulty runs from 0 (Easy) to 3 (Black Ops).
* `retry` loads the last checkpoint or starts at the beginning. `restart` starts at the beginning. `lobby` cancels a queued start or returns the squad to the lobby.

Set these optional fields on the same JSON object.

| Field | Default | Choices |
| --- | --- | --- |
| `start_mode` | `manual` | `automatic` starts when a guest joins and after each queued win. |
| `on_wipe` | `checkpoint` | `restart` restarts the mission. `manual` holds the game for the console or an operator. |
| `on_victory` | `campaign` | Advance in story order and stop after the finale. Use `repeat` for the same level, `manual` to wait after every win, or `playlist` with an ordered `playlist` array of 1–256 level IDs that loops. |
| `when_empty` | `pause` | Pause until someone joins. Use `reset` to end the attempt, `grace` to pause then reset after `grace_seconds` (1–86400), or `run` to leave the simulation running. |

See [campaign server decisions](docs/campaign-review.md) for the current limits.

## Online compatibility

The [online guest adapter](docs/online-guest.md) can negotiate a v3.0.2 lobby with a local test provider. Live Epic rooms are unavailable in this build.

## Scope

A guest on the title menu follows the host into the active level. The regular campaign button leaves the session and keeps the original mission selector. The mod samples BLACK's pose, motion, equipped weapon, streaming state and mission metadata. Player and enemy poses share a 30 Hz schedule. Each send uses the current frame, with at most one update per rendered frame. Guests interpolate teammates’ bodies and cameras in server time. A late packet can add up to 100 ms of buffering while the connection settles. Firing, reloads, damage and server collisions run independently of that visual delay. The host responds to discovery, sends the roster when membership changes and releases silent slots after 15 seconds. Guests reconnect automatically. A downed guest waits for the same host during an interruption and can still be revived when play resumes. A replacement host starts a fresh load even at the same address and checkpoint. Guests hide remote poses after two seconds without updates. The server releases held controls after 150 ms without fresh input and keeps the character present and vulnerable until disconnect.

The host runs AI. A guest holds its last enemy positions if the host pauses or character updates stall for 250 ms. It only resumes local AI after losing authority for that mission area. Enemy updates carry the streaming unit and both players’ load numbers so a late packet cannot bring back enemies from the last checkpoint attempt. Guests drive corresponding native actors from 30 Hz snapshots by script key. While connected, guests defer local spawns to the host and use loaded mission definitions to fill missing actors. Disconnecting restores local AI and spawning.

Each game reserves eight additional controllers, behaviours and collision registrations for the other players. All sixteen mission AI slots remain available. BLACK still constructs the characters, registers them with the solver and processes their collisions. Leaving the room returns the original living list. On a build without the required sites, partners borrow spare slots and give them back to mission spawns. Squad bodies are excluded from enemy searches even in missions with only hostile models.

Guests send controls and cosmetic first-person arm poses. The host checks the joint transforms against the current mission, placement and equipped weapon before forwarding them. The host simulates movement and resolves hits independently of these poses. Each pose carries the camera, barrel and both wrist rotations from the same frame. A sharp turn or a gap in delivery brings the arms back to the soldier’s current aim. Each machine solves the soldier’s elbows locally. Within 12 metres of the camera, teammates use the matching first-person weapon mesh and texture from the local disc. The soldier keeps the original gloves. The normal world model remains available for distant players and missing or unsupported assets. The leg animation keeps its strafe direction while the gun follows the sights. Enemy and squad actions use first-person firing and reload tracks read from the local disc. A missing track keeps the native animation. Hit reactions, melee and grenade throws stay under BLACK’s control.

Guests send trigger presses. The server uses the last validated look input before each press so the next frame’s recoil does not change the shot. The server computes the origin, direction, heat, spread and pellet count from each character's eye, aim and weapon. BLACK traces the resulting bullets against the server's own world. Remote shots use the partner’s voice and the gun’s animated muzzle for flashes and tracers. Enemy hearing runs on the host. On a counted magazine the guest stops firing at the host's remaining round count. The host sends confirmed deaths back through BLACK's native death handler. The firing player gets kill credit, including the original category for melee, headshots and explosions. When BLACK reuses a spawn, a delayed kill confirmation cannot kill the replacement.

Mission restarts and unit changes follow the host. One-shot scripts follow the host's firing order when a guest arrives after the team has left the trigger. Guests restore the host's objective table, mission counters and collected items before accepting new world events. Each secondary objective action counts once across the party. The host times rescues and checks each helper’s distance and identity. A downed guest returns only after the host places them at a safe landing. The same ordered update carries the server’s health balance, so delayed hits cannot undo the rescue. The server resolves combat and moving-object hits against each guest’s character. BLACK handles magazine changes and reload animations locally.

The host sends mission links in the order BLACK activates them, including links started by timers, collisions and other scripts. Each machine resolves targets in its own loaded unit. A joining player catches up on world changes without replaying past blasts. Destructible parts keep their individual durability and state even when BLACK moves them in the component list. The host samples moving scenery at 30 Hz and sends changed poses. Guests interpolate position and rotation between samples.

The host resolves enemy hits on each player's server-side character. A surviving guest receives the impact direction for BLACK's damage indicator. Applying the effect never deducts health twice.

Hand grenades, launcher rounds and rockets use each game’s native projectile pool. Guests send a throw or a launcher button. The server checks the weapon, reserve and recovery time shared with primary fire. It resolves the muzzle against cover and sends the launch to every guest, including the shooter. BLACK calculates its flight, bounces and fuse. The host confirms the explosion point. A guest that hits something first waits up to 320 ms of simulation time for the answer, then uses its own contact. Late replies cannot detonate a reused slot. A melee press names no victim. The server sweeps the weapon butt against the nearest exposed character, checks friendly fire and lets BLACK calculate the damage. Broken objects persist for late joiners and stream back in with their unit. When a teammate reaches the next area, the other copies activate it too. An advance waits for the remaining players before unloading the previous area. Backing out through the doorway cancels the request. Downed players rejoin at a clear landing by a surviving teammate. There is no public matchmaking service.

## Building from source

Build with a recursive bRunner checkout adjacent to this repository. Initialize the pinned Opus submodule in bMultiplayer as well. The codec is linked into the mod, so players need no separate installation. Install Jinja2 and jsonschema in your build Python environment for bFoundry’s Mbed TLS build. Set `BRUNNER_SOURCE_DIR` at configure time for a different checkout.

```sh
git submodule update --init vendor/opus
cmake --preset linux-release
cmake --build --preset linux-release --parallel "$(( $(nproc) * 4 / 5 ))"
out/build/linux-release/tests/brunner-tests --filter campaign
ctest --test-dir out/build/linux-release --output-on-failure
```

## Live campaign tests

Tests use a Linux bRunner checkout, Python 3, gamescope, Xwayland and XTest. Each player gets a private display and disposable copy of the profile. Tests use loopback by default. The native menu tests host on all IPv4 interfaces and set both players’ discovery port through the menu so a game on the default port can stay open. Run them on a trusted, isolated network.

When you supply archives, the test takes one private, read-only copy of each file and hard-links it into each player's mods folder where supported. Settings, caches and saves stay separate. Set `TMPDIR` to a larger filesystem if your temporary directory cannot hold the packages.

To test the unpacked Release build, use a profile with a mission to continue. The `release` scenario leaves debugger writes off and starts both players without a session file.

```sh
python3 -B tests/coop/campaign.py --scenario release --mods ../bRunner/run/mods
```

For an archive run, pass trusted first-party files directly. Include bFoundry and bMultiplayer once each. A complete `.bpack` also enables each optional mod for both players in this scenario. The test checks startup versions and verifies that the loader left the archives in place without extracting mod directories.

```sh
python3 -B tests/coop/campaign.py --scenario release --mods /path/to/bfoundry.bmod /path/to/bmultiplayer.bmod
python3 -B tests/coop/campaign.py --scenario release --mods /path/to/release.bpack
```

All other scenarios require a separate Linux Release staging directory with `-DBMULTIPLAYER_BUILD_SCENARIOS=ON`. This adds a write-enabled debugger command for tests only. Keep it off in distributed builds.

```sh
python3 -B tests/coop/campaign.py --mods /path/to/staged/mods
python3 -B tests/coop/campaign.py --mods /path/to/staged/mods --scenario campaign
python3 -B tests/coop/campaign.py --mods /path/to/staged/mods --scenario launch --guest-fps 20
python3 -B tests/coop/campaign.py --mods /path/to/staged/mods --scenario recoil --guest-fps 20
```

Use `--runner` for a non-adjacent bRunner checkout. The disc and profile paths default to `run/game.iso` and `run/storage` there. Override them with `--game` and `--profiles`.

### Choosing a scenario

Pass one name to `--scenario`. For example, run `--scenario story --level 3` to finish Naszran Foundry. The story tests use debugger movement, invulnerability and scripted damage to exercise the native areas, objectives, results and save flow. They compare the live counters before either player leaves the mission.

| Campaign | What the test checks |
| --- | --- |
| `career`, `career-campaign` | Put a new guest on a lossy link with a returning host. Delay a kill, save after Veblensk or all eight missions, restart both games and check personal progress in Operator Profile. The longer run needs a host save with every Easy mission unlocked. |
| `first-run` | Use two empty profiles, connect by address on a custom port, finish Veblensk and restart each copy to verify its own save. Allow about five minutes for the opening credits and the mission. |
| `campaign` | Create a LAN room through MULTIPLAYER and finish all eight missions on Easy without restarting either copy. Use a profile with all missions open and allow about ten minutes. |
| `campaign-link` | Host on a custom port. Route the guest through loopback with 9% packet loss, duplicates, reordering and 12–79 ms of one-way delay for all eight missions and saves. |
| `story` | Finish one mission. Treneska runs its three defence waves. Spetriniv starts the final objective in the adjoining unit and goes through the ending movie and credits. |
| `waves` | Defend Treneska with 2× waves and 0.25× incoming damage. Block two entrances and check where both extra and original soldiers appear. Keep the last wave at capacity for 22 simulation seconds, match all 40 live attackers by identity, interrupt a soldier’s target selection during movement and check guest kill credit against deaths on the server. |
| `travel` | Cross the native streaming doors with alternating leaders. Check both resident units at the finale. |
| `street`, `finish` | Let the guest or host reach Veblensk’s exit through nine areas while the other stays at spawn. Check for duplicate credit during the fade. |
| `black-ops` | Split all eight Veblensk secondary objectives and finish on Black Ops. |
| `demolition` | Join Foundry after the targets are destroyed. Check their states, lead the exit and save all three profiles. |
| `scripts`, `late` | Share one-shot scripts, join after everyone leaves the trigger and join again at a blocked doorway. |
| `checkpoint`, `checkpoint-guest` | Regroup a downed player at a streaming boundary. Repeat with the other player leading. |
| `dedicated-patrol` | Boot with empty server storage. Check the AI refuses the server anchor as a target and fires on a human player. |
| `dedicated-capacity`, `public-capacity` | Admit eight humans over LAN or encrypted loopback, verify eight independent server colliders and replace the last player without transferring privileges. |
| `invitations`, `public-lobby` | Host from the menu and copy an invite or public server link between isolated displays. Check that only private invites carry a secret. Reject malformed links, ban the guest and rejoin via Ctrl+V after unbanning. |
| `invite-link`, `public-link` | Join through a different advertised port with encrypted traffic, loss and reordering. Interrupt input, verify server collision and recovery, then grant and revoke operator access in the same mission. |
| `moderation` | Join a private server, start a mission and ban a playing operator. Check the return to the room and clear the ban. |
| `dedicated-console` | Check manual start, frozen simulation while empty, reconnection and seat reuse. |
| `dedicated-op` | Grant an operator, use the native lobby to select and start a mission, then revoke access. |
| `dedicated` | Cross two unit gates with two guests. Let a late joiner participate in a wipe and retry the latest checkpoint. |
| `dedicated-rotation` | Finish Veblensk, save the guest's result and join Treneska. |
| `dedicated-finale` | Finish Spetriniv on an invite server. Verify automatic rotation stops, the guest saves and retains operator control, and a console start works. |
| `partner-crossings`, `dedicated-crossings`, `squad-crossings` | Alternate leaders through five gates in Naszran Town. Check every partner’s identity, collider and weapon under packet loss on a player host and after four or eight overlapping arrivals on an encrypted dedicated server. |
| `squad-fall` | Drop a partner using an enemy model through Treneska’s first gate under packet loss. Check the original controller and collider after landing. |
| `boundary-loss` | Lose contact while a guest waits at a door. Cross with the host during the outage, verify the door stays closed, restore the patrol and check that leaving the session releases the host. |
| `invite-chat`, `public-chat` | Exchange whispers between guests, kick one during a draft, verify the replacement inherits neither the whisper nor the mute, then ban the replacement. |
| `chat-operator` | Try `/start` before receiving a console grant, after revocation during typing and after a fresh grant on a dedicated server. |
| `chat-room` | Select chat on each room menu, exchange lines and leave a guest draft open as the host launches a mission. |
| `radio-spectator` | Turn the watched player and compare the speaker’s screen position with both ears of the downed listener. |
| `radio-room` | Compare room decay after the same audio bursts at minimum and maximum send on both voice routes. |
| `radio-activation` | Measure left and right output as the listener turns, switch to radio, and check activation in the inventory and silence in listen-only mode. |
| `radio`, `dedicated-radio` | Send synthetic speech in both directions through push-to-talk. Check playback, echo, pauses, inventory, lobby and text entry. |
| `chat` | Use real keyboard input to check chat, whispers, mute, rejected commands, control capture and disconnect. |
| `debug-menu` | Test F7 before joining, while connected and after leaving. Use local debugger writes to attempt healing, invulnerability and firing an unissued weapon. |
| `locomotion`, `correction` | Check wall contact, crouch timing, actual distance walked during the crouch animation, diagonal direction, aimed strafing and braking under packet loss. Force a guest-side jump onto a distant objective and verify the server rejects it. |
| `regroup-delay`, `regroup-off` | Check the server's placement counter with a 1,750 ms delay and with both controls disabled. |
| `door-assist` | Regroup onto a partner in a doorway, back out together and have both guests reach it first. All three players must wait for the host to re-enter. |
| `reentry` | Join a running mission at each successive pair of resident units. Check both colliders and weapon models as the extra seat comes and goes. Use `--level 1` for Treneska or `--level 5` for Naszran Town. |
| `passages` | Trigger both Asylum ambushes (`--level 4`) or both Gulag blast doors (`--level 8`) with a guest ahead. Check collision through the openings on both machines as the script runs and on a third machine after a late join. |
| `door-regroup` | Regroup away from a door, send the host through alone, then cross together. The host must wait for a fresh guest crossing. |
| `vehicle` | Break components on four Veblensk placements. Compare states and durability at every step and after late join. |
| `breach` | Fire a guest shotgun through the Veblensk entrance, clear the plaza waves and compare the museum doors on both machines. |
| `scenery`, `compound` | Restore destruction on a late join. Reject a local break on the guest, then replicate the server’s break for single and multipart objects. |

Use `--level` with `story`, `travel`, `reentry` or `passages`. The mission IDs in campaign order are 0, 1, 5, 3, 4, 6, 7 and 8. Level 0 has no streaming doors.

| Room and recovery | What the test checks |
| --- | --- |
| `release` | Use the actual title, mission and pause menus. Leave and rejoin an active mission twice, once through discovery and once by address. Check guest placement, uninterrupted host play and a shared return to the room. |
| `lobby`, `idle`, `configured` | Enter through the native title menu or a session file. Wait past the demo timer, then check that the host can launch and the demo returns after leaving. |
| `revision` | Supply `--other-game /path/to/other-release.iso`. A different retail release stays visible on LAN, cannot take a seat and gets a reason on direct join. |
| `full-room` | Fill the lobby before the host selects Foundry. Check the simultaneous load and all 23 characters after the final wave spawns. Requires Foundry unlocked. |
| `squad` | Start eight copies and a ninth waiting player. Check 16 enemies, 23 physics registrations, landing positions, departures and slot reuse. |
| `squad-story` | Finish Foundry with eight players. Vary the last player at each door. Verify all eight copies agree on the seven arrivals, clear the prompt after crossing and save. |
| `spectator` | Die while aiming, check the field of view while the teammate aims, inspect the drawn pose, cycle views and teammates, then check pause, disconnect and revival. |
| `recovery` (default), `team-rescue` | Recover from a wipe, interrupt a second helper, revive two teammates together and handle a late landing collision. |
| `continuation`, `retry-loss` | Choose Continue Mission after a three-player wipe. Withhold the retry message from a late joiner until the new attempt is playable. |
| `regroup`, `focus` | Verify the landing heading, pause menu, remapped hold controls and health-pack key. Confirm only the user of a kit hears the sound and sees the HUD prompts. Verify background play and the return of offline pause. |
| `quit`, `abandon` | Leave play or the failure screen, reuse the room and let a guest leave independently. |
| `results`, `wait` | Save in both orders, including a host starting the next mission before the guest finishes. |
| `link` | Interrupt each direction separately. Verify input expiry, damage and health across reconnects, recover a downed player and deliver a missing completion message amid loss and duplication. |
| `silence` | Delay the first enemy snapshot until the guest opens a menu under host pause. Check that new actors stay still, then interrupt enemy updates and all downstream traffic separately. |
| `replacement` | Restart the host on the same port while a guest is down. |
| `collection` | Cross intel locally during an outage. Verify that the server retains the player at the original position and corrects the guest on recovery. Collect the item together and verify both items after slot reuse. |
| `missed-intel` | Collect two items on the host while guest input is stale. Check that the guest receives each once without a new baseline. |
| `crossing` | Leave an exit during an outage. The host must wait for an observed return before both profiles save. |

Each room gets an available port for TCP and UDP. The menu tests select that port on both sides before discovery. The impaired connections run over loopback and affect only the participating test copies.

| Combat | What the test checks |
| --- | --- |
| `rules` | Clear two waves of six in Foundry. Verify the last kill gates the next wave, friendly fire in both directions and host rules across unit boundaries. |
| `body-contact` | Move one soldier against the stationary host and guest in both directions. Compare displacement on the server and check that the guest settles at the corrected position. |
| `contact`, `firefight`, `strike` | Exercise autonomous targeting, lethal fire and field rescue on Hard, a two-way firefight and guest melee. |
| `falling-objects` | Reject weak, retreating and client-only contacts. Check player damage and incapacitation from two server collisions. |
| `player-hits` | Fire blanks, misses, edge hits and centre hits at both players with 4× enemy damage. Verify each health debit. |
| `wounds` | Test bullet and melee damage through local invulnerability, two simultaneous shock waves, an acquired kit and a locally fabricated kit. |
| `dedicated-kits` | Wound two guests by different amounts and spend their health packs in reverse order. Check both balances and the server's HUD calls. |
| `dedicated-duel` | On a headless server, refuse a strike across the room, then check close hits in both directions between the guests. |
| `split-focus` | Keep the host and guest visible in the street, swap distances four times and check which target the soldier fires at. |
| `equal-range` | Give each player the distance advantage, then place them on the same arc. Measure the current target bonus after subtracting the distance term at a real shot. |
| `fallen-host`, `fallen-guest` | Down the patrol’s current target. Check every enemy drops the old ID, the patrol shoots the survivor and the rescued player becomes a valid target again. |
| `recycled-focus` | Disconnect the patrol’s target under fire. Reuse the seat, then down its new occupant and verify the same shooter retargets after both losses. |
| `crowded-focus`, `squad-focus` | Fill the soldier's three target slots with visible players. Bring the fourth or eighth player closer and check that the soldier admits the newcomer and fires. |
| `retarget` | Alternate the two exposed players in Veblensk. Check the enemy's choice, actual shots, replicated aim and ammunition. |
| `pressure` | Exercise enemy scans, expired formation links and the native behaviour pool. |
| `launch`, `grenades`, `explosives`, `debris`, `blast-loss` | Compare flight and exact impact coordinates across three games, swap shooters, hit a target beside a falling body and delay a rocket verdict past its timeout. Check the remote M203 and RPG samples, count blasts and verify who gets credit. |
| `credit`, `respawn` | Delay death records until the victim disappears or a replacement occupies the same spawn. |
| `gunfire`, `pause` | Count flash, sound, hearing and tracer submissions on three copies. Check live fire and blocked movement in both private menus, then pause the squad before and after a guest opens theirs. |
| `pause-join` | Join and quit a paused mission while a second guest is changing options. Verify that the host still controls both clocks. |
| `switch-recovery` | Switch from the RPG to the grenade launcher during recoil. An early press must leave the magazine, sound and animation alone. The next legal press fires once. |
| `voices`, `squad-voices` | Check that all 17 weapons reach positional playback with positive gain. Fire as the guest and trigger the native report on stationary enemy and squad characters. |
| `magazines` | Compare six guest reloads against the dedicated server, including individual shells and both launcher actions. |
| `shared-pickups` | Collect mission and loose packs after the host has taken them, join late and verify a donation has one recipient. |
| `inventory` | Exchange a partial ammo stack and a gun, race for a mission kit and let a late joiner pick up that kit after a drop. |
| `busy-pool` | Fill the pool beside the players. Confirm that the host refuses both drops without debiting either player or replacing anything. |
| `full-drops` | Fill every slot and drop both players’ weapons. Approach two groups of ammo boxes in turn to force six exchanges in the full pool. Admit a third player and recover both guns. Check mission objects and every displaced box. |
| `retained` | Drop a gun at a streaming door, cross, join late and recover the original magazine. |
| `seat-change` | Break a wounded guest’s connection and fill the vacant seat. Confirm the original guest recovers position, health and equipment on another seat. Withhold control datagrams during the first pickup and check the weapon changes hands once. |
| `readmission` | Time out with a dropped weapon on the ground and recover a single copy on reconnect. |
| `full-pouch` | Fill the guest’s pouch, clear only the guest’s count and try to take another kit. The server must leave it for the host. |
| `drops` | Follow a thrown weapon to rest beside first aid. Check full health, Interact and knockdown while delaying grants. Verify the surviving teammate can recover the kit. |
| `interrupted-drop` | Knock down a guest mid-drop. Check that the host releases the reservation and the guest keeps both weapons and their rounds. |
| `slope-drop` | Drop a rifle through the Veblensk slope, collect its 60 rounds as a guest and check a second drop from three metres. |
| `town` | Stream Naszran Town, kill RPG soldiers in units 5 and 7 and walk a guest through a three-metre floor opening under server physics. |
| `town-pickups` | Fill both pickup pools, take a shared kit as the host and pass an AK to the guest without deleting their kit. |
| `protected-drop` | Leave the mission pistol at spawn, fill the pool with one inactive script slot, then recover the original magazine after a distant kill and late join. |
| `enemy-loot`, `host-loot` | Fill the pickup pool with the players over 65 m apart. Check that the guest sees the target in the same stance as the host. The guest shoots a crouching soldier and the host shoots a standing one in separate runs. Compare the drops after a late join. After the host kill, verify that only the guest collects the rifle and its rounds. |
| `soldier` | Replace a Veblensk patrol rifle with a pistol. Observe the shot, detached magazine, return to a two-handed grip and next shot on both machines. |
| `recoil` | Sample the shooter and observer at their own frame rates. Compare barrel travel and timing during AK and Glock fire. Verify that eyewear follows the head and cosmetic movement cannot feed back into server aim. |
| `gestures`, `loadouts` | Check fire, reload, melee and throw requests on the animation rig. Switch through all 17 guns and check models, voices and wrist placement. |

## Campaign networking

Extensions can query bFoundry for the `foundry:campaign` service and subscribe to context lifecycle events. The `multiplayer:campaign` context publishes `multiplayer:admitted`, `multiplayer:members`, `multiplayer:dedicated` and `multiplayer:local_slot`. A bit in the members mask represents a playing seat. Keep at least 16 bits for this mask. Seat eight uses bit 8. Use the context’s packet listeners for your own namespaced messages. Keep extension rules, state and validation in the extension. See [bFoundry networking](https://github.com/raonygamer/bFoundry/blob/dev/docs/networking.md).

### Adjust a player view

The server publishes `foundry::game::PlayerViewBuilding` on the title thread before resolving a guest's actions. Include `<foundry/game/PlayerView.hpp>` and check both the context and the admitted connection. Reset per-player state on placement changes. The event supplies simulation time and sight input. Apply locally computed changes to the frame during dispatch. The server accepts a rigid frame within one metre of the original eye and preserves the direction of aim. It publishes the resulting view with the player's pose.

The rendered body follows the horizontal offset of the accepted eye. The pelvis shifts, the spine tilts, and each leg bends toward its planted foot. Equipment uses the current skeleton’s attachment points so a helmet or glasses move with the head. These draw transforms leave the gameplay collision shape alone.

### Identify a packet sender

A connected socket can still be waiting for version checks or a free seat. For a packet delivered by this context’s listener, compare the sender’s local `Connection::GetID()` with the latest `multiplayer:connection_N` property. On the server, N is the admitted guest’s seat (1 through 7 on a listen host, 1 through 8 on a dedicated server). A guest sees only `multiplayer:connection_0`, its link to the server. Pending connections and other guests behind the server have no entry.

For example, an extension that accepts commands for the first guest can check the following before applying its own rules.

```cpp
bool FromFirstGuest(const foundry::network::NetworkContext& room,
                    const foundry::network::Connection& sender)
{
    constexpr foundry::Identifier First("multiplayer:connection_1");
    const auto properties = room.GetProperties();
    const auto* id = properties ? properties->Get<std::uint64_t>(First) : nullptr;
    return id && sender.IsConnected() && sender.GetID() == *id;
}
```

Read the properties inside the packet callback. A saved snapshot can outlive a kick or a seat change. Connection IDs are local to one endpoint. Never send them over the wire or trust a seat supplied by a packet. When sending private data, select admitted connections individually since a transport broadcast also reaches clients waiting for admission.

### Simulation and replication

The [protocol](include/multiplayer/protocol) carries movement, arm poses, radio and population snapshots over UDP. Radio uses 20 ms mono Opus frames, a separate rate limit per speaker and a short playout window for reordering and loss repair. Admission, rosters, campaign values, mission baselines, shots and world transactions use TCP. Guests send controls and cosmetic arm samples. The server distributes resolved poses and sends private corrections to their owners. A trigger press carries the current mission, unit, placement and weapon. The server rejects guest shot records. It uses the simulation clock for weapon cadence and discards expired button presses without replaying a backlog. The server ties each admitted connection to a slot and incarnation. A reused slot rejects old records. The mission baseline and transactions also track application progress.

A guest acknowledges shots and world events as soon as the corresponding queue accepts them. A scripted camera can keep control of the player during mission entry. The server still waits for the guest to confirm its assigned placement before accepting movement or weapon input.

The server limits replayed items, scenery and objectives to 20 outstanding world events per guest. Their producers retry unsent changes in order. Live deaths, launches, impacts and mission results can use the rest of the 96-record queue. If a guest stops acknowledging even those records, the server reconnects that guest to restore the mission baseline.

Each guest has a dedicated character controller and collider on the server. The guest sends stick axes, look angles and buttons. BLACK applies gravity and resolves contacts on the server. After 150 ms without fresh input, the character stops driving the stick and remains in the world. The guest compares corrections against its prediction at the acknowledged input. A new placement invalidates earlier commands and resets prediction.

Enemies use BLACK’s sight and hearing. The server offers visible humans to the soldier’s three target slots, including guests outside the original squad list. A player in a soldier body receives the same threat bonus as the host. When a second human is visible, an ordinary enemy keeps a small preference for its current target, equivalent to 1.5 metres of distance. Snipers keep their separate scoring table. If a soldier loses the target during a sidestep, the soldier finishes moving without trying to face the missing target.

The server resolves bullet hits, melee strikes and shock waves on guest characters. BLACK normally gives enemies a 100% blank chance against the squad. When the target represents a player the server keeps the native range and difficulty roll. A second hit on the guest's copy can play a reaction without taking health again. The server tracks health by participant and mission attempt and marks a lethal hit before accepting another action.

For each guest, the server runs BLACK’s pickup and healing routines on a separate player record with that guest’s health and kit count. It checks pouch space before reserving a pickup and spends a carried kit only when healing succeeds. Only the player using the kit hears the sound and sees the HUD prompts.

The server runs falling objects through the same volume, speed and direction checks as BLACK’s player. Ordinary impacts cost up to 50 HP. A lethal crush downs the player immediately.

On Asylum and Gulag, the first player can trigger an ambush without sealing the route behind them. Co-op skips only the four script commands that place the two Asylum blockers and lower the two Gulag doors. Everyone must still reach the streaming boundary before the previous unit unloads.

The server tests each player's swept path against the resident script volumes using that character's stance height. Guests follow the host's ordered list of fired areas. The server accepts no coordinates or script keys for crossing requests. The **WAIT FOR YOUR TEAM** prompt shows the server’s confirmed arrivals. After 250 ms without contact from a living guest, the server keeps the old unit loaded until contact resumes or the guest leaves. A player placed beside a teammate at the gate can count even when the landing is outside the narrow trigger. When players arrive on top of each other, the first one keeps their position. Only a player who crossed the gate directly can count as the teammate for this check.

Only the server advances shared secondary objectives. It checks remote players against its own pickup pool and lets BLACK run the collection script. Each player resumes from the last action covered by their mission baseline or accepted into their reliable stream. A player who passes an item entirely offline needs to approach it again.

BLACK issues the mission’s starting equipment before any pickups. The server tracks ammunition in each magazine, separate reserves, suppressors and kits for each participant. Reload timing comes from the disc’s animation markers. Shotguns insert individual shells and launchers can reload during the firing action. The server sends each player private confirmations and restores their own equipment at a checkpoint. A late arrival starts with the mission issue.

Automatic reconnects keep a private room record. An interrupted player can recover equipment and health on a different seat. A safe previous location takes precedence over a new squad landing in the same unit. A new connection never inherits an operator grant. The server retains up to 64 active and recent records and reuses the oldest disconnected entry first. On trusted LAN the reconnect label is visible on the network. Protected rooms use the authenticated key to recover a record even after the game process restarts.

The server checks launcher type, reserves, launch position and cadence. The M16A2 consumes its own secondary reserve. Each tagged projectile carries the assigned participant ID and a sequence number. Enemy launches on a dedicated server use the simulation route. Guests can damage permanent scenery through the shots the host accepts. Only the server publishes changes to those placements.

The server checks each pickup against BLACK's 1.25 m reach and tests for cover. It can use up to 150 ms of the player's recent positions in the same unit. An exclusive item has one reservation at a time. The guest names the item and then confirms or cancels a ticket. Only the server can publish world changes. It computes ammo stacks and remainders, reserves a place for a replaced weapon and releases abandoned reservations on a fall, disconnect or timeout. Guests stop waiting after four seconds. The server expires reservations after ten seconds.

## Protocol credits

The original campaign records and routing draw on [BLACK-XBEMultiplayer, revision 646bf86](https://github.com/Peterson047/BLACK-XBEMultiplayer/tree/646bf860be6d7cfa8611f817df3a59ad59f26183/src/game/seamless) by Peterson Alves and [black-seamless-coop](https://github.com/MuriloDagustin/black-seamless-coop) by Murilo D'agustin. Their MIT notices ship under [licenses](licenses/). The current bFoundry transport uses a different wire protocol.
