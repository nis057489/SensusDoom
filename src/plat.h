/* plat.h - what the game's side (engine headers) and the unit's side (Windows CE headers) share.
 * Only plain C types, because the two sets of headers do not go together. */
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

/* game.c: the engine, on a thread of its own */
#define GAME_W 320
#define GAME_H 200
enum { GAME_HIDDEN, GAME_TILE, GAME_FULL };          /* where the app is; only in full screen can it be played */
void game_run(const char *wad);                      /* the thread's work; does not return */
void game_place(int place);                          /* GAME_...; any thread */
int game_visible(void);
void game_key(int key, int down);                    /* a doomkeys.h key, or one of the LOBBY_ codes; GUI thread */
const unsigned *game_picture(int *fresh);            /* 320 x 200 x 0x00RRGGBB; the drawing thread only; 0 before the first */
extern volatile unsigned game_pictures;              /* how many have been drawn */
extern volatile int game_halted;                     /* no sound now */

/* lobby.c: the start menu */
enum { LOBBY_OFF, LOBBY_MENU, LOBBY_SEARCH, LOBBY_WAIT, LOBBY_STARTING };         /* lobby_state; qml/main.qml has them too */
enum { LOBBY_CODES = 1000, LOBBY_ALONE, LOBBY_HOST, LOBBY_JOIN, LOBBY_BACK, LOBBY_JOIN_GAME = 1100 };   /* what is tapped */
int lobby_state(void);                               /* these four for the GUI thread */
unsigned lobby_changes(void);                        /* another number after every change of what follows */
const char *lobby_game(int i);                       /* the list of games: "" for a free place, 0 after the last */
const char *lobby_get_note(void);                    /* why the menu is back; "" if there is nothing to say */
void lobby_tap(int code);
void lobby_choose(void);                             /* the rest is for the engine: returns when something was chosen */
int lobby_wait_cancelled(void);                      /* asked again and again while waiting for the other car */
void lobby_note(const char *text);                   /* the text has to stay */
void lobby_done(void);

/* plat.c */
unsigned plat_ms(void);
void plat_sleep(unsigned ms);
void plat_log(const char *text);
void plat_failed(void) __attribute__((noreturn));    /* the game cannot go on: the last line of stderr says why */
extern volatile int plat_has_failed;
extern char plat_last_error[256];

/* screen.c: the picture, drawn with OpenGL ES over what Qt has drawn */
int screen_start(void);                              /* 0: this unit has no usable OpenGL ES library */
void screen_place(int x, int y, int w, int h);       /* in pixels of the window, from its top left; w = 0: nothing */
void screen_draw(void);                              /* on Qt's drawing thread, its context current */

/* lan.c */
typedef struct { unsigned ip, mask, gateway; } lan_adapter_t;      /* bytes in network order; gateway 0: none */
int lan_adapters(lan_adapter_t *to, int room);       /* returns how many */

/* firewall.c: let Doom's UDP netplay through the unit's packet filter (host + client) */
int ihu_fw_allow_udp(void);                          /* 0 if UDP is permitted both ways; <0 if it could not */

/* wave.c: the unit's sound output */
int wave_start(void (*mix)(short *out, int frames)); /* 22050 Hz stereo, on a thread of its own; 0: no sound */
#define WAVE_RATE 22050
#ifdef __cplusplus
}
#endif
