/* game.c - Doom itself (engine/, doomgeneric) on a thread of its own: pictures out, keys in.
 *
 * The engine draws 35 pictures a second into a buffer. Three buffers change hands without a lock: one the engine
 * writes, one the screen shows, and the latest finished one, whose number is in "ready". */
#include <string.h>
#include <stdlib.h>
#include "doomgeneric.h"
#include "doomkeys.h"
#include "doomstat.h"
#include "d_main.h"
#include "m_config.h"
#include "m_controls.h"
#include "m_misc.h"
#include "doomfeatures.h"
#include "plat.h"
#ifdef FEATURE_MULTIPLAYER
#include "net_defs.h"
#include "net_io.h"
#include "net_query.h"
#endif

#define FRESH 4u
static unsigned pictures[3][GAME_W * GAME_H];
static unsigned ready = 1, writing = 0, showing = 2;
volatile unsigned game_pictures;
volatile int game_halted;

static volatile int place = GAME_HIDDEN;
static unsigned lost;                                  /* time spent halted, which the game must not notice */

extern int messageToPrint, saveStringEnter;            /* m_menu.c */

void DG_Init(void) {}
void DG_SetWindowTitle(const char *title) { plat_log(title); }
void DG_SleepMs(uint32_t ms) { plat_sleep(ms); }
uint32_t DG_GetTicksMs(void) { return plat_ms() - lost + 1; }   /* 0 has a meaning in i_timer.c */

void DG_DrawFrame(void)
{
  memcpy(pictures[writing], DG_ScreenBuffer, sizeof pictures[0]);
  writing = __atomic_exchange_n(&ready, writing | FRESH, __ATOMIC_ACQ_REL) & 3;
  game_pictures++;
}

const unsigned *game_picture(int *fresh)
{
  *fresh = (__atomic_load_n(&ready, __ATOMIC_ACQUIRE) & FRESH) != 0;
  if (*fresh) showing = __atomic_exchange_n(&ready, showing, __ATOMIC_ACQ_REL) & 3;
  return game_pictures ? pictures[showing] : 0;
}

/* ---- multiplayer lobby state (set by this thread, read by the GUI via shell.cpp) ---- */
#define MP_MAX 8
static volatile int mp_state = -1;      /* -1 inactive, 0 menu, 1 searching, 2 server list, 3 done */
static volatile int mp_count;           /* servers found */
static volatile int mp_cmd;             /* a choice from the menu, via game_key (>= 1000) */
static char mp_name[MP_MAX][72];        /* what the list shows */
static char mp_addr[MP_MAX][64];        /* what we -connect to */

/* ---- keys: written by the GUI thread, read by the game's ---- */
#define KEYS 64u
static volatile unsigned short keys[KEYS];
static volatile unsigned key_in, key_out;

void game_key(int key, int down)
{
  unsigned at;
  if (key >= 1000) { if (down) mp_cmd = key; return; }   /* a multiplayer-menu choice, not a Doom key */
  at = key_in;
  if (at - key_out >= KEYS) return;
  keys[at % KEYS] = (unsigned short)((key & 0xFF) | (down ? 0x100 : 0));
  __atomic_store_n(&key_in, at + 1, __ATOMIC_RELEASE);
}

/* The few buttons on the screen mean what is wanted at that moment. In a menu FIRE chooses and USE goes back; to a
 * question they answer yes and no; and for a saved game, which needs a name, FIRE types the name of the level. */
static unsigned char typed[16];
static unsigned typed_n, typed_at, fire_as = KEY_FIRE, use_as = KEY_USE;

static void type_name(void)
{
  unsigned n = 0;
  if (gamemode == commercial) {
    typed[n++] = 'm'; typed[n++] = 'a'; typed[n++] = 'p'; typed[n++] = ' ';
    if (gamemap > 9) typed[n++] = (unsigned char)('0' + gamemap / 10);
  } else {
    typed[n++] = 'e'; typed[n++] = (unsigned char)('0' + gameepisode); typed[n++] = 'm';
  }
  typed[n++] = (unsigned char)('0' + gamemap % 10);
  typed[n++] = KEY_ENTER;
  typed_n = n;
  typed_at = 0;
}

int DG_GetKey(int *pressed, unsigned char *key)
{
  if (typed_at < typed_n) { *pressed = 1; *key = typed[typed_at++]; return 1; }
  if (key_out == __atomic_load_n(&key_in, __ATOMIC_ACQUIRE)) return 0;
  unsigned k = keys[key_out % KEYS];
  __atomic_store_n(&key_out, key_out + 1, __ATOMIC_RELEASE);
  *pressed = (k & 0x100) != 0;
  *key = (unsigned char)k;
  if (*key == KEY_FIRE) {
    if (*pressed && saveStringEnter) { type_name(); *key = typed[typed_at++]; return 1; }
    if (*pressed) fire_as = messageToPrint ? 'y' : menuactive ? KEY_ENTER : KEY_FIRE;
    *key = (unsigned char)fire_as;
  } else if (*key == KEY_USE) {
    if (*pressed) use_as = messageToPrint ? 'n' : saveStringEnter ? KEY_ESCAPE : menuactive ? KEY_BACKSPACE : KEY_USE;
    *key = (unsigned char)use_as;
  }
  return 1;
}

