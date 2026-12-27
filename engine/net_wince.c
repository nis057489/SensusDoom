//
// Copyright(C) 2005-2014 Simon Howard
// Copyright(C) 2026 SensusDoom contributors
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// DESCRIPTION:
//     Networking module that talks UDP through the head unit's Winsock
//     (WS2.dll), in place of the stock net_sdl.c (which needs SDL_net).
//     It provides the same symbol, net_sdl_module, so the rest of the
//     net code is unchanged.
//

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#include "doomtype.h"
#include "i_system.h"
#include "m_argv.h"
#include "m_misc.h"
#include "net_defs.h"
#include "net_io.h"
#include "net_packet.h"
#include "net_sdl.h"
#include "z_zone.h"
#include "plat.h"   // the unit's packet filter and network adapters

// --- minimal Winsock types (the thunks in imports_ws2.h use only builtins) ---

typedef unsigned int wsocket_t;
struct in_addr { unsigned int s_addr; };
struct sockaddr_in {
    short          sin_family;
    unsigned short sin_port;
    struct in_addr sin_addr;
    char           sin_zero[8];
};
struct wince_hostent {
    char  *h_name;
    char **h_aliases;
    short  h_addrtype;
    short  h_length;
    char **h_addr_list;
};

#include "imports_ws2.h"   // routes socket/bind/sendto/... through WS2.dll thunks

#define AF_INET          2
#define SOCK_DGRAM       2
#define IPPROTO_UDP      17
#define INADDR_ANY       0U
#define INADDR_NONE      0xffffffffU
#define INADDR_BROADCAST 0xffffffffU
#define SOL_SOCKET       0xffff
#define SO_BROADCAST     0x0020
#define FIONBIO          0x8004667EL
#define WSAECONNRESET    10054
#define INVALID_SOCKET   ((wsocket_t)~0u)
#define DEFAULT_PORT     2342
#define MAX_ADAPTERS     8

static unsigned short net_htons(unsigned short v)
{
    return (unsigned short)((v << 8) | (v >> 8));
}

static unsigned int net_htonl(unsigned int v)
{
    return (v << 24) | ((v & 0xff00U) << 8) | ((v >> 8) & 0xff00U) | (v >> 24);
}

// Parse dotted-quad "a.b.c.d" into a network-order address.
// Returns INADDR_NONE on failure.
static unsigned int net_inet_addr(const char *s)
{
    unsigned int parts[4];
    int i;
    const char *p = s;

    for (i = 0; i < 4; ++i)
    {
        unsigned int v = 0;
        int digits = 0;
        while (*p >= '0' && *p <= '9')
        {
            v = v * 10 + (unsigned int)(*p - '0');
            ++p; ++digits;
            if (v > 255) return INADDR_NONE;
        }
        if (digits == 0) return INADDR_NONE;
        parts[i] = v;
        if (i < 3)
        {
            if (*p != '.') return INADDR_NONE;
            ++p;
        }
    }
    if (*p != '\0') return INADDR_NONE;

    // network byte order: a is the most significant octet
    return net_htonl((parts[0] << 24) | (parts[1] << 16)
                   | (parts[2] << 8) | parts[3]);
}

static boolean initted = false;     // there is a socket
static boolean bound = false;       // and it is on the game's port
static int port = DEFAULT_PORT;
static wsocket_t udpsocket = INVALID_SOCKET;

typedef struct
{
    net_addr_t          net_addr;
    struct sockaddr_in  sa;
} addrpair_t;

static addrpair_t **addr_table;
static int addr_table_size = -1;

static void NET_WinCE_InitAddrTable(void)
{
    addr_table_size = 16;
    addr_table = Z_Malloc(sizeof(addrpair_t *) * addr_table_size, PU_STATIC, 0);
    memset(addr_table, 0, sizeof(addrpair_t *) * addr_table_size);
}

static boolean AddressesEqual(struct sockaddr_in *a, struct sockaddr_in *b)
{
    return a->sin_addr.s_addr == b->sin_addr.s_addr
        && a->sin_port == b->sin_port;
}

