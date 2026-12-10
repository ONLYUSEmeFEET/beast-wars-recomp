/*
 * Dual-Channel Non-Blocking Winsock2 Transport & UDP LAN Discovery (Phase 3B)
 * - Lazy-loads WS2_32.dll strictly outside DllMain (keeps bw_mp_core.dll static imports = KERNEL32 + CRT)
 * - Reliable Channel: Non-blocking TCP_NODELAY with 16-byte BWNP outer framing (never trusts BW_NET_HEADER.packet_size)
 * - Fast Channel: Sequenced UDP datagrams strictly for 0x486 transforms (per-slot seq16 + has_udp_seq + 1.5s TCP fallback)
 * - Remote 0x486 Snapshot Interpolation (clamped alpha [0,1], shortest-path MR_QUAT nlerp)
 */
#include "net/bw_net.h"
#include "core/bw_mp_core.h"
#include "bots/bw_bots.h"
#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* Minimal Winsock2 ABI definitions (avoids pulling winsock2.h static link dependencies) */
typedef uintptr_t BW_SOCKET;
#define BW_INVALID_SOCKET ((BW_SOCKET)(~0u))
#define BW_SOCKET_ERROR   (-1)
#define BW_AF_INET        2
#define BW_SOCK_STREAM    1
#define BW_SOCK_DGRAM     2
#define BW_IPPROTO_TCP    6
#define BW_IPPROTO_UDP    17
#define BW_SOL_SOCKET     0xFFFF
#define BW_SO_REUSEADDR   0x0004
#define BW_SO_BROADCAST   0x0020
#define BW_SO_ERROR       0x1007
#define BW_TCP_NODELAY    0x0001
#define BW_FIONBIO        0x8004667Eu
#define BW_WSAEWOULDBLOCK 10035
#define BW_WSAEINPROGRESS 10036
#define BW_WSAECONNRESET  10054

#pragma pack(push, 1)
typedef struct BwSockAddrIn {
    uint16_t sin_family;
    uint16_t sin_port;
    uint32_t sin_addr;
    uint8_t  sin_zero[8];
} BwSockAddrIn;

typedef struct BwWsaData {
    uint16_t wVersion;
    uint16_t wHighVersion;
    char     szDescription[257];
    char     szSystemStatus[129];
    uint16_t iMaxSockets;
    uint16_t iMaxUdpDg;
    char*    lpVendorInfo;
} BwWsaData;

typedef struct BwFdSet {
    uint32_t  fd_count;
    BW_SOCKET fd_array[64];
} BwFdSet;

typedef struct BwTimeVal {
    int32_t tv_sec;
    int32_t tv_usec;
} BwTimeVal;

typedef enum BwNetFrameKind {
    BW_NF_GAME_PKT    = 0,
    BW_NF_LOBBY_SYNC  = 1,
    BW_NF_LOBBY_JOIN  = 2,
    BW_NF_LOBBY_READY = 3,
    BW_NF_LOBBY_START = 4,
    BW_NF_PING        = 5,
    BW_NF_PONG        = 6,
    BW_NF_LEAVE       = 7,
    BW_NF_UDP_HELLO   = 8,
    BW_NF_ASSIGN_SLOT = 9
} BwNetFrameKind;

typedef struct BwNetFrameHdr {
    uint32_t magic;
    uint8_t  ver;
    uint8_t  kind;
    uint16_t payload_len;
    uint16_t seq;
    uint16_t flags;     /* low byte: from_slot (0..3) */
    uint32_t send_ms;
} BwNetFrameHdr; /* 16 bytes */

typedef struct BwNetJoinPayload {
    uint8_t ui_char_id;
    uint8_t pad[3];
    char    name[16];
} BwNetJoinPayload;

typedef struct BwNetAssignPayload {
    uint8_t  assigned_slot;
    uint8_t  pad[3];
    uint32_t udp_nonce;
} BwNetAssignPayload;

typedef struct BwNetUdpHelloPayload {
    uint8_t  slot;
    uint8_t  pad[3];
    uint32_t udp_nonce;
} BwNetUdpHelloPayload;

typedef struct BwNetBeaconPkt {
    uint32_t magic;       /* BW_NET_BEACON_MAGIC */
    uint8_t  ver;
    uint8_t  arena_idx;
    uint8_t  cur_players;
    uint8_t  max_players;
    uint8_t  frag_limit;
    uint8_t  pad;
    uint16_t tcp_port;
    char     room_name[24];
    uint32_t session_id;  /* Unique host session ID so LAN + 127.0.0.1 beacons deduplicate to 1 room */
    uint8_t  reserved[24];
} BwNetBeaconPkt; /* 64 bytes */
#pragma pack(pop)

/* Lazy WS2_32.dll function pointers */
typedef int       (WINAPI *pfn_WSAStartup_t)(uint16_t, BwWsaData*);
typedef int       (WINAPI *pfn_WSACleanup_t)(void);
typedef int       (WINAPI *pfn_WSAGetLastError_t)(void);
typedef BW_SOCKET (WINAPI *pfn_socket_t)(int, int, int);
typedef int       (WINAPI *pfn_closesocket_t)(BW_SOCKET);
typedef int       (WINAPI *pfn_ioctlsocket_t)(BW_SOCKET, uint32_t, uint32_t*);
typedef int       (WINAPI *pfn_setsockopt_t)(BW_SOCKET, int, int, const char*, int);
typedef int       (WINAPI *pfn_getsockopt_t)(BW_SOCKET, int, int, char*, int*);
typedef int       (WINAPI *pfn_bind_t)(BW_SOCKET, const BwSockAddrIn*, int);
typedef int       (WINAPI *pfn_listen_t)(BW_SOCKET, int);
typedef BW_SOCKET (WINAPI *pfn_accept_t)(BW_SOCKET, BwSockAddrIn*, int*);
typedef int       (WINAPI *pfn_connect_t)(BW_SOCKET, const BwSockAddrIn*, int);
typedef int       (WINAPI *pfn_send_t)(BW_SOCKET, const char*, int, int);
typedef int       (WINAPI *pfn_recv_t)(BW_SOCKET, char*, int, int);
typedef int       (WINAPI *pfn_sendto_t)(BW_SOCKET, const char*, int, int, const BwSockAddrIn*, int);
typedef int       (WINAPI *pfn_recvfrom_t)(BW_SOCKET, char*, int, int, BwSockAddrIn*, int*);
typedef int       (WINAPI *pfn_select_t)(int, BwFdSet*, BwFdSet*, BwFdSet*, const BwTimeVal*);
typedef uint32_t  (WINAPI *pfn_inet_addr_t)(const char*);
typedef uint16_t  (WINAPI *pfn_htons_t)(uint16_t);
typedef uint16_t  (WINAPI *pfn_ntohs_t)(uint16_t);

static HMODULE s_ws2 = NULL;
static int     s_wsa_started = 0;
static pfn_WSAStartup_t      p_WSAStartup;
static pfn_WSACleanup_t      p_WSACleanup;
static pfn_WSAGetLastError_t p_WSAGetLastError;
static pfn_socket_t          p_socket;
static pfn_closesocket_t     p_closesocket;
static pfn_ioctlsocket_t     p_ioctlsocket;
static pfn_setsockopt_t      p_setsockopt;
static pfn_getsockopt_t      p_getsockopt;
static pfn_bind_t            p_bind;
static pfn_listen_t          p_listen;
static pfn_accept_t          p_accept;
static pfn_connect_t         p_connect;
static pfn_send_t            p_send;
static pfn_recv_t            p_recv;
static pfn_sendto_t          p_sendto;
static pfn_recvfrom_t        p_recvfrom;
static pfn_select_t          p_select;
static pfn_inet_addr_t       p_inet_addr;
static pfn_htons_t           p_htons;
static pfn_ntohs_t           p_ntohs;

