/* lobby.c - the start menu: play alone, host a deathmatch, or join one that is found on the network.
 *
 * It runs on the game's thread, inside D_ConnectNetGame (engine/d_net.c): once at the start, and again after "quit".
 * The menu itself is QML. The GUI thread reads lobby_state() and the rest below, and sends what is tapped through
 * game_key, as codes from LOBBY_CODES up. The choice goes to the engine as arguments of its command line. */
#include <string.h>
#include "doomtype.h"
#include "m_argv.h"
#include "m_misc.h"
#include "net_defs.h"
#include "net_io.h"
#include "net_query.h"
#include "net_sdl.h"
#include "plat.h"

#define GAMES 6                                        /* places in the list of games */
#define SEARCH_AGAIN 2000                              /* ms between two broadcasts */
#define GONE 7000                                      /* ms without an answer, and a game leaves the list */

static struct { char addr[64], text[72]; unsigned seen; } games[GAMES];   /* addr empty: the place is free */
static volatile int state = LOBBY_OFF, tapped;
static volatile unsigned changes;
static const char *volatile note = "";

int lobby_state(void) { return state; }
unsigned lobby_changes(void) { return __atomic_load_n(&changes, __ATOMIC_ACQUIRE); }
const char *lobby_game(int i) { return i >= 0 && i < GAMES ? games[i].text : 0; }
const char *lobby_get_note(void) { return note; }
void lobby_tap(int code) { __atomic_store_n(&tapped, code, __ATOMIC_RELEASE); }

static int take_tap(void) { return __atomic_exchange_n(&tapped, 0, __ATOMIC_ACQ_REL); }
static void changed(void) { __atomic_add_fetch(&changes, 1, __ATOMIC_RELEASE); }
static void show(int s) { state = s; changed(); }

void lobby_note(const char *text)
{
  plat_log(text);
  note = text;
  changed();
}

/* ---- the search ---- */

static void found(net_addr_t *from, net_querydata_t *data, unsigned int ping, void *user)
{
  const char *addr = NET_AddrToString(from);
  int i, at = -1;
  (void)ping; (void)user;
  for (i = GAMES - 1; i >= 0; i--) if (!games[i].addr[0]) at = i;
  for (i = 0; i < GAMES; i++) if (!strcmp(games[i].addr, addr)) at = i;
  if (at < 0) return;
  if (data->server_state != 0 || data->num_players >= data->max_players) {     /* 0: it waits for players */
    if (games[at].addr[0]) { games[at].addr[0] = games[at].text[0] = 0; changed(); }
    return;
  }
  games[at].seen = plat_ms();
  if (games[at].addr[0]) return;
  M_StringCopy(games[at].addr, addr, sizeof games[at].addr);
  M_snprintf(games[at].text, sizeof games[at].text, "JOIN %s", addr);
  plat_log(games[at].text);
  changed();
}

/* Goes on until something is tapped, so it does not matter which car is first. A game keeps its place in the list, so
 * that a tap never lands on another one. Returns the place, or -1 for "back". */
static int search(void)
{
  unsigned asked = 0;
  int i, first = 1;
  memset(games, 0, sizeof games);
  show(LOBBY_SEARCH);
  for (;;) {
    int code = take_tap();
    if (code == LOBBY_BACK) return -1;
    if (code >= LOBBY_JOIN_GAME && code < LOBBY_JOIN_GAME + GAMES && games[code - LOBBY_JOIN_GAME].addr[0]) return code - LOBBY_JOIN_GAME;
    if (game_visible()) {
      if (first || plat_ms() - asked >= SEARCH_AGAIN) { NET_StartLANQuery(); asked = plat_ms(); first = 0; }
      for (i = 0; i < 8; i++) NET_Query_Poll(found, 0);
      NET_WinCE_QueryNeighbours();
    }
    for (i = 0; i < GAMES; i++)
      if (games[i].addr[0] && plat_ms() - games[i].seen > GONE) { games[i].addr[0] = games[i].text[0] = 0; changed(); }
    plat_sleep(50);
  }
}

/* ---- called by the engine ---- */

/* the engine's command line: what it was started with, and the choice */
static void arguments(char *a, char *b, char *c, char *d)
{
  static char *argv[16];
  static int base;
  char *more[] = { a, b, c, d };
  int i;
  if (!base) {
    base = myargc < 12 ? myargc : 12;
    memcpy(argv, myargv, (size_t)base * sizeof *argv);
  }
  myargc = base;
  for (i = 0; i < 4 && more[i]; i++) argv[myargc++] = more[i];
  myargv = argv;
}

void lobby_choose(void)
{
  static char addr[64];
  take_tap();
  show(LOBBY_MENU);
  for (;;) {
    int code = take_tap(), at;
    if (code == LOBBY_ALONE) { arguments(0, 0, 0, 0); break; }
    /* "private": not put on the public list of servers on the internet */
    if (code == LOBBY_HOST) { arguments("-privateserver", "-deathmatch", "-nodes", "2"); break; }
    if (code == LOBBY_JOIN) {
      lobby_note("");
      if ((at = search()) >= 0) {
        M_StringCopy(addr, games[at].addr, sizeof addr);
        arguments("-connect", addr, "-deathmatch", 0);
        break;
      }
      show(LOBBY_MENU);
    }
    plat_sleep(30);
  }
  note = "";
  show(LOBBY_STARTING);
}

int lobby_wait_cancelled(void)
{
  if (state != LOBBY_WAIT) show(LOBBY_WAIT);
  return take_tap() == LOBBY_BACK;
}

void lobby_done(void) { show(LOBBY_OFF); }
