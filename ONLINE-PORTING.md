# Plan: bring online play to another game (Scopophobia first)

What Restaurant Simulator now has, and what is reusable:

| Piece | Where | Reusable as is? |
|---|---|---|
| Relay mode (host/join through a relay, room codes) | engine `NetworkManager::startRelayHost/startRelayClient`, `relayProtocol.h` | Yes: game-agnostic |
| Relay server | engine `pe::RelayServer` | Yes: rooms are tagged per game, so **one relay on the Dell can carry every game** |
| Network hardening (packet/queue caps, per-IP connect limit, `drop()`, `Event::limited`) | engine `NetworkManager::Limits` | Yes |
| HTTP client with response cap, DELETE | engine `HttpClient` | Yes |
| Relay process + website listing | game `src/relay.cpp` | Logic yes, but it lists only `restaurant-simulator` rooms: needs generalizing (step 2) |
| Server browser, heartbeat, input validation | game `src/serverlist.*` | Mostly: copy, change the game id |
| Website list (`/api/servers`, `/heartbeat`, `/relay`) | clkairos-interactive | Needs to accept more than one game id (step 2) |
| Co-op UI (Host online toggle, code in Join, Online games list, password) | game `src/net.cpp` | Pattern only: each game draws its own |
| Dedicated server | game `src/server.cpp` | Game-specific; optional for the next game |

## Scopophobia today
- All networking goes through `game/src/net/session.cpp` (`Session::startHost/startClient/poll`) on
  `pe::NetworkManager`. Protocol 3, default port 47811, host + join by address only.
- Its engine is a **copy** (`Scopophobia/include/pe`, `src/`), older than upstream: no `Limits`, no
  relay mode, no `RelayServer`.
- No dedicated server, no server list.

## Steps

### 1. Sync Scopophobia's engine copy with upstream (net only)
Copy from `../The Prarie Engine` into Scopophobia's `include/pe/net` and `src/net`:
`networkManager.h/.cpp`, `relayProtocol.h`, `httpClient.h/.cpp` (DELETE + capped GET).
Leave `relayServer.*` out: the relay runs from Restaurant Simulator's image. Diff first: Scopophobia
may have its own changes to `networkManager.cpp`; merge them by hand, don't overwrite.
Check: Scopophobia builds warning-free and its own co-op test still passes.

### 2. Make the relay and the website multi-game (one relay for all games)
- **Website:** replace the single `SERVER_GAME` constant with an allowlist
  (`SERVER_GAMES=restaurant-simulator,scopophobia`, or a constant array). `game` in GET, heartbeat and
  relay bodies must be one of them; rows already store `game`. A relay update gains a per-room `game`
  (or one update per game; per-room is simpler: `rooms:[{game, room, ...}]`).
- **`relay.cpp`:** list rooms of every allowed tag (tag == game id), not just `kRelayTag`; send each
  room's game. Better: move the relay out of the game into the engine repo as its own small program
  (`tools/relay/` or `examples/relay`), so it doesn't depend on Restaurant Simulator's build, and
  build it in the Docker image alongside the diners.
- Rate limits stay per key + relay id; the 256-room cap is shared by all games (raise `RELAY_ROOMS`
  if needed).

### 3. Scopophobia: Host online + join by code (the core)
- `Session::startHostOnline(relayHost, relayPort, name)` → `net_.startRelayHost(host, port, kMaxPlayers - 1 + spare, "scopophobia")`;
  `Session::startJoinCode(relayHost, relayPort, code, name)` → `net_.startRelayClient(...)`.
  Everything above `NetworkManager` (hello, roster, messages) stays the same.
- In `Session::poll`: when `relayState()` becomes Ready, expose the code (`relayCode()`); when Failed,
  report `relayError()` as `Update::reason` (client: wrong code / host left; host: relay lost).
- Host sends `setRelayInfo(json)` every ~2 s when it changes: name, players, maxPlayers, protocol,
  version, hasPassword, plus whatever the list should show (e.g. the current relic or night instead
  of day/specialty).
- UI: a "Host online" toggle (default on), the room code on the lobby screen, Join accepting a code
  (`pe::relay::normalizeCode`) as well as an address.
- Finding the relay: copy `serverlist::Fetcher`/`parseList` (relays come back in `relays`), with a
  `--relay-address` / settings override. Game id `scopophobia`.

### 4. Scopophobia: Online games list + passwords
- Copy `serverlist.h/.cpp` (change `kGameId`), the list drawing (rows, padlock, greyed other
  versions, password prompt), and join-by-room for entries that carry `room`.
- A join password in the hello, compared in constant time (`serverlist::constantTimeEqual`); bump
  `kProtocolVersion` to 4.

### 5. Scopophobia: hardening the host (it's exposed through the relay too)
The relay hides IPs but forwards whatever a joiner sends, so the host still needs the
Restaurant Simulator checks: bounds-check every index a client sends, reject non-finite positions,
rate-limit actions, clamp UI fields, drop peers that don't say hello within a few seconds, and refuse
surplus joiners with a reason (spare ENet slots + a "full" message).

### 6. Optional: a Scopophobia dedicated server
Only if the game can run a session with no local player. Otherwise skip: Host online already gives
everyone a no-setup way to play. If wanted: a `--dedicated` headless mode like Restaurant
Simulator's (`AppConfig::headless`), a heartbeat (`serverlist::Heartbeat`), a Docker service, and a
port in **9920-9960** (not 47811) on the Dell.

### 7. Test
- Offscreen loopback through a local relay (`--relay --port 9961 --relay-seconds 45`, host opens a
  room, client joins by code): roster, a few gameplay messages, wrong code, host leaving.
- One relay carrying a Restaurant Simulator room and a Scopophobia room at once; a Scopophobia
  client given a Restaurant Simulator code must get "That room is for a different game."
- Website: both games' rooms listed under their own `?game=`; neither shows in the other's list.

## Order and size
1 (half a day) → 3 (a day; usable as soon as it's done, joining by code) → 2 (half a day, needed for
the list) → 4 (a day) → 5 (a day, depends on how many client messages the game has) → 7 throughout.
6 only if you want always-on Scopophobia servers.

## Worth deciding first
- Is a public list right for a horror game, or should Scopophobia rooms be code-only (unlisted)?
  The relay supports both: just don't send `setRelayInfo`, and the relay won't list the room.
- Should the relay move into the engine repo (step 2) now, before a third game wants it?