static int ensure_winsock(void) {
    if (s_wsa_started) return 1;
    if (!s_ws2) {
        s_ws2 = LoadLibraryA("WS2_32.dll");
        if (!s_ws2) return 0;
        p_WSAStartup      = (pfn_WSAStartup_t)GetProcAddress(s_ws2, "WSAStartup");
        p_WSACleanup      = (pfn_WSACleanup_t)GetProcAddress(s_ws2, "WSACleanup");
        p_WSAGetLastError = (pfn_WSAGetLastError_t)GetProcAddress(s_ws2, "WSAGetLastError");
        p_socket          = (pfn_socket_t)GetProcAddress(s_ws2, "socket");
        p_closesocket     = (pfn_closesocket_t)GetProcAddress(s_ws2, "closesocket");
        p_ioctlsocket     = (pfn_ioctlsocket_t)GetProcAddress(s_ws2, "ioctlsocket");
        p_setsockopt      = (pfn_setsockopt_t)GetProcAddress(s_ws2, "setsockopt");
        p_getsockopt      = (pfn_getsockopt_t)GetProcAddress(s_ws2, "getsockopt");
        p_bind            = (pfn_bind_t)GetProcAddress(s_ws2, "bind");
        p_listen          = (pfn_listen_t)GetProcAddress(s_ws2, "listen");
        p_accept          = (pfn_accept_t)GetProcAddress(s_ws2, "accept");
        p_connect         = (pfn_connect_t)GetProcAddress(s_ws2, "connect");
        p_send            = (pfn_send_t)GetProcAddress(s_ws2, "send");
        p_recv            = (pfn_recv_t)GetProcAddress(s_ws2, "recv");
        p_sendto          = (pfn_sendto_t)GetProcAddress(s_ws2, "sendto");
        p_recvfrom        = (pfn_recvfrom_t)GetProcAddress(s_ws2, "recvfrom");
        p_select          = (pfn_select_t)GetProcAddress(s_ws2, "select");
        p_inet_addr       = (pfn_inet_addr_t)GetProcAddress(s_ws2, "inet_addr");
        p_htons           = (pfn_htons_t)GetProcAddress(s_ws2, "htons");
        p_ntohs           = (pfn_ntohs_t)GetProcAddress(s_ws2, "ntohs");
        if (!p_WSAStartup || !p_socket || !p_closesocket || !p_ioctlsocket || !p_setsockopt ||
            !p_bind || !p_listen || !p_accept || !p_connect || !p_send || !p_recv ||
            !p_sendto || !p_recvfrom || !p_select || !p_inet_addr || !p_htons) {
            return 0;
        }
    }
    BwWsaData wd;
    memset(&wd, 0, sizeof(wd));
    if (p_WSAStartup(0x0202u, &wd) != 0) return 0;
    s_wsa_started = 1;
    return 1;
}

static void set_nonblocking(BW_SOCKET s) {
    uint32_t nb = 1u;
    if (p_ioctlsocket) p_ioctlsocket(s, BW_FIONBIO, &nb);
}

static void set_tcp_nodelay(BW_SOCKET s) {
    int one = 1;
    if (p_setsockopt) p_setsockopt(s, BW_IPPROTO_TCP, BW_TCP_NODELAY, (const char*)&one, sizeof(one));
}

/* Per-peer non-blocking TCP + UDP state */
#define BW_RING_SZ 4096

typedef struct BwPeerConn {
    int          active;
    uint8_t      slot;
    BW_SOCKET    tcp;
    uint8_t      rx_buf[BW_RING_SZ];
    uint32_t     rx_len;
    uint8_t      tx_buf[BW_RING_SZ];
    uint32_t     tx_len;
    int          udp_ready;
    uint32_t     udp_nonce;
    BwSockAddrIn udp_addr;
    uint32_t     connect_ms;
    uint32_t     last_rx_ms;
    uint32_t     last_ping_ms;
    uint16_t     ping_ms;
} BwPeerConn;

/* Remote 0x486 snapshot interpolation buffer */
typedef struct BwSnapInterp {
    int               has_s0;
    int               has_s1;
    uint32_t          t0_ms;
    uint32_t          t1_ms;
    BwPktTransform486 s0;
    BwPktTransform486 s1;
} BwSnapInterp;

static BwNetRole       s_role = BW_NET_NONE;
static BW_SOCKET       s_listen_tcp = BW_INVALID_SOCKET;
static BW_SOCKET       s_udp_sock   = BW_INVALID_SOCKET;
static BW_SOCKET       s_beacon_rx  = BW_INVALID_SOCKET;
static BW_SOCKET       s_beacon_tx  = BW_INVALID_SOCKET;
static uint16_t        s_host_port  = BW_NET_DEFAULT_PORT;
static BwNetLobbyState s_lobby;
static BwPeerConn      s_peers[BW_NET_SLOTS]; /* Host: slots 1..3; Client: s_peers[0] = Host */
static int             s_client_connecting = 0;
static char            s_client_ip[64] = "127.0.0.1";
static uint16_t        s_client_port   = BW_NET_DEFAULT_PORT;
static uint8_t         s_client_char   = 5;
static char            s_client_name[16] = "Player";
static uint32_t        s_client_retry_ms = 0;
static uint32_t        s_client_start_ms = 0;
static uint32_t        s_last_beacon_ms  = 0;
static uint32_t        s_last_udp_hello_ms = 0;
static uint16_t        s_tx_udp_seq[BW_NET_SLOTS];
static uint16_t        s_rx_udp_seq[BW_NET_SLOTS];
static uint8_t         s_has_rx_udp_seq[BW_NET_SLOTS];
static BwSnapInterp    s_interp[BW_NET_SLOTS];
static BwNetLanRoom    s_lan_rooms[BW_NET_MAX_ROOMS];
static uint32_t        s_lan_room_sid[BW_NET_MAX_ROOMS];
static uint32_t        s_host_session_id = 0;
static BwNetGamePktCb  s_game_pkt_cb = NULL;
static BwNetTelemetry  s_tel;
static char            s_status[64] = "IDLE";

/* Cached 0x48f spawn packets per slot so Host can re-broadcast during MPWaitForPlayers */
static uint8_t         s_cached_48f[BW_NET_SLOTS][32];
static uint8_t         s_has_cached_48f[BW_NET_SLOTS];

static void close_sock(BW_SOCKET* s) {
    if (*s != BW_INVALID_SOCKET) {
        if (p_closesocket) p_closesocket(*s);
        *s = BW_INVALID_SOCKET;
    }
}

static void peer_reset(BwPeerConn* p) {
    close_sock(&p->tcp);
    memset(p, 0, sizeof(*p));
    p->tcp = BW_INVALID_SOCKET;
}

static int tcp_enqueue_frame(BwPeerConn* p, uint8_t kind, uint8_t from_slot, uint16_t seq,
                             const void* payload, uint16_t plen, int droppable) {
    if (!p || !p->active || p->tcp == BW_INVALID_SOCKET) return 0;
    if (plen > BW_NET_MAX_PAYLOAD) return 0;
    uint32_t need = (uint32_t)sizeof(BwNetFrameHdr) + (uint32_t)plen;
    uint32_t reserve = droppable ? 512u : 0u;
    if (p->tx_len + need + reserve > BW_RING_SZ) {
        return 0; /* Atomic whole-frame policy: never write partial frame */
    }
    BwNetFrameHdr hdr;
    hdr.magic       = BW_NET_MAGIC;
    hdr.ver         = BW_NET_PROTO_VER;
    hdr.kind        = kind;
    hdr.payload_len = plen;
    hdr.seq         = seq;
    hdr.flags       = (uint16_t)(from_slot & 0xFFu);
    hdr.send_ms     = GetTickCount();
    memcpy(p->tx_buf + p->tx_len, &hdr, sizeof(hdr));
    p->tx_len += (uint32_t)sizeof(hdr);
    if (plen > 0 && payload) {
        memcpy(p->tx_buf + p->tx_len, payload, plen);
        p->tx_len += plen;
    }
    return 1;
}

static int tcp_flush_peer(BwPeerConn* p) {
    if (!p || !p->active || p->tcp == BW_INVALID_SOCKET || p->tx_len == 0) return 1;
    int sent = p_send(p->tcp, (const char*)p->tx_buf, (int)p->tx_len, 0);
    if (sent > 0) {
        if ((uint32_t)sent < p->tx_len) {
            memmove(p->tx_buf, p->tx_buf + sent, p->tx_len - (uint32_t)sent);
            p->tx_len -= (uint32_t)sent;
        } else {
            p->tx_len = 0;
        }
        return 1;
    } else if (sent == BW_SOCKET_ERROR) {
        int err = p_WSAGetLastError ? p_WSAGetLastError() : 0;
        if (err != BW_WSAEWOULDBLOCK) {
            return 0; /* Caller routes Host disconnect through on_host_peer_disconnected() */
        }
    }
    return 1;
}

