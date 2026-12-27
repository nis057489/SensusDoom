/* netplay.c - one "car" for netplay.py: the engine, game.c, lobby.c and net_wince.c as they are, on Linux.
 * Winsock is Linux's sockets, the screen is nothing, and commands from stdin are the taps.
 *
 *   key <code> <down>    as from the QML
 *   place <0-2>          GAME_HIDDEN, GAME_TILE, GAME_FULL
 *
 * On stdout: "lobby <state> <list of games>|<note>" after each change, "tic <number> <players> <checksum>" after each
 * tic of a level with other players in it, "at <state of things>" every half second, and "failed" when the game stops. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "d_event.h"
#include "doomstat.h"
#include "d_loop.h"
#include "net_client.h"
#include "p_local.h"
#include "plat.h"

/* ---- Winsock (ihu/ws2.spec) ---- */
int ws_WSAStartup(unsigned short v, void *d) { (void)v; (void)d; return 0; }
int ws_WSAGetLastError(void) { return errno == EAGAIN ? 10035 : 10000 + errno; }
unsigned ws_socket(int a, int t, int p) { return (unsigned)socket(a, t, p); }
int ws_bind(unsigned s, const void *a, int n) { return bind((int)s, a, (socklen_t)n); }
int ws_closesocket(unsigned s) { return close((int)s); }
int ws_ioctlsocket(unsigned s, long c, unsigned long *on) { (void)c; (void)on; return fcntl((int)s, F_SETFL, O_NONBLOCK); }
int ws_setsockopt(unsigned s, int l, int n, const char *v, int len)
{
  if (l != 0xffff || n != 0x20) abort();
  return setsockopt((int)s, SOL_SOCKET, SO_BROADCAST, v, (socklen_t)len);
}
int ws_sendto(unsigned s, const char *b, int n, int f, const void *to, int tl)
{
  const struct sockaddr_in *a = to;
  if (getenv("NO_BROADCAST") && (ntohl(a->sin_addr.s_addr) & 255) == 255) return n;    /* a hotspot that keeps them */
  return (int)sendto((int)s, b, (size_t)n, f, to, (socklen_t)tl);
}
int ws_recvfrom(unsigned s, char *b, int n, int f, void *from, int *fl)
{
  socklen_t l = (socklen_t)*fl;
  int r = (int)recvfrom((int)s, b, (size_t)n, f, from, &l);
  *fl = (int)l;
  return r;
}
void *ws_gethostbyname(const char *n) { fprintf(stderr, "gethostbyname %s\n", n); abort(); }    /* nobody on the internet is asked */

int ihu_fw_allow_udp(void) { return 0; }
int lan_adapters(lan_adapter_t *to, int room)
{
  struct ifaddrs *all, *i;
  int n = 0;
  if (getifaddrs(&all)) return 0;
  for (i = all; i && n < room; i = i->ifa_next) {
    if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || i->ifa_flags & IFF_LOOPBACK) continue;
    to[n].ip = ((struct sockaddr_in *)i->ifa_addr)->sin_addr.s_addr;
    to[n].mask = ((struct sockaddr_in *)i->ifa_netmask)->sin_addr.s_addr;
    to[n].gateway = !strcmp(i->ifa_name, "wifi0");
    n++;
  }
  freeifaddrs(all);
  return n;
}

/* ---- the unit ---- */
volatile int plat_has_failed;
char plat_last_error[256];
extern int prndindex;
static pthread_t game;

/* the engine asks for the time after every tic (NetUpdate), so between two tics all is as the last one left it */
static void tic_done(void)
{
  static int last = -1;
  unsigned sum = (unsigned)prndindex;
  int i, n = 0;
  if (!pthread_equal(pthread_self(), game) || gametic == last) return;
  last = gametic;
  if (gamestate != GS_LEVEL || !netgame) return;
  for (i = 0; i < MAXPLAYERS; i++) {
    const mobj_t *m = players[i].mo;
    if (!playeringame[i] || !m) continue;
    n++;
    const unsigned v[] = { (unsigned)m->x, (unsigned)m->y, (unsigned)m->z, m->angle, (unsigned)players[i].health, (unsigned)players[i].ammo[0] };
    for (unsigned k = 0; k < sizeof v / sizeof *v; k++) sum = sum * 16777619u ^ v[k];
  }
  printf("tic %d %d %08x\n", gametic, n, sum);
}

unsigned plat_ms(void)
{
  struct timespec t;
  tic_done();
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (unsigned)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}
void plat_sleep(unsigned ms) { usleep(ms * 1000); }
void plat_log(const char *t) { fprintf(stderr, "[game] %s\n", t); }
int wave_start(void (*mix)(short *, int)) { (void)mix; return 0; }
int no_system(const char *c) { (void)c; return 1; }
void engine_exit(int code) { printf("failed %d\n", code); fflush(stdout); _exit(9); }

static void *play(void *wad) { game = pthread_self(); game_run(wad); return 0; }

int main(int argc, char **argv)
{
  char line[100];
  int a, b, beat = 0;
  unsigned seen = 0;
  pthread_t t;
  if (argc != 2) return 2;
  setvbuf(stdout, 0, _IOLBF, 0);
  fcntl(0, F_SETFL, O_NONBLOCK);
  game_place(GAME_FULL);
  pthread_create(&t, 0, play, argv[1]);
  for (;; usleep(20000)) {
    if (seen != lobby_changes()) {
      const char *s;
      seen = lobby_changes();
      printf("lobby %d ", lobby_state());
      for (int i = 0; (s = lobby_game(i)); i++) printf("%s,", s);
      printf("|%s\n", lobby_get_note());
    }
    if (++beat % 25 == 0)
      printf("at net=%d connected=%d dm=%d me=%d gametic=%d level=%d usergame=%d halted=%d\n", netgame, net_client_connected, deathmatch, consoleplayer, gametic,
             gamestate == GS_LEVEL, usergame, game_halted);
    while (fgets(line, sizeof line, stdin)) {
      if (sscanf(line, "key %d %d", &a, &b) == 2) game_key(a, b);
      else if (sscanf(line, "place %d", &a) == 1) game_place(a);
    }
    clearerr(stdin);
  }
}