/* m_menu.c calls this in place of I_Quit (build.py): a tile app is closed by the unit, so "quit" goes to the title */
void game_quit(void)
{
  M_SaveDefaults();
  D_StartTitle();
}

/* ---- multiplayer lobby: a menu shown before the engine starts ----------------------
 * Runs on this (game) thread before doomgeneric_Create, because the engine connects
 * during its own start-up. The GUI (shell.cpp -> qml/main.qml) shows mp_state and the
 * server list and sends the player's choice back through game_key as codes >= 1000.
 * A USB doomdm.txt (g_netcfg) bypasses all of this, so the stick path is unchanged. */
#ifdef FEATURE_MULTIPLAYER
static void mp_found(net_addr_t *addr, net_querydata_t *data, unsigned int ping, void *ud)
{
  char *a = NET_AddrToString(addr);
  int i;
  (void)ping; (void)ud;
  for (i = 0; i < mp_count; i++) if (!strcmp(mp_addr[i], a)) return;   /* already listed */
  if (mp_count >= MP_MAX) return;
  strncpy(mp_addr[mp_count], a, sizeof mp_addr[0] - 1);
  mp_addr[mp_count][sizeof mp_addr[0] - 1] = 0;
  M_snprintf(mp_name[mp_count], sizeof mp_name[0], "%s   %d/%d",
             (data->description && data->description[0]) ? data->description : "DOOM host",
             data->num_players, data->max_players);
  mp_count++;
}

/* Fills out with the Doom command-line tail for the chosen mode; blank = single player. */
static void mp_lobby(char *out, int outcap)
{
  out[0] = 0;
  mp_state = 0;                                          /* show the menu */
  for (;;) {
    int c = mp_cmd; mp_cmd = 0;
    if (c == 1001) { mp_state = 3; return; }             /* single player */
    if (c == 1002) {                                     /* host a deathmatch */
      strncpy(out, "-server -deathmatch -nodes 2", outcap - 1);
      out[outcap - 1] = 0; mp_state = 3; return;
    }
    if (c == 1003) {                                     /* join: look for games on the LAN */
      unsigned t0;
      mp_count = 0;
      mp_state = 1;
      NET_StartLANQuery();
      t0 = plat_ms();
      while (plat_ms() - t0 < 3000) { NET_Query_Poll(mp_found, 0); plat_sleep(50); }
      mp_state = 2;                                       /* show whatever was found */
      for (;;) {
        int d = mp_cmd; mp_cmd = 0;
        if (d == 1004) { mp_state = 0; break; }           /* back to the menu */
        if (d >= 1100 && d < 1100 + mp_count) {
          M_snprintf(out, outcap, "-connect %s -deathmatch", mp_addr[d - 1100]);
          mp_state = 3; return;
        }
        plat_sleep(50);
      }
      continue;
    }
    plat_sleep(50);
  }
}
#endif /* FEATURE_MULTIPLAYER */

/* accessors for the GUI thread (shell.cpp), declared in plat.h */
int mp_get_state(void) { return mp_state; }
int mp_get_count(void) { return mp_count; }
const char *mp_get_name(int i) { return (i >= 0 && i < mp_count) ? mp_name[i] : ""; }

/* ---- running it ---- */
void game_place(int p) { place = p; }

/* in the small place on the home screen the demos go on, but a game that is being played waits */
static int halted(void) { return place == GAME_HIDDEN || (place == GAME_TILE && usergame && !demoplayback); }

/* Extra command-line arguments for a deathmatch, read from a USB stick by
 * main.cpp (e.g. "-server -deathmatch -nodes 2" or "-connect 192.168.1.5
 * -deathmatch"). Empty for an ordinary single-player launch. */
extern char g_netcfg[256];

void game_run(const char *wad)
{
  static char netcfg[256];
  static char *argv[32] = { "doom", "-iwad", 0, "-mb", "8" };
  int argc = 5, i = 0;
  argv[2] = (char *)wad;

  /* A USB doomdm.txt overrides everything (keeps the stick test path intact). */
  netcfg[0] = 0;
  if (g_netcfg[0]) {
    strncpy(netcfg, g_netcfg, sizeof netcfg - 1);
    netcfg[sizeof netcfg - 1] = 0;
  }
#ifdef FEATURE_MULTIPLAYER
  else {
    mp_lobby(netcfg, sizeof netcfg);   /* in-game menu: single / host / join (LAN discovery) */
  }
#endif

  /* split netcfg on spaces in place, pointing argv at each token */
  while (netcfg[i] && argc < 31) {
    while (netcfg[i] == ' ') netcfg[i++] = 0;
    if (!netcfg[i]) break;
    argv[argc++] = &netcfg[i];
    while (netcfg[i] && netcfg[i] != ' ') i++;
  }
  doomgeneric_Create(argc, argv);
  key_prevweapon = '[';                                /* after the settings file, which knows neither */
  key_nextweapon = ']';
  plat_log("the game is up");
  for (;;) {
    if (halted()) {
      unsigned since = plat_ms();
      M_SaveDefaults();
      game_halted = 1;
      while (halted()) plat_sleep(50);
      lost += plat_ms() - since;
      game_halted = 0;
    }
    doomgeneric_Tick();
  }
}