static void udp_send_frame(const BwSockAddrIn* dst, uint8_t kind, uint8_t from_slot,
                           const void* payload, uint16_t plen) {
    if (s_udp_sock == BW_INVALID_SOCKET || !dst || plen > BW_NET_MAX_PAYLOAD) return;
    uint8_t pkt[sizeof(BwNetFrameHdr) + BW_NET_MAX_PAYLOAD];
    BwNetFrameHdr* hdr = (BwNetFrameHdr*)pkt;
    uint8_t slot_idx = (from_slot < BW_NET_SLOTS) ? from_slot : 0u;
    hdr->magic       = BW_NET_MAGIC;
    hdr->ver         = BW_NET_PROTO_VER;
    hdr->kind        = kind;
    hdr->payload_len = plen;
    hdr->seq         = ++s_tx_udp_seq[slot_idx];
    hdr->flags       = (uint16_t)slot_idx;
    hdr->send_ms     = GetTickCount();
    if (plen > 0 && payload) memcpy(pkt + sizeof(BwNetFrameHdr), payload, plen);
    p_sendto(s_udp_sock, (const char*)pkt, (int)(sizeof(BwNetFrameHdr) + plen), 0, dst, (int)sizeof(*dst));
}

static void broadcast_lobby_sync(void) {
    if (s_role != BW_NET_HOST) return;
    uint8_t total = 0;
    for (int i = 0; i < BW_NET_SLOTS; i++) {
        if (s_lobby.slots[i].kind == BW_SLOT_HUMAN || s_lobby.slots[i].kind == BW_SLOT_BOT) total++;
    }
    s_lobby.total_players = total > 0 ? total : 1;
    for (int i = 1; i < BW_NET_SLOTS; i++) {
        if (s_peers[i].active) {
            s_lobby.slots[i].ping_ms = s_peers[i].ping_ms;
            BwNetLobbyState copy = s_lobby;
            copy.local_slot = (uint8_t)i;
            tcp_enqueue_frame(&s_peers[i], BW_NF_LOBBY_SYNC, 0, 0, &copy, (uint16_t)sizeof(copy), 0);
        }
    }
}

static int validate_client_relay_ownership(const uint8_t* pkt, uint32_t sz, uint8_t client_slot) {
    if (!pkt || sz < sizeof(BwNetHeader)) return 0;
    const BwNetHeader* h = (const BwNetHeader*)pkt;
    if (h->type != 0x0bu) return 0;
    if (h->msg_id == 0x48au) {
        if (sz < 17u) return 0;
        const BwPktDamage48a* d = (const BwPktDamage48a*)pkt;
        return (d->attacker == client_slot && h->player_slot < BW_NET_SLOTS) ? 1 : 0;
    }
    if (h->msg_id == 0x490u) {
        return (sz >= 16u && h->player_slot < BW_NET_SLOTS) ? 1 : 0;
    }
    if (h->msg_id == 0x48cu) {
        return (sz >= 14u && (h->player_slot == client_slot || h->player_slot == 0xFFu)) ? 1 : 0;
    }
    return (h->player_slot == client_slot) ? 1 : 0;
}

static void handle_incoming_game_pkt(const uint8_t* pkt, uint32_t sz, uint8_t from_slot, int via_udp) {
    if (!pkt || sz < sizeof(BwNetHeader) || sz > 128u) return;
    const BwNetHeader* h = (const BwNetHeader*)pkt;
    if (h->type != 0x0bu) return;

    if (s_role == BW_NET_HOST && from_slot >= 1 && from_slot < BW_NET_SLOTS) {
        if (!validate_client_relay_ownership(pkt, sz, from_slot)) {
            if (h->msg_id == 0x48au) {
                s_tel.rx_48a_rejected++;
                const BwPktDamage48a* d = (sz >= 17u) ? (const BwPktDamage48a*)pkt : NULL;
                BwCore_Log("[Net] REJECTED client 0x48a from_slot=%u sz=%u victim=%u attacker=%u dmg=%d\n",
                           (unsigned)from_slot, (unsigned)sz,
                           (unsigned)h->player_slot, d ? (unsigned)d->attacker : 255u,
                           d ? (int)d->damage : 0);
            }
            return;
        }
        /* Cache client 0x48f spawn packet */
        if (h->msg_id == 0x48fu && sz >= 32u) {
            memcpy(s_cached_48f[from_slot], pkt, 32u);
            s_has_cached_48f[from_slot] = 1;
        }
        /* Relay to all OTHER connected human clients */
        for (int o = 1; o < BW_NET_SLOTS; o++) {
            if (o == (int)from_slot || !s_peers[o].active) continue;
            if (h->msg_id == 0x486u && sz >= 30u && s_peers[o].udp_ready) {
                udp_send_frame(&s_peers[o].udp_addr, BW_NF_GAME_PKT, from_slot, pkt, (uint16_t)sz);
            } else {
                tcp_enqueue_frame(&s_peers[o], BW_NF_GAME_PKT, from_slot, 0, pkt, (uint16_t)sz,
                                  h->msg_id == 0x486u ? 1 : 0);
            }
        }
    }

    if (h->msg_id == 0x48fu) s_tel.rx_48f++;
    if (h->msg_id == 0x48au) s_tel.rx_48a++;
    if (h->msg_id == 0x486u && sz >= 30u) {
        s_tel.rx_486++;
        if (from_slot < BW_NET_SLOTS) {
            BwSnapInterp* si = &s_interp[from_slot];
            if (si->has_s1) {
                si->s0 = si->s1;
                si->t0_ms = si->t1_ms;
                si->has_s0 = 1;
            }
            memcpy(&si->s1, pkt, sizeof(BwPktTransform486));
            si->t1_ms = GetTickCount();
            si->has_s1 = 1;
        }
    } else if (!via_udp) {
        s_tel.rx_reliable++;
    }

    if (s_game_pkt_cb) {
        s_game_pkt_cb(pkt, sz, (uint32_t)from_slot);
    }
}

static void on_host_peer_disconnected(int slot, const char* reason) {
    if (slot < 1 || slot >= BW_NET_SLOTS) return;
    peer_reset(&s_peers[slot]);
    s_rx_udp_seq[slot] = 0;
    s_has_rx_udp_seq[slot] = 0;
    memset(&s_interp[slot], 0, sizeof(s_interp[slot]));
    s_has_cached_48f[slot] = 0;
    if (s_lobby.slots[slot].kind == BW_SLOT_HUMAN) {
        s_lobby.slots[slot].kind = BW_SLOT_OPEN;
        s_lobby.slots[slot].ready = 0;
        s_lobby.slots[slot].ping_ms = 0;
        snprintf(s_lobby.slots[slot].name, sizeof(s_lobby.slots[slot].name), "OPEN");
    }
    /* Clear disconnected peer's exact player_array_idx bit in VA_MP_READY_EXPECTED */
    uint16_t exp = *(volatile uint16_t*)0x004ef790u;
    if (exp != 0u) {
        uint32_t li = *(volatile uint32_t*)(0x0050a7b0u + (uint32_t)slot * 0x10cu + 4u);
        uint32_t bit = (li < BW_NET_SLOTS) ? li : (uint32_t)slot;
        *(volatile uint16_t*)0x004ef790u = (uint16_t)(exp & ~(1u << bit));
    }
    broadcast_lobby_sync();
    BwCore_Log("[Net] Peer slot %d disconnected (%s).\n", slot, reason ? reason : "unknown");
}

