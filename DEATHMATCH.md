# Deathmatch

Two cars on the same Wi-Fi play against each other. One hosts, the other finds it and joins; no address has to be typed.

**State:** works between two copies of the game on a PC (`tests/netplay.py`). Not tried between two cars yet.

## If the game does not appear

- Both cars have to be on the same Wi-Fi, and the hosting car has to show "Waiting for the other car".
- Guest networks often keep their users apart. Use a phone's hotspot.
- Both cars need the same version of this app. Other Doom programs cannot join.
- The log says what happened: `Doom-view.log`, copied to a USB stick that is in the car. `[net] adapter` lines give the car's
  addresses as they are in memory (`112ba8c0` is 192.168.43.17), `[net] firewall` lines should end in `0`.

## How it works

| | |
|---|---|
| `src/lobby.c`, `qml/main.qml` | the start menu, before the first game and after every "quit" |
| `engine/net_*.c` | Chocolate Doom 2.3.0's network code |
| `engine/net_wince.c` | UDP through the unit's Winsock, port 2342 |
| `engine/net_gui.c` | starts the game when the second player is there |
| `src/lan.c` | the unit's network adapters |
| `src/firewall.c` | opens the unit's packet filter for UDP while the app runs |

**Finding games.** The searching car broadcasts a question every two seconds, to 255.255.255.255 and to the network of each
adapter, because a head unit has several and the first alone can go out of the wrong one. Some hotspots do not pass broadcasts on,
so the up to 254 neighbouring addresses are asked one by one as well, on networks that have a gateway. A host that has not answered
for seven seconds leaves the list. Nothing is sent to the internet: the game is not put on Chocolate Doom's public server list.

**While playing.** The game does not stop when one of the cars puts the app away, as the other would have to wait. If one
leaves, the other plays on alone. "Quit" leads to the start menu, for another match.
