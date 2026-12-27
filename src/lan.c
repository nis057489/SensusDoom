/* lan.c - the unit's network adapters, for finding other cars (engine/net_wince.c). */
#include <ihu/ihu.h>
#include "plat.h"

/* "a.b.c.d" as it goes over the network; 0 if it is something else */
static unsigned address(const char *s)
{
  unsigned char b[4];
  unsigned r;
  for (int i = 0; i < 4; i++) {
    unsigned v = 0;
    int digits = 0;
    for (; *s >= '0' && *s <= '9' && digits < 4; s++, digits++) v = v * 10 + (unsigned)(*s - '0');
    if (!digits || v > 255 || *s != (i < 3 ? '.' : 0)) return 0;
    b[i] = (unsigned char)v;
    s++;
  }
  memcpy(&r, b, 4);
  return r;
}

/* GetAdaptersInfo gives a chain of IP_ADAPTER_INFO. SensusWeather reads the same places in it, on a car. An adapter can
 * come and go while the menu is open, so this is asked anew each time, but not more than once in two seconds. */
int lan_adapters(lan_adapter_t *to, int room)
{
  typedef DWORD (*info_fn)(void *, DWORD *);
  static info_fn info;
  static lan_adapter_t known[8];
  static int count, tried;
  static unsigned asked;
  int n = 0;
  if (!tried || plat_ms() - asked > 2000) {
    DWORD size = 0;
    if (!tried) {
      HANDLE m = LoadLibraryW(L"iphlpapi.dll");
      info = m ? (info_fn)GetProcAddressW(m, L"GetAdaptersInfo") : 0;
      if (!info) ihu_log(L"[net] no list of network adapters on this unit");
    }
    asked = plat_ms();
    if (info) info(0, &size);
    unsigned char *all = size && size <= 65536 ? ihu_alloc(size) : 0;
    int now = 0;
    if (all && info(all, &size) == 0)
      for (unsigned char *a = all; a && now < 8; a = *(unsigned char **)a) {
        lan_adapter_t l = { address((char *)a + 0x1b0), address((char *)a + 0x1c0), address((char *)a + 0x1d8) };
        if (!l.ip || !l.mask || (l.ip & 0xFF) == 127) continue;
        if (now >= count || known[now].ip != l.ip || known[now].gateway != l.gateway)
          ihu_log(L"[net] adapter %x mask %x gateway %x", l.ip, l.mask, l.gateway);
        known[now++] = l;
      }
    if (all) ihu_free(all);
    if (!tried || now != count) ihu_log(L"[net] %d network adapters", now);
    count = now;
    tried = 1;
  }
  for (; n < count && n < room; n++) to[n] = known[n];
  return n;
}