static void process_tcp_frame(BwPeerConn* p, int peer_idx, const BwNetFrameHdr* hdr, const uint8_t* payload) {
    uint32_t now = GetTickCount();
    p->last_rx_ms = now;

    if (hdr->kind == BW_NF_GAME_PKT) {
        if (hdr->payload_len <= 128u) {
            uint8_t fs = (s_role == BW_NET_HOST) ? p->slot : (uint8_t)(hdr->flags & 0xFFu);
            handle_incoming_game_pkt(payload, hdr->payload_len, fs, 0);
        }
        return;
    }
    if (hdr->kind == BW_NF_PING) {
        tcp_enqueue_frame(p, BW_NF_PONG, s_lobby.local_slot, hdr->seq, &hdr->send_ms, 4, 0);
        return;
    }
    if (hdr->kind == BW_NF_PONG && hdr->payload_len == 4) {
        uint32_t orig_ms = 0;
        memcpy(&orig_ms, payload, 4);
        uint32_t rtt = (uint32_t)(now - orig_ms);
        if (rtt > 999u) rtt = 999u;
        p->ping_ms = (uint16_t)rtt;
        return;
    }
    if (hdr->kind == BW_NF_LEAVE) {
        if (s_role == BW_NET_HOST) {
            on_host_peer_disconnected(peer_idx, "leave");
        } else {
            peer_reset(p);
            snprintf(s_status, sizeof(s_status), "HOST DISCONNECTED");
        }
        return;
    }

    if (s_role == BW_NET_HOST) {
        if (hdr->kind == BW_NF_LOBBY_JOIN && hdr->payload_len == sizeof(BwNetJoinPayload)) {
            const BwNetJoinPayload* jp = (const BwNetJoinPayload*)payload;
            s_lobby.slots[peer_idx].kind = BW_SLOT_HUMAN;
            s_lobby.slots[peer_idx].ui_char_id = jp->ui_char_id % 10u;
            s_lobby.slots[peer_idx].ready = 1;
            memcpy(s_lobby.slots[peer_idx].name, jp->name, 16);
            s_lobby.slots[peer_idx].name[15] = '\0';
            if (!s_lobby.slots[peer_idx].name[0]) {
                snprintf(s_lobby.slots[peer_idx].name, 16, "Player %d", peer_idx + 1);
            }
            BwNetAssignPayload ap;
            ap.assigned_slot = (uint8_t)peer_idx;
            ap.pad[0] = ap.pad[1] = ap.pad[2] = 0;
            ap.udp_nonce = p->udp_nonce;
            tcp_enqueue_frame(p, BW_NF_ASSIGN_SLOT, 0, 0, &ap, (uint16_t)sizeof(ap), 0);
            broadcast_lobby_sync();
            BwCore_Log("[Net] Client joined slot %d (%s, char=%u)\n",
                       peer_idx, s_lobby.slots[peer_idx].name, (unsigned)s_lobby.slots[peer_idx].ui_char_id);
        } else if (hdr->kind == BW_NF_LOBBY_READY && hdr->payload_len >= 2) {
            s_lobby.slots[peer_idx].ui_char_id = payload[0] % 10u;
            s_lobby.slots[peer_idx].ready = payload[1] ? 1u : 0u;
            broadcast_lobby_sync();
        }
    } else if (s_role == BW_NET_CLIENT) {
        if (hdr->kind == BW_NF_ASSIGN_SLOT && hdr->payload_len == sizeof(BwNetAssignPayload)) {
            const BwNetAssignPayload* ap = (const BwNetAssignPayload*)payload;
            if (ap->assigned_slot >= 1 && ap->assigned_slot < BW_NET_SLOTS) {
                s_lobby.local_slot = ap->assigned_slot;
                p->udp_nonce = ap->udp_nonce;
                snprintf(s_status, sizeof(s_status), "CONNECTED (SLOT %u) - WAITING FOR HOST", (unsigned)ap->assigned_slot);
                /* Immediately send UDP_HELLO to establish fast channel */
                BwNetUdpHelloPayload hp;
                hp.slot = ap->assigned_slot;
                hp.pad[0] = hp.pad[1] = hp.pad[2] = 0;
                hp.udp_nonce = ap->udp_nonce;
                udp_send_frame(&p->udp_addr, BW_NF_UDP_HELLO, ap->assigned_slot, &hp, (uint16_t)sizeof(hp));
                s_last_udp_hello_ms = now;
            }
        } else if (hdr->kind == BW_NF_LOBBY_SYNC && hdr->payload_len == sizeof(BwNetLobbyState)) {
            uint8_t keep_slot = s_lobby.local_slot;
            memcpy(&s_lobby, payload, sizeof(BwNetLobbyState));
            if (keep_slot >= 1 && keep_slot < BW_NET_SLOTS) s_lobby.local_slot = keep_slot;
            if (s_lobby.arena_idx >= 10u) s_lobby.arena_idx = 0u;
            for (int i = 0; i < BW_NET_SLOTS; i++) s_lobby.slots[i].name[15] = '\0';
        } else if (hdr->kind == BW_NF_LOBBY_START && hdr->payload_len == sizeof(BwNetLobbyState)) {
            uint8_t keep_slot = s_lobby.local_slot;
            memcpy(&s_lobby, payload, sizeof(BwNetLobbyState));
            if (keep_slot >= 1 && keep_slot < BW_NET_SLOTS) s_lobby.local_slot = keep_slot;
            if (s_lobby.arena_idx >= 10u) s_lobby.arena_idx = 0u;
            for (int i = 0; i < BW_NET_SLOTS; i++) s_lobby.slots[i].name[15] = '\0';
            s_lobby.started = 1;
            snprintf(s_status, sizeof(s_status), "MATCH STARTING...");
            BwCore_Log("[Net] Client received LOBBY_START (slot=%u, map=%u, players=%u)\n",
                       (unsigned)s_lobby.local_slot, (unsigned)s_lobby.arena_idx + 1, (unsigned)s_lobby.total_players);
        } else if (hdr->kind == BW_NF_UDP_HELLO) {
            p->udp_ready = 1;
            s_tel.udp_established = 1;
        }
    }
}

static void drain_tcp_peer(BwPeerConn* p, int peer_idx) {
    if (!p || !p->active || p->tcp == BW_INVALID_SOCKET) return;
    for (int iter = 0; iter < 64; iter++) {
        if (p->rx_len < BW_RING_SZ) {
            int got = p_recv(p->tcp, (char*)(p->rx_buf + p->rx_len), (int)(BW_RING_SZ - p->rx_len), 0);
            if (got > 0) {
                p->rx_len += (uint32_t)got;
            } else if (got == 0) {
                if (s_role == BW_NET_HOST) on_host_peer_disconnected(peer_idx, "tcp_eof");
                else { BwCore_Log("[Net] Client TCP disconnected (eof).\n"); peer_reset(p); snprintf(s_status, sizeof(s_status), "DISCONNECTED"); }
                return;
            } else {
                int err = p_WSAGetLastError ? p_WSAGetLastError() : 0;
                if (err != BW_WSAEWOULDBLOCK) {
                    if (s_role == BW_NET_HOST) on_host_peer_disconnected(peer_idx, "tcp_recv_err");
                    else { BwCore_Log("[Net] Client TCP recv error (%d).\n", err); peer_reset(p); snprintf(s_status, sizeof(s_status), "CONNECTION LOST"); }
                    return;
                }
                break;
            }
        }

        /* Parse complete BWNP frames immediately with strict header validation */
        while (p->rx_len >= sizeof(BwNetFrameHdr)) {
            BwNetFrameHdr hdr;
            memcpy(&hdr, p->rx_buf, sizeof(hdr));
            if (hdr.magic != BW_NET_MAGIC || hdr.ver != BW_NET_PROTO_VER || hdr.payload_len > BW_NET_MAX_PAYLOAD) {
                BwCore_Log("[Net] Malformed TCP header from peer %d -> disconnecting.\n", peer_idx);
                if (s_role == BW_NET_HOST) on_host_peer_disconnected(peer_idx, "malformed_hdr");
                else { peer_reset(p); snprintf(s_status, sizeof(s_status), "PROTOCOL ERROR"); }
                return;
            }
            uint32_t total = (uint32_t)sizeof(BwNetFrameHdr) + (uint32_t)hdr.payload_len;
            if (p->rx_len < total) break;
            uint8_t payload[BW_NET_MAX_PAYLOAD];
            if (hdr.payload_len > 0) memcpy(payload, p->rx_buf + sizeof(BwNetFrameHdr), hdr.payload_len);
            if (p->rx_len > total) memmove(p->rx_buf, p->rx_buf + total, p->rx_len - total);
            p->rx_len -= total;
            process_tcp_frame(p, peer_idx, &hdr, payload);
            if (!p->active) return;
        }
    }
}