static net_addr_t *NET_WinCE_FindAddress(struct sockaddr_in *sa)
{
    addrpair_t *new_entry;
    int empty_entry = -1;
    int i;

    if (addr_table_size < 0)
        NET_WinCE_InitAddrTable();

    for (i = 0; i < addr_table_size; ++i)
    {
        if (addr_table[i] != NULL && AddressesEqual(sa, &addr_table[i]->sa))
            return &addr_table[i]->net_addr;
        if (empty_entry < 0 && addr_table[i] == NULL)
            empty_entry = i;
    }

    if (empty_entry < 0)
    {
        addrpair_t **new_table;
        int new_size = addr_table_size * 2;

        empty_entry = addr_table_size;
        new_table = Z_Malloc(sizeof(addrpair_t *) * new_size, PU_STATIC, 0);
        memset(new_table, 0, sizeof(addrpair_t *) * new_size);
        memcpy(new_table, addr_table, sizeof(addrpair_t *) * addr_table_size);
        Z_Free(addr_table);
        addr_table = new_table;
        addr_table_size = new_size;
    }

    new_entry = Z_Malloc(sizeof(addrpair_t), PU_STATIC, 0);
    new_entry->sa = *sa;
    new_entry->net_addr.handle = &new_entry->sa;
    new_entry->net_addr.module = &net_sdl_module;
    addr_table[empty_entry] = new_entry;

    return &new_entry->net_addr;
}

static void NET_WinCE_FreeAddress(net_addr_t *addr)
{
    int i;
    for (i = 0; i < addr_table_size; ++i)
    {
        if (addr_table[i] != NULL && addr == &addr_table[i]->net_addr)
        {
            Z_Free(addr_table[i]);
            addr_table[i] = NULL;
            return;
        }
    }
    I_Error("NET_WinCE_FreeAddress: Attempted to remove an unused address!");
}

static boolean NET_WinCE_Startup(void)
{
    static char wsadata[512];   // WSADATA is ~400 bytes
    int p = M_CheckParmWithArgs("-port", 1);
    if (p > 0)
        port = atoi(myargv[p + 1]);

    if (WSAStartup(0x0202, wsadata) != 0)
    {
        I_Error("NET_WinCE: WSAStartup failed");
        return false;
    }
    ihu_fw_allow_udp();   // the unit filters sockets by default; let UDP through
    return true;
}

static void NET_WinCE_SetNonBlocking(wsocket_t s)
{
    unsigned long on = 1;
    ioctlsocket(s, FIONBIO, &on);
}

static void NET_WinCE_EnableBroadcast(wsocket_t s)
{
    int on = 1;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char *) &on, sizeof on);
}

static boolean NET_WinCE_InitClient(void)
{
    if (initted)
        return true;
    if (!NET_WinCE_Startup())
        return false;

    udpsocket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (udpsocket == INVALID_SOCKET)
        I_Error("NET_WinCE_InitClient: Unable to open a socket!");

    NET_WinCE_SetNonBlocking(udpsocket);
    NET_WinCE_EnableBroadcast(udpsocket);
    initted = true;
    return true;
}

static boolean NET_WinCE_InitServer(void)
{
    struct sockaddr_in sa;

    if (bound)
        return true;

    // Looking for games opened a socket on just any port.  A server has to
    // be on the port where the others look for it.

    if (initted)
    {
        closesocket(udpsocket);
        initted = false;
    }

    if (!NET_WinCE_InitClient())
        return false;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = net_htons((unsigned short)port);
    sa.sin_addr.s_addr = INADDR_ANY;

    if (bind(udpsocket, &sa, sizeof sa) != 0)
        I_Error("Unable to open UDP port %i for the game (error %i)",
                port, WSAGetLastError());

    bound = true;
    return true;
}

static void SendTo(unsigned int ip, const net_packet_t *packet)
{
    struct sockaddr_in sa;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = net_htons((unsigned short) port);
    sa.sin_addr.s_addr = ip;
    sendto(udpsocket, (const char *) packet->data, (int) packet->len, 0,
           &sa, sizeof sa);
}

// The unit has several network adapters, and a packet for 255.255.255.255
// leaves through one of them only, which need not be the Wi-Fi.  So the
// broadcast address of each adapter's own network gets one too.

static void SendBroadcast(const net_packet_t *packet)
{
    lan_adapter_t lan[MAX_ADAPTERS];
    int i, n = lan_adapters(lan, MAX_ADAPTERS);

    SendTo(INADDR_BROADCAST, packet);

    for (i = 0; i < n; ++i)
        SendTo(lan[i].ip | ~lan[i].mask, packet);
}

// Some phone hotspots do not pass broadcasts from one guest to another.
// So while looking for games, the addresses next to ours are also asked one
// by one, a few with each call.  Only on networks with a gateway: that is
// the hotspot, not the car's own networks.

