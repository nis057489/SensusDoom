# DOOM deathmatch on Sensus (car vs. car)

This build adds network deathmatch to SensusDoom, using the stock Chocolate
Doom 2.3.0 net code (restored from upstream) over a from-scratch Winsock UDP
transport (`engine/net_wince.c`, in place of SDL_net). Multiplayer is enabled
by `FEATURE_MULTIPLAYER` in `engine/doomfeatures.h`.

Two head units on the **same network** (e.g. both joined to one phone's
Wi-Fi hotspot via Sensus Wi-Fi settings) play each other. It also interoperates
with desktop Chocolate Doom 2.3.0 (`-connect <car-ip>`), so car vs. laptop works
too.

## How a role is chosen

There are two ways; the stick wins if both are present.

### 1. In-game menu (default, from 0.3.0)

With no stick config, opening DOOM shows a menu: **Single Player / Host
Deathmatch / Join Deathmatch** (`src/game.c` `mp_lobby`, drawn by
`qml/main.qml` + `qml/MpButton.qml`, bridged in `src/shell.cpp`).

- **Host** starts an in-process server and waits for one other car.
- **Join** broadcasts a LAN query (Chocolate Doom's `net_query`), lists the
  DOOM cars it finds, and connects to the one you tap — no IP typing.
- **Single Player** is the normal game.

So the flow is: on one car tap **Host**; on the other tap **Join** and pick the
host from the list. Both cars must be on the same LAN with no client isolation.

### 2. USB stick override (deterministic, for bring-up)

At start-up the app also looks for a USB stick (the folder the unit shows as
`\UH<number>`) and reads the first line of **`doomdm.txt`** on it. If present,
that line is appended to DOOM's command line and the menu is skipped. No file /
no stick => the menu. Samples in `deathmatch/`:

- Host car  (`doomdm.host.txt`): `-server -deathmatch -nodes 2`
- Join car  (`doomdm.join.txt`): `-connect HOST_IP -deathmatch`

The host runs an in-process server *and* plays. `-nodes 2` makes the host
auto-start the match once the second car has joined (see the headless
`engine/net_gui.c`). Default UDP port is 2342; add `-port N` on all ends to
change it. Discovery needs `SO_BROADCAST` (added to `ihu/ws2.spec`) and the
firewall opened for UDP (`src/firewall.c`).

## Procedure

1. Flash `Doom_v0.2.0.vbf` (this build) to **both** cars, or install from the
   app store once published. It is the same app as single-player DOOM; the tile
   still works normally without a stick.
2. Join **both** cars to the **same** phone hotspot (Sensus → Settings → Wi-Fi).
3. Find the **host car's IP** on that network — easiest from the phone's
   "connected devices" / hotspot client list (it will look like `192.168.x.y`).
4. On a USB stick for the **host** car, put `doomdm.txt` containing:
   `-server -deathmatch -nodes 2`
5. On a USB stick for the **join** car, put `doomdm.txt` containing:
   `-connect 192.168.x.y -deathmatch`   (the host IP from step 3)
6. Insert each stick, open the DOOM tile on the **host first**, then on the join
   car. Once both are connected the match starts automatically on E1M1.

## Notes / known unknowns

- `sendto`/`recvfrom` are the only Winsock exports this build uses that
  SensusWeather had not already exercised on the unit. Standard WS2.dll exports,
  so expected to resolve; if the app fails to load, that is the first thing to
  check.
- The unit may firewall **inbound** UDP. If the host never sees the join car
  (client stuck "connecting"), the IHU's local firewall is the likely cause;
  SensusWeather opens inbound with `fwpuclnt.dll` (`FwpmFilterAdd0`) and the same
  technique can be applied to the server socket here.
- Shareware `doom1.wad` E1 maps have the 4 deathmatch starts the engine needs.