static void drain_udp(void) {
    if (s_udp_sock == BW_INVALID_SOCKET) return;
    uint8_t buf[sizeof(BwNetFrameHdr) + BW_NET_MAX_PAYLOAD];
    for (int iter = 0; iter < 64; iter++) {
        BwSockAddrIn from;
        int from_len = (int)sizeof(from);
        memset(&from, 0, sizeof(from));
        int got = p_recvfrom(s_udp_sock, (char*)buf, (int)sizeof(buf), 0, &from, &from_len);
        if (got == 0) continue;
        if (got < 0) {
            int err = p_WSAGetLastError ? p_WSAGetLastError() : 0;
            if (err == BW_WSAECONNRESET) continue; /* Ignore Windows ICMP Port Unreachable */
            break;
        }
        if (got < (int)sizeof(BwNetFrameHdr)) continue;
        BwNetFrameHdr hdr;
        memcpy(&hdr, buf, sizeof(hdr));
        if (hdr.magic != BW_NET_MAGIC || hdr.ver != BW_NET_PROTO_VER) continue;
        if ((int)(sizeof(BwNetFrameHdr) + hdr.payload_len) != got) continue;

        const uint8_t* payload = buf + sizeof(BwNetFrameHdr);
        if (s_role == BW_NET_HOST) {
            if (hdr.kind == BW_NF_UDP_HELLO && hdr.payload_len == sizeof(BwNetUdpHelloPayload)) {
                const BwNetUdpHelloPayload* hp = (const BwNetUdpHelloPayload*)payload;
                if (hp->slot >= 1 && hp->slot < BW_NET_SLOTS && s_peers[hp->slot].active &&
                    s_peers[hp->slot].udp_nonce == hp->udp_nonce) {
                    s_peers[hp->slot].udp_addr = from;
                    s_peers[hp->slot].udp_ready = 1;
                    s_tel.udp_established = 1;
                    /* Confirm UDP ready over TCP */
                    tcp_enqueue_frame(&s_peers[hp->slot], BW_NF_UDP_HELLO, 0, 0, NULL, 0, 0);
                    BwCore_Log("[Net] UDP fast channel established for slot %u\n", (unsigned)hp->slot);
                }
                continue;
            }
            if (hdr.kind == BW_NF_GAME_PKT && hdr.payload_len >= 30u && hdr.payload_len <= 128u) {
                /* Receive-side symmetry: strictly 0x486 transforms on UDP */
                if (((const BwNetHeader*)payload)->msg_id != 0x486u) continue;
                /* Authenticate UDP sender strictly by matched sockaddr_in */
                int matched_slot = -1;
                for (int s = 1; s < BW_NET_SLOTS; s++) {
                    if (s_peers[s].active && s_peers[s].udp_ready &&
                        s_peers[s].udp_addr.sin_addr == from.sin_addr &&
                        s_peers[s].udp_addr.sin_port == from.sin_port) {
                        matched_slot = s;
                        break;
                    }
                }
                if (matched_slot < 1) continue;
                s_peers[matched_slot].last_rx_ms = GetTickCount();
                if (s_has_rx_udp_seq[matched_slot] &&
                    (int16_t)(hdr.seq - s_rx_udp_seq[matched_slot]) <= 0) {
                    continue; /* Drop stale/duplicate out-of-order UDP datagram */
                }
                s_rx_udp_seq[matched_slot] = hdr.seq;
                s_has_rx_udp_seq[matched_slot] = 1;
                handle_incoming_game_pkt(payload, hdr.payload_len, (uint8_t)matched_slot, 1);
            }
        } else if (s_role == BW_NET_CLIENT) {
            if (hdr.kind == BW_NF_GAME_PKT && hdr.payload_len >= 30u && hdr.payload_len <= 128u) {
                if (!s_peers[0].active ||
                    from.sin_addr != s_peers[0].udp_addr.sin_addr ||
                    from.sin_port != s_peers[0].udp_addr.sin_port) {
                    continue; /* Authenticate Host UDP sockaddr_in */
                }
                s_peers[0].last_rx_ms = GetTickCount();
                if (((const BwNetHeader*)payload)->msg_id != 0x486u) continue;
                uint8_t fs = (uint8_t)(hdr.flags & 0xFFu);
                if (fs >= BW_NET_SLOTS || fs == s_lobby.local_slot) continue;
                if (s_has_rx_udp_seq[fs] && (int16_t)(hdr.seq - s_rx_udp_seq[fs]) <= 0) {
                    continue;
                }
                s_rx_udp_seq[fs] = hdr.seq;
                s_has_rx_udp_seq[fs] = 1;
                handle_incoming_game_pkt(payload, hdr.payload_len, fs, 1);
            }
        }
    }
}

static void pump_snapshot_interpolation(void) {
    if (*(volatile uint32_t*)0x004f893cu == 0u || !s_game_pkt_cb) return;
    uint32_t now = GetTickCount();
    for (int s = 0; s < BW_NET_SLOTS; s++) {
        if ((uint8_t)s == s_lobby.local_slot) continue;
        if (s_lobby.slots[s].kind != BW_SLOT_HUMAN) continue;
        BwSnapInterp* si = &s_interp[s];
        if (!si->has_s0 || !si->has_s1) continue;
        int32_t span = (int32_t)(si->t1_ms - si->t0_ms);
        if (span <= 0 || span > 500) continue;
        int32_t elapsed = (int32_t)(now - si->t1_ms);
        if (elapsed < 0 || elapsed > 60) continue;
        float alpha = (float)elapsed / (float)span;
        if (alpha < 0.0f) alpha = 0.0f;
        if (alpha > 1.0f) alpha = 1.0f;

        BwPktTransform486 out = si->s1;
        out.pos_x = (int16_t)((float)si->s0.pos_x + ((float)si->s1.pos_x - (float)si->s0.pos_x) * alpha);
        out.pos_y = (int16_t)((float)si->s0.pos_y + ((float)si->s1.pos_y - (float)si->s0.pos_y) * alpha);
        out.pos_z = (int16_t)((float)si->s0.pos_z + ((float)si->s1.pos_z - (float)si->s0.pos_z) * alpha);

        /* Shortest-path normalized MR_QUAT nlerp with zero-norm guard */
        float q0w = (float)si->s0.qw, q0x = (float)si->s0.qx, q0y = (float)si->s0.qy, q0z = (float)si->s0.qz;
        float q1w = (float)si->s1.qw, q1x = (float)si->s1.qx, q1y = (float)si->s1.qy, q1z = (float)si->s1.qz;
        if (q0w * q1w + q0x * q1x + q0y * q1y + q0z * q1z < 0.0f) {
            q1w = -q1w; q1x = -q1x; q1y = -q1y; q1z = -q1z;
        }
        float rw = q0w + (q1w - q0w) * alpha;
        float rx = q0x + (q1x - q0x) * alpha;
        float ry = q0y + (q1y - q0y) * alpha;
        float rz = q0z + (q1z - q0z) * alpha;
        float norm = sqrtf(rw * rw + rx * rx + ry * ry + rz * rz);
        if (norm > 1.0f) {
            float sc = 4096.0f / norm;
            out.qw = (int16_t)(rw * sc);
            out.qx = (int16_t)(rx * sc);
            out.qy = (int16_t)(ry * sc);
            out.qz = (int16_t)(rz * sc);
        }
        s_game_pkt_cb(&out, (uint32_t)sizeof(out), (uint32_t)s);
    }
}

static void reset_session_state(void) {
    close_sock(&s_listen_tcp);
    close_sock(&s_udp_sock);
    close_sock(&s_beacon_tx);
    for (int i = 0; i < BW_NET_SLOTS; i++) peer_reset(&s_peers[i]);
    memset(s_tx_udp_seq, 0, sizeof(s_tx_udp_seq));
    memset(s_rx_udp_seq, 0, sizeof(s_rx_udp_seq));
    memset(s_has_rx_udp_seq, 0, sizeof(s_has_rx_udp_seq));
    memset(s_interp, 0, sizeof(s_interp));
    memset(s_has_cached_48f, 0, sizeof(s_has_cached_48f));
    memset(&s_tel, 0, sizeof(s_tel));
    s_role = BW_NET_NONE;
    s_client_connecting = 0;
    snprintf(s_status, sizeof(s_status), "IDLE");
}

void bw_net_set_game_pkt_cb(BwNetGamePktCb cb) {
    s_game_pkt_cb = cb;
}

