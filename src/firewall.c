/* firewall.c - open the Windows Filtering Platform for Doom's UDP netplay on
 * the head unit. The unit filters sockets by default (outbound, and inbound on
 * a listening port), so without this the host never sees the other car's first
 * packet. Same technique SensusWeather uses on this exact unit (fwpuclnt.dll,
 * FwpmFilterAdd0), here as *hard* permits for UDP both ways. The session is
 * dynamic: the rules last while the engine handle stays open, i.e. for the life
 * of the process, and we never close it. */
#include <ihu/ihu.h>
#include "plat.h"

typedef unsigned int   u32;
typedef unsigned short u16;
typedef unsigned char  u8;

/* 32-bit layouts of the fwpmtypes.h structures; only the fields used are named. */
typedef struct { u32 a; u16 b, c; u8 d[8]; } fw_guid;
typedef struct { u32 type; union { u32 u; const void *p; } v; } fw_value;   /* type 1: uint8, 2: uint16, 4: ptr to uint64 */
typedef struct { fw_guid field; u32 match; fw_value value; } fw_cond;       /* match 0: equal */
typedef struct {
  fw_guid key; const wchar_t *name, *text; u32 flags; const void *provider; u32 blob[2];
  fw_guid layer, sublayer; fw_value weight; u32 nconds; fw_cond *conds; u32 action; fw_guid callout;
  u32 pad; u32 context[4]; void *reserved; u32 pad2; u32 id[2]; fw_value effective;
} fw_filter;
typedef struct { fw_guid key; const wchar_t *name, *text; u32 flags; const void *provider; u32 blob[2]; u16 weight, pad; } fw_sublayer;
typedef struct { fw_guid key; const wchar_t *name, *text; u32 flags, wait, pid; const void *sid; const wchar_t *user; BOOL kernel; } fw_session;

/* FWPM_LAYER_ALE_AUTH_CONNECT_V4 (outbound) and ..._RECV_ACCEPT_V4 (inbound) */
static const fw_guid LAYER_CONNECT_V4 = { 0xc38d57d1, 0x05a7, 0x4c33, { 0x90, 0x4f, 0x7f, 0xbc, 0xee, 0xe6, 0x0e, 0x82 } };
static const fw_guid LAYER_RECV_V4    = { 0xe1cd9fe7, 0xf4b5, 0x4273, { 0x96, 0xc0, 0x59, 0x2e, 0x48, 0x7b, 0x86, 0x50 } };
static const fw_guid COND_PROTOCOL    = { 0x3971ef2b, 0x623e, 0x4f9a, { 0x8c, 0xb1, 0x6e, 0x79, 0xb8, 0x06, 0xb9, 0xa7 } };
static const fw_guid OUR_SUBLAYER     = { 0x7a3f1c22, 0x9b4e, 0x4d61, { 0x8a, 0x05, 0x44, 0x4f, 0x4f, 0x4d, 0x32, 0x00 } }; /* ...DOOM2 */

#define IPPROTO_UDP 17

/* Returns 0 if UDP is now permitted both ways (or already was). */
int ihu_fw_allow_udp(void)
{
  typedef DWORD (*openfn)(const wchar_t *, u32, void *, const void *, HANDLE *);
  typedef DWORD (*subfn)(HANDLE, const fw_sublayer *, void *);
  typedef DWORD (*addfn)(HANDLE, const fw_filter *, void *, void *);
  static const fw_guid *LAYERS[2] = { &LAYER_CONNECT_V4, &LAYER_RECV_V4 };
  static const u32 HIGH[2] = { 0xffffffffu, 0xffffffffu };
  static HANDLE eng;                                  /* open => the rules are in force */
  HANDLE m;
  openfn fopen_;
  subfn fsub;
  addfn fadd;
  fw_session ses = {0};
  fw_sublayer s = {0};
  DWORD r;
  int i;

  if (eng) return 0;                                  /* already opened this run */

  m = LoadLibraryW(L"fwpuclnt.dll");
  fopen_ = m ? (openfn)GetProcAddressW(m, L"FwpmEngineOpen0") : 0;
  fsub   = m ? (subfn)GetProcAddressW(m, L"FwpmSubLayerAdd0") : 0;
  fadd   = m ? (addfn)GetProcAddressW(m, L"FwpmFilterAdd0") : 0;
  if (!fopen_ || !fsub || !fadd) { ihu_log(L"[net] firewall: fwpuclnt.dll unavailable"); return -1; }

  ses.name = ses.text = L"DOOM"; ses.flags = 1;       /* FWPM_SESSION_FLAG_DYNAMIC */
  r = fopen_(0, 10, 0, &ses, &eng);                   /* 10: RPC_C_AUTHN_WINNT */
  if (r) { eng = 0; ihu_log(L"[net] firewall: open %x", (u32)r); return (int)r; }

  s.key = OUR_SUBLAYER; s.name = s.text = L"DOOM"; s.weight = 0xffff;
  r = fsub(eng, &s, 0);
  if (r == 0x80320009u) r = 0;                        /* FWP_E_ALREADY_EXISTS */
  if (r) { ihu_log(L"[net] firewall: sublayer %x", (u32)r); }

  for (i = 0; i < 2; i++)                             /* outbound, then inbound */
  {
    fw_filter f = {0};
    fw_cond c = {0};
    u32 id[2] = { 0, 0 };

    c.field = COND_PROTOCOL; c.match = 0; c.value.type = 1; c.value.v.u = IPPROTO_UDP;
    f.name = f.text = L"DOOM: UDP";
    f.flags = 8;                                      /* FWPM_FILTER_FLAG_CLEAR_ACTION_RIGHT (hard permit) */
    f.layer = *LAYERS[i]; f.sublayer = OUR_SUBLAYER;
    f.weight.type = 4; f.weight.v.p = HIGH;
    f.nconds = 1; f.conds = &c;
    f.action = 0x1002;                                /* FWP_ACTION_PERMIT */
    r = fadd(eng, &f, 0, id);
    ihu_log(L"[net] firewall: permit UDP %s: %x", i ? L"in" : L"out", (u32)r);
    if (r) break;
  }

  if (r) { eng = 0; return (int)r; }                  /* leave it; nothing else to undo cleanly */
  return 0;
}