void NET_WinCE_QueryNeighbours(void)
{
    static unsigned int next;
    lan_adapter_t lan[MAX_ADAPTERS];
    net_packet_t *packet;
    int i, k, n = lan_adapters(lan, MAX_ADAPTERS);

    packet = NET_NewPacket(10);
    NET_WriteInt16(packet, NET_PACKET_TYPE_QUERY);

    for (k = 0; k < 8; ++k)
    {
        next = next % 254 + 1;          // the last byte: 1 to 254

        for (i = 0; i < n; ++i)
        {
            unsigned int us = net_htonl(lan[i].ip);
            unsigned int mask = net_htonl(lan[i].mask);
            unsigned int ip = (us & 0xffffff00U) | next;

            if (lan[i].gateway != 0 && ip != us && ((ip ^ us) & mask) == 0
             && (ip | mask) != INADDR_BROADCAST && (ip & ~mask) != 0)
                SendTo(net_htonl(ip), packet);
        }
    }

    NET_FreePacket(packet);
}

static void NET_WinCE_SendPacket(net_addr_t *addr, net_packet_t *packet)
{
    struct sockaddr_in *sa;

    if (addr == &net_broadcast_addr)
    {
        SendBroadcast(packet);
        return;
    }

    // Errors do not matter here: the protocol sends again what got lost.

    sa = (struct sockaddr_in *) addr->handle;
    sendto(udpsocket, (const char *) packet->data, (int) packet->len, 0,
           sa, sizeof *sa);
}

static boolean NET_WinCE_RecvPacket(net_addr_t **addr, net_packet_t **packet)
{
    static unsigned char buf[1500];
    struct sockaddr_in from;
    int fromlen, result, tries = 0;

    // Winsock reports here that an earlier packet found nobody at its port.
    // What others have sent comes behind that.

    do
    {
        fromlen = sizeof from;
        result = recvfrom(udpsocket, (char *) buf, sizeof buf, 0,
                          &from, &fromlen);
    } while (result < 0 && WSAGetLastError() == WSAECONNRESET
             && ++tries < 300);

    if (result < 0)
        return false;

    *packet = NET_NewPacket(result);
    memcpy((*packet)->data, buf, result);
    (*packet)->len = result;
    *addr = NET_WinCE_FindAddress(&from);
    return true;
}

static void NET_WinCE_AddrToString(net_addr_t *addr, char *buffer,
                                   int buffer_len)
{
    struct sockaddr_in *sa = (struct sockaddr_in *) addr->handle;
    unsigned int host = net_htonl(sa->sin_addr.s_addr);
    unsigned short pt = net_htons(sa->sin_port);

    M_snprintf(buffer, buffer_len, "%i.%i.%i.%i",
               (int)((host >> 24) & 0xff), (int)((host >> 16) & 0xff),
               (int)((host >> 8) & 0xff), (int)(host & 0xff));

    if (pt != DEFAULT_PORT)
    {
        char portbuf[16];
        M_snprintf(portbuf, sizeof portbuf, ":%i", (int) pt);
        M_StringConcat(buffer, portbuf, buffer_len);
    }
}

static net_addr_t *NET_WinCE_ResolveAddress(char *address)
{
    struct sockaddr_in sa;
    char *hostname;
    int addr_port = port;
    char *colon;
    unsigned int ip;

    colon = strchr(address, ':');
    if (colon != NULL)
    {
        hostname = M_StringDuplicate(address);
        hostname[colon - address] = '\0';
        addr_port = atoi(colon + 1);
    }
    else
    {
        hostname = address;
    }

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = net_htons((unsigned short) addr_port);

    ip = net_inet_addr(hostname);
    if (ip == INADDR_NONE)
    {
        // Not dotted-quad: try a DNS lookup (hostnames on the LAN).
        struct wince_hostent *he = (struct wince_hostent *) gethostbyname(hostname);
        if (he != NULL && he->h_addr_list != NULL && he->h_addr_list[0] != NULL)
            memcpy(&sa.sin_addr.s_addr, he->h_addr_list[0], 4);
        else
        {
            if (hostname != address) free(hostname);
            return NULL;
        }
    }
    else
    {
        sa.sin_addr.s_addr = ip;
    }

    if (hostname != address)
        free(hostname);

    return NET_WinCE_FindAddress(&sa);
}

// Keeps the stock symbol name so net_server.c / net_query.c / d_loop.c are
// unchanged.
net_module_t net_sdl_module =
{
    NET_WinCE_InitClient,
    NET_WinCE_InitServer,
    NET_WinCE_SendPacket,
    NET_WinCE_RecvPacket,
    NET_WinCE_AddrToString,
    NET_WinCE_FreeAddress,
    NET_WinCE_ResolveAddress,
};