int bw_net_start_host(uint16_t port, const BwNetLobbyState* init_lobby) {
    reset_session_state();
    if (!ensure_winsock()) {
        snprintf(s_status, sizeof(s_status), "WINSOCK2 INIT FAILED");
        return 0;
    }
    s_host_port = port ? port : (uint16_t)BW_NET_DEFAULT_PORT;
    if (init_lobby) {
        s_lobby = *init_lobby;
    } else {
        memset(&s_lobby, 0, sizeof(s_lobby));
        s_lobby.frag_limit = 15;
        s_lobby.difficulty = 1;
        s_lobby.slots[0].kind = BW_SLOT_HUMAN;
        snprintf(s_lobby.slots[0].name, 16, "Host");
        for (int i = 1; i < BW_NET_SLOTS; i++) {
            s_lobby.slots[i].kind = BW_SLOT_OPEN;
            snprintf(s_lobby.slots[i].name, 16, "OPEN");
        }
    }
    s_lobby.local_slot = 0;
    s_lobby.host_port  = s_host_port;
    s_lobby.started    = 0;

    /* 1. TCP Listen Socket */
    s_listen_tcp = p_socket(BW_AF_INET, BW_SOCK_STREAM, BW_IPPROTO_TCP);
    if (s_listen_tcp == BW_INVALID_SOCKET) return 0;
    int one = 1;
    p_setsockopt(s_listen_tcp, BW_SOL_SOCKET, BW_SO_REUSEADDR, (const char*)&one, sizeof(one));
    set_nonblocking(s_listen_tcp);

    BwSockAddrIn addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = BW_AF_INET;
    addr.sin_port   = p_htons(s_host_port);
    addr.sin_addr   = 0u; /* INADDR_ANY */
    if (p_bind(s_listen_tcp, &addr, sizeof(addr)) == BW_SOCKET_ERROR ||
        p_listen(s_listen_tcp, 4) == BW_SOCKET_ERROR) {
        reset_session_state();
        snprintf(s_status, sizeof(s_status), "PORT %u IN USE", (unsigned)s_host_port);
        return 0;
    }

    /* 2. UDP Fast-Channel Socket on same port */
    s_udp_sock = p_socket(BW_AF_INET, BW_SOCK_DGRAM, BW_IPPROTO_UDP);
    if (s_udp_sock != BW_INVALID_SOCKET) {
        p_setsockopt(s_udp_sock, BW_SOL_SOCKET, BW_SO_REUSEADDR, (const char*)&one, sizeof(one));
        set_nonblocking(s_udp_sock);
        if (p_bind(s_udp_sock, &addr, sizeof(addr)) == BW_SOCKET_ERROR) {
            close_sock(&s_udp_sock);
        }
    }

    /* 3. UDP LAN Broadcast Beacon Socket */
    s_beacon_tx = p_socket(BW_AF_INET, BW_SOCK_DGRAM, BW_IPPROTO_UDP);
    if (s_beacon_tx != BW_INVALID_SOCKET) {
        p_setsockopt(s_beacon_tx, BW_SOL_SOCKET, BW_SO_BROADCAST, (const char*)&one, sizeof(one));
        set_nonblocking(s_beacon_tx);
    }

    s_role = BW_NET_HOST;
    s_tel.role = BW_NET_HOST;
    s_host_session_id = (GetTickCount() ^ (GetCurrentProcessId() * 2654435761u)) | 1u;
    s_last_beacon_ms = 0;
    snprintf(s_status, sizeof(s_status), "HOSTING ON PORT %u", (unsigned)s_host_port);
    BwCore_Log("[Net] Hosting TCP+UDP on port %u\n", (unsigned)s_host_port);
    return 1;
}

static int client_begin_connect(void) {
    peer_reset(&s_peers[0]);
    BW_SOCKET s = p_socket(BW_AF_INET, BW_SOCK_STREAM, BW_IPPROTO_TCP);
    if (s == BW_INVALID_SOCKET) return 0;
    set_nonblocking(s);
    set_tcp_nodelay(s);

    BwSockAddrIn addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = BW_AF_INET;
    addr.sin_port   = p_htons(s_client_port);
    addr.sin_addr   = p_inet_addr(s_client_ip);
    if (addr.sin_addr == 0xFFFFFFFFu) {
        close_sock(&s);
        snprintf(s_status, sizeof(s_status), "INVALID IP");
        return 0;
    }

    int rc = p_connect(s, &addr, sizeof(addr));
    int err = (rc == BW_SOCKET_ERROR && p_WSAGetLastError) ? p_WSAGetLastError() : 0;
    if (rc == BW_SOCKET_ERROR && err != BW_WSAEWOULDBLOCK && err != BW_WSAEINPROGRESS) {
        close_sock(&s);
        return 0;
    }
    s_peers[0].tcp = s;
    s_peers[0].udp_addr = addr;
    s_peers[0].connect_ms = GetTickCount();
    s_peers[0].last_rx_ms = s_peers[0].connect_ms;
    s_client_connecting = 1;
    snprintf(s_status, sizeof(s_status), "CONNECTING TO %s:%u...", s_client_ip, (unsigned)s_client_port);
    return 1;
}

int bw_net_start_client(const char* ip, uint16_t port, uint8_t ui_char_id, const char* name) {
    reset_session_state();
    if (!ensure_winsock()) {
        snprintf(s_status, sizeof(s_status), "WINSOCK2 INIT FAILED");
        return 0;
    }
    snprintf(s_client_ip, sizeof(s_client_ip), "%s", (ip && ip[0]) ? ip : "127.0.0.1");
    s_client_port = port ? port : (uint16_t)BW_NET_DEFAULT_PORT;
    s_client_char = ui_char_id % 10u;
    snprintf(s_client_name, sizeof(s_client_name), "%s", (name && name[0]) ? name : "Player");
    s_client_start_ms = GetTickCount();
    s_client_retry_ms = s_client_start_ms;

    /* Ephemeral local UDP socket for fast channel */
    s_udp_sock = p_socket(BW_AF_INET, BW_SOCK_DGRAM, BW_IPPROTO_UDP);
    if (s_udp_sock != BW_INVALID_SOCKET) {
        set_nonblocking(s_udp_sock);
        BwSockAddrIn local;
        memset(&local, 0, sizeof(local));
        local.sin_family = BW_AF_INET;
        p_bind(s_udp_sock, &local, sizeof(local));
    }

    s_role = BW_NET_CLIENT;
    s_tel.role = BW_NET_CLIENT;
    s_lobby.local_slot = 1;
    s_lobby.started = 0;
    client_begin_connect();
    BwCore_Log("[Net] Client connecting to %s:%u\n", s_client_ip, (unsigned)s_client_port);
    return 1;
}

int bw_net_start_lan_browser(void) {
    if (s_beacon_rx != BW_INVALID_SOCKET) return 1;
    if (!ensure_winsock()) return 0;
    memset(s_lan_rooms, 0, sizeof(s_lan_rooms));
    memset(s_lan_room_sid, 0, sizeof(s_lan_room_sid));
    s_beacon_rx = p_socket(BW_AF_INET, BW_SOCK_DGRAM, BW_IPPROTO_UDP);
    if (s_beacon_rx == BW_INVALID_SOCKET) return 0;
    int one = 1;
    p_setsockopt(s_beacon_rx, BW_SOL_SOCKET, BW_SO_REUSEADDR, (const char*)&one, sizeof(one));
    set_nonblocking(s_beacon_rx);
    BwSockAddrIn addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = BW_AF_INET;
    addr.sin_port   = p_htons((uint16_t)BW_NET_BEACON_PORT);
    if (p_bind(s_beacon_rx, &addr, sizeof(addr)) == BW_SOCKET_ERROR) {
        close_sock(&s_beacon_rx);
        return 0;
    }
    return 1;
}

void bw_net_stop_lan_browser(void) {
    close_sock(&s_beacon_rx);
}

void bw_net_shutdown(void) {
    /* Notify peers gracefully before closing */
    if (s_role == BW_NET_HOST) {
        for (int i = 1; i < BW_NET_SLOTS; i++) {
            if (s_peers[i].active) {
                tcp_enqueue_frame(&s_peers[i], BW_NF_LEAVE, 0, 0, NULL, 0, 0);
                tcp_flush_peer(&s_peers[i]);
            }
        }
    } else if (s_role == BW_NET_CLIENT && s_peers[0].active) {
        tcp_enqueue_frame(&s_peers[0], BW_NF_LEAVE, s_lobby.local_slot, 0, NULL, 0, 0);
        tcp_flush_peer(&s_peers[0]);
    }
    reset_session_state();
    close_sock(&s_beacon_rx);
    if (s_wsa_started && p_WSACleanup) {
        p_WSACleanup();
        s_wsa_started = 0;
    }
    /* Never call FreeLibrary(s_ws2) inside DllMain! Leave WS2_32.dll loaded cleanly until process exit. */
}

void bw_net_host_update_lobby(const BwNetLobbyState* lobby) {
    if (!lobby || s_role != BW_NET_HOST) return;
    s_lobby.arena_idx  = lobby->arena_idx;
    s_lobby.frag_limit = lobby->frag_limit;
    s_lobby.difficulty = lobby->difficulty;
    s_lobby.slots[0]   = lobby->slots[0];
    for (int i = 1; i < BW_NET_SLOTS; i++) {
        if (s_peers[i].active) continue; /* Don't overwrite connected human */
        s_lobby.slots[i] = lobby->slots[i];
    }
    broadcast_lobby_sync();
}

void bw_net_host_start_match(void) {
    if (s_role != BW_NET_HOST) return;
    s_lobby.started = 1;
    uint8_t total = 0;
    for (int i = 0; i < BW_NET_SLOTS; i++) {
        if (s_lobby.slots[i].kind == BW_SLOT_HUMAN || s_lobby.slots[i].kind == BW_SLOT_BOT) total++;
    }
    s_lobby.total_players = total > 0 ? total : 1;
    uint32_t now = GetTickCount();
    for (int i = 1; i < BW_NET_SLOTS; i++) {
        if (s_peers[i].active) {
            s_peers[i].last_rx_ms = now; /* Reset liveness timer across arena + CD-DA load */
            BwNetLobbyState copy = s_lobby;
            copy.local_slot = (uint8_t)i;
            tcp_enqueue_frame(&s_peers[i], BW_NF_LOBBY_START, 0, 0, &copy, (uint16_t)sizeof(copy), 0);
            tcp_flush_peer(&s_peers[i]);
        }
    }
    BwCore_Log("[Net] Host broadcast LOBBY_START (map=%u, players=%u, frags=%u)\n",
               (unsigned)s_lobby.arena_idx + 1, (unsigned)s_lobby.total_players, (unsigned)s_lobby.frag_limit);
}

void bw_net_client_send_ready(uint8_t ui_char_id, uint8_t ready) {
    if (s_role != BW_NET_CLIENT || !s_peers[0].active) return;
    uint8_t pl[2] = { (uint8_t)(ui_char_id % 10u), ready ? 1u : 0u };
    tcp_enqueue_frame(&s_peers[0], BW_NF_LOBBY_READY, s_lobby.local_slot, 0, pl, 2, 0);
}

void bw_net_send_game_pkt(const void* buf, uint32_t size, uint8_t from_slot) {
    if (!buf || size < sizeof(BwNetHeader) || size > 128u || s_role == BW_NET_NONE) return;
    const BwNetHeader* h = (const BwNetHeader*)buf;
    int is_fast_486 = (h->msg_id == 0x486u && size >= 30u) ? 1 : 0;

    if (is_fast_486) s_tel.tx_486++;
    else             s_tel.tx_reliable++;
    if (h->msg_id == 0x48au) s_tel.tx_48a++;

    if (s_role == BW_NET_HOST) {
        if (h->msg_id == 0x48fu && size >= 32u && from_slot < BW_NET_SLOTS) {
            memcpy(s_cached_48f[from_slot], buf, 32u);
            s_has_cached_48f[from_slot] = 1;
        }
        for (int i = 1; i < BW_NET_SLOTS; i++) {
            if (!s_peers[i].active) continue;
            if (is_fast_486 && s_peers[i].udp_ready) {
                udp_send_frame(&s_peers[i].udp_addr, BW_NF_GAME_PKT, from_slot, buf, (uint16_t)size);
            } else {
                tcp_enqueue_frame(&s_peers[i], BW_NF_GAME_PKT, from_slot, 0, buf, (uint16_t)size, is_fast_486);
                if (!is_fast_486) tcp_flush_peer(&s_peers[i]);
            }
        }
    } else if (s_role == BW_NET_CLIENT && s_peers[0].active) {
        if (is_fast_486 && s_peers[0].udp_ready) {
            udp_send_frame(&s_peers[0].udp_addr, BW_NF_GAME_PKT, from_slot, buf, (uint16_t)size);
        } else {
            tcp_enqueue_frame(&s_peers[0], BW_NF_GAME_PKT, from_slot, 0, buf, (uint16_t)size, is_fast_486);
            if (!is_fast_486) tcp_flush_peer(&s_peers[0]);
        }
    }
}

static void poll_lan_browser(uint32_t now) {
    if (s_beacon_rx == BW_INVALID_SOCKET) return;
    BwNetBeaconPkt bp;
    for (int iter = 0; iter < 16; iter++) {
        BwSockAddrIn from;
        int flen = (int)sizeof(from);
        int got = p_recvfrom(s_beacon_rx, (char*)&bp, (int)sizeof(bp), 0, &from, &flen);
        if (got != (int)sizeof(bp)) break;
        if (bp.magic != BW_NET_BEACON_MAGIC || bp.ver != BW_NET_PROTO_VER) continue;
        bp.room_name[23] = '\0';
        uint32_t ipn = from.sin_addr;
        char ipstr[32];
        snprintf(ipstr, sizeof(ipstr), "%u.%u.%u.%u",
                 (unsigned)(ipn & 0xFFu), (unsigned)((ipn >> 8) & 0xFFu),
                 (unsigned)((ipn >> 16) & 0xFFu), (unsigned)((ipn >> 24) & 0xFFu));
        int slot = -1;
        int is_loopback = (strcmp(ipstr, "127.0.0.1") == 0) ? 1 : 0;
        for (int i = 0; i < BW_NET_MAX_ROOMS; i++) {
            if (s_lan_rooms[i].active) {
                if ((bp.session_id != 0u && s_lan_room_sid[i] == bp.session_id) ||
                    (strcmp(s_lan_rooms[i].ip, ipstr) == 0 && s_lan_rooms[i].port == bp.tcp_port)) {
                    slot = i; break;
                }
            }
            if (!s_lan_rooms[i].active && slot < 0) slot = i;
        }
        if (slot >= 0) {
            /* If we already have a loopback entry for this same host session_id, keep 127.0.0.1 */
            int keep_existing_ip = (s_lan_rooms[slot].active &&
                                    bp.session_id != 0u && s_lan_room_sid[slot] == bp.session_id &&
                                    strcmp(s_lan_rooms[slot].ip, "127.0.0.1") == 0 && !is_loopback);
            s_lan_rooms[slot].active       = 1;
            s_lan_rooms[slot].last_seen_ms = now;
            s_lan_room_sid[slot]           = bp.session_id;
            if (!keep_existing_ip) {
                snprintf(s_lan_rooms[slot].ip, sizeof(s_lan_rooms[slot].ip), "%s", ipstr);
            }
            s_lan_rooms[slot].port         = bp.tcp_port;
            s_lan_rooms[slot].arena_idx    = bp.arena_idx;
            s_lan_rooms[slot].cur_players  = bp.cur_players;
            s_lan_rooms[slot].max_players  = bp.max_players;
            s_lan_rooms[slot].frag_limit   = bp.frag_limit;
            snprintf(s_lan_rooms[slot].room_name, sizeof(s_lan_rooms[slot].room_name), "%s", bp.room_name);
        }
    }
    for (int i = 0; i < BW_NET_MAX_ROOMS; i++) {
        if (s_lan_rooms[i].active && (uint32_t)(now - s_lan_rooms[i].last_seen_ms) >= 4000u) {
            s_lan_rooms[i].active = 0;
        }
    }
}

void bw_net_poll(void) {
    uint32_t now = GetTickCount();
    poll_lan_browser(now);
    if (s_role == BW_NET_NONE) return;

    if (s_role == BW_NET_HOST) {
        /* 1. Accept incoming human clients into OPEN slots */
        if (s_listen_tcp != BW_INVALID_SOCKET && !s_lobby.started) {
            for (int iter = 0; iter < 4; iter++) {
                BwSockAddrIn caddr;
                int clen = (int)sizeof(caddr);
                BW_SOCKET cs = p_accept(s_listen_tcp, &caddr, &clen);
                if (cs == BW_INVALID_SOCKET) break;
                int free_slot = -1;
                for (int s = 1; s < BW_NET_SLOTS; s++) {
                    if (!s_peers[s].active && s_lobby.slots[s].kind == BW_SLOT_OPEN) {
                        free_slot = s; break;
                    }
                }
                if (free_slot < 0) {
                    close_sock(&cs);
                    continue;
                }
                set_nonblocking(cs);
                set_tcp_nodelay(cs);
                peer_reset(&s_peers[free_slot]);
                s_peers[free_slot].active     = 1;
                s_peers[free_slot].slot       = (uint8_t)free_slot;
                s_peers[free_slot].tcp        = cs;
                s_peers[free_slot].udp_nonce  = (now ^ (0x9E3779B9u * (uint32_t)free_slot)) | 1u;
                s_peers[free_slot].connect_ms = now;
                s_peers[free_slot].last_rx_ms = now;
                s_tel.tcp_connected = 1;
                BwCore_Log("[Net] Accepted TCP client into slot %d\n", free_slot);
            }
        }

        /* 2. Periodic UDP LAN & Localhost discovery beacon (every 1000 ms while in lobby) */
        if (!s_lobby.started && s_beacon_tx != BW_INVALID_SOCKET &&
            (s_last_beacon_ms == 0 || (uint32_t)(now - s_last_beacon_ms) >= 1000u)) {
            s_last_beacon_ms = now;
            BwNetBeaconPkt bp;
            memset(&bp, 0, sizeof(bp));
            bp.magic       = BW_NET_BEACON_MAGIC;
            bp.ver         = BW_NET_PROTO_VER;
            bp.arena_idx   = s_lobby.arena_idx;
            bp.frag_limit  = s_lobby.frag_limit;
            bp.tcp_port    = s_host_port;
            bp.max_players = BW_NET_SLOTS;
            for (int i = 0; i < BW_NET_SLOTS; i++) {
                if (s_lobby.slots[i].kind == BW_SLOT_HUMAN || s_lobby.slots[i].kind == BW_SLOT_BOT) bp.cur_players++;
            }
            snprintf(bp.room_name, sizeof(bp.room_name), "%s's Arena", s_lobby.slots[0].name);
            bp.session_id = s_host_session_id;
            BwSockAddrIn dst;
            memset(&dst, 0, sizeof(dst));
            dst.sin_family = BW_AF_INET;
            dst.sin_port   = p_htons((uint16_t)BW_NET_BEACON_PORT);
            dst.sin_addr   = 0xFFFFFFFFu; /* 255.255.255.255 */
            p_sendto(s_beacon_tx, (const char*)&bp, sizeof(bp), 0, &dst, sizeof(dst));
            dst.sin_addr   = p_inet_addr("127.0.0.1");
            p_sendto(s_beacon_tx, (const char*)&bp, sizeof(bp), 0, &dst, sizeof(dst));
        }

        /* 3. Drain TCP + ping + flush for all connected peers */
        int any_conn = 0;
        for (int s = 1; s < BW_NET_SLOTS; s++) {
            if (!s_peers[s].active) continue;
            any_conn = 1;
            drain_tcp_peer(&s_peers[s], s);
            if (!s_peers[s].active) continue;
            if ((uint32_t)(now - s_peers[s].last_ping_ms) >= 1000u) {
                s_peers[s].last_ping_ms = now;
                tcp_enqueue_frame(&s_peers[s], BW_NF_PING, 0, 0, NULL, 0, 0);
            }
            /* Skip silence timeout on local loopback (127.0.0.1 delivers immediate tcp_eof on exit);
             * use a generous 60s timeout for LAN/Internet peers across slow loads or window drags. */
            int is_loopback_peer = (s_peers[s].udp_ready && s_peers[s].udp_addr.sin_addr == p_inet_addr("127.0.0.1"));
            if (!is_loopback_peer && (uint32_t)(now - s_peers[s].last_rx_ms) >= 60000u) {
                on_host_peer_disconnected(s, "timeout_60s");
                continue;
            }
            if (!tcp_flush_peer(&s_peers[s])) {
                on_host_peer_disconnected(s, "tcp_flush_err");
                continue;
            }
        }
        if (any_conn) s_tel.tcp_connected = 1;
    } else if (s_role == BW_NET_CLIENT) {
        /* 1. Handle non-blocking TCP connect() completion or retry every 250 ms */
        if (s_client_connecting && s_peers[0].tcp != BW_INVALID_SOCKET) {
            BwFdSet wfds, efds;
            wfds.fd_count = 1; wfds.fd_array[0] = s_peers[0].tcp;
            efds.fd_count = 1; efds.fd_array[0] = s_peers[0].tcp;
            BwTimeVal tv = { 0, 0 };
            int r = p_select(0, NULL, &wfds, &efds, &tv);
            if (r > 0) {
                int so_err = 0, elen = (int)sizeof(so_err);
                if (p_getsockopt) p_getsockopt(s_peers[0].tcp, BW_SOL_SOCKET, BW_SO_ERROR, (char*)&so_err, &elen);
                if (efds.fd_count > 0 || so_err != 0) {
                    peer_reset(&s_peers[0]);
                    s_client_connecting = 0;
                    s_client_retry_ms = now;
                } else {
                    s_client_connecting = 0;
                    s_peers[0].active = 1;
                    s_peers[0].last_rx_ms = now;
                    s_tel.tcp_connected = 1;
                    BwNetJoinPayload jp;
                    memset(&jp, 0, sizeof(jp));
                    jp.ui_char_id = s_client_char;
                    snprintf(jp.name, sizeof(jp.name), "%s", s_client_name);
                    tcp_enqueue_frame(&s_peers[0], BW_NF_LOBBY_JOIN, 0, 0, &jp, (uint16_t)sizeof(jp), 0);
                    tcp_flush_peer(&s_peers[0]);
                    snprintf(s_status, sizeof(s_status), "CONNECTED - JOINING TABLE...");
                    BwCore_Log("[Net] Client TCP connected to %s:%u\n", s_client_ip, (unsigned)s_client_port);
                }
            }
        } else if (!s_peers[0].active && !s_lobby.started) {
            if ((uint32_t)(now - s_client_retry_ms) >= 250u && (uint32_t)(now - s_client_start_ms) < 15000u) {
                s_client_retry_ms = now;
                client_begin_connect();
            }
        }

        if (s_peers[0].active) {
            drain_tcp_peer(&s_peers[0], 0);
            if (s_peers[0].active) {
                if (!s_peers[0].udp_ready && s_peers[0].udp_nonce != 0u &&
                    (uint32_t)(now - s_last_udp_hello_ms) >= 350u &&
                    (uint32_t)(now - s_peers[0].connect_ms) < 5000u) {
                    s_last_udp_hello_ms = now;
                    BwNetUdpHelloPayload hp;
                    hp.slot = s_lobby.local_slot;
                    hp.pad[0] = hp.pad[1] = hp.pad[2] = 0;
                    hp.udp_nonce = s_peers[0].udp_nonce;
                    udp_send_frame(&s_peers[0].udp_addr, BW_NF_UDP_HELLO, s_lobby.local_slot, &hp, (uint16_t)sizeof(hp));
                }
                if ((uint32_t)(now - s_peers[0].last_ping_ms) >= 1000u) {
                    s_peers[0].last_ping_ms = now;
                    tcp_enqueue_frame(&s_peers[0], BW_NF_PING, s_lobby.local_slot, 0, NULL, 0, 0);
                }
                tcp_flush_peer(&s_peers[0]);
            }
        }
    }

    drain_udp();
    pump_snapshot_interpolation();
}

BwNetRole bw_net_get_role(void) { return s_role; }
int bw_net_is_active(void) { return s_role != BW_NET_NONE ? 1 : 0; }
int bw_net_is_connected(void) {
    if (s_role == BW_NET_CLIENT) return s_peers[0].active ? 1 : 0;
    if (s_role == BW_NET_HOST) {
        for (int i = 1; i < BW_NET_SLOTS; i++) if (s_peers[i].active) return 1;
    }
    return 0;
}
int bw_net_match_started(void) { return s_lobby.started ? 1 : 0; }
uint8_t bw_net_get_local_slot(void) { return s_lobby.local_slot; }
uint16_t bw_net_get_host_port(void) { return s_host_port; }
const char* bw_net_get_status_text(void) { return s_status; }
const BwNetLobbyState* bw_net_get_lobby(void) { return &s_lobby; }

int bw_net_get_lan_rooms(BwNetLanRoom* out_rooms, int max_rooms) {
    int n = 0;
    for (int i = 0; i < BW_NET_MAX_ROOMS && n < max_rooms; i++) {
        if (s_lan_rooms[i].active) {
            if (out_rooms) out_rooms[n] = s_lan_rooms[i];
            n++;
        }
    }
    return n;
}

void bw_net_get_telemetry(BwNetTelemetry* out_tel) {
    if (out_tel) *out_tel = s_tel;
}
