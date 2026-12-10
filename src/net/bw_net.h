#ifndef BW_NET_H
#define BW_NET_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BW_NET_MAGIC        0x504E5742u /* "BWNP" */
#define BW_NET_BEACON_MAGIC 0x4E4C5742u /* "BWLN" */
#define BW_NET_PROTO_VER    1u
#define BW_NET_MAX_PAYLOAD  256u
#define BW_NET_DEFAULT_PORT 27960u
#define BW_NET_BEACON_PORT  27961u
#define BW_NET_MAX_ROOMS    8
#define BW_NET_SLOTS        4

typedef enum BwNetRole {
    BW_NET_NONE   = 0,
    BW_NET_HOST   = 1,
    BW_NET_CLIENT = 2
} BwNetRole;

typedef enum BwSlotKind {
    BW_SLOT_OPEN   = 0,
    BW_SLOT_HUMAN  = 1,
    BW_SLOT_BOT    = 2,
    BW_SLOT_CLOSED = 3
} BwSlotKind;

typedef struct BwNetLobbySlot {
    uint8_t  kind;         /* BwSlotKind */
    uint8_t  ui_char_id;   /* 0..9 */
    uint8_t  ready;        /* 0 or 1 */
    uint8_t  bot_char_pick;/* 0 = RANDOM, 1..10 = fixed char */
    uint16_t ping_ms;
    uint16_t pad;
    char     name[16];
} BwNetLobbySlot;

typedef struct BwNetLobbyState {
    uint8_t        arena_idx;   /* 0..6 (MPLAYER1..7) */
    uint8_t        frag_limit;  /* 5..50 */
    uint8_t        difficulty;  /* 0..2 */
    uint8_t        started;     /* 1 = Host triggered START MATCH */
    uint8_t        local_slot;  /* 0 for Host, 1..3 for Client */
    uint8_t        total_players;
    uint16_t       host_port;
    BwNetLobbySlot slots[BW_NET_SLOTS];
} BwNetLobbyState;

typedef struct BwNetLanRoom {
    int32_t  active;
    uint32_t last_seen_ms;
    char     ip[32];
    uint16_t port;
    uint8_t  arena_idx;
    uint8_t  cur_players;
    uint8_t  max_players;
    uint8_t  frag_limit;
    char     room_name[24];
} BwNetLanRoom;

typedef struct BwNetTelemetry {
    int32_t  role;               /* 0=offline, 1=host, 2=client */
    int32_t  tcp_connected;      /* >=1 peer connected (host) or connected to host (client) */
    int32_t  udp_established;    /* >=1 peer UDP hello confirmed */
    uint32_t rx_48f;
    uint32_t rx_486;
    uint32_t tx_486;
    uint32_t tx_48a;
    uint32_t rx_48a;
    uint32_t rx_48a_rejected;
    uint32_t tx_reliable;
    uint32_t rx_reliable;
} BwNetTelemetry;

/* Callback invoked on main thread when a validated BW.EXE 0x0b game packet arrives */
typedef void (*BwNetGamePktCb)(const void* pkt, uint32_t size, uint32_t from_slot);

/* Lifecycle (all lazy-loaded outside DllMain) */
void bw_net_set_game_pkt_cb(BwNetGamePktCb cb);
int  bw_net_start_host(uint16_t port, const BwNetLobbyState* init_lobby);
int  bw_net_start_client(const char* ip, uint16_t port, uint8_t ui_char_id, const char* name);
int  bw_net_start_lan_browser(void);
void bw_net_stop_lan_browser(void);
void bw_net_shutdown(void); /* Safe outside DllMain */

/* Main-thread non-blocking pump (called from Hub loop & MNReceivePoll) */
void bw_net_poll(void);

/* Lobby & Match Control */
void bw_net_host_update_lobby(const BwNetLobbyState* lobby);
void bw_net_host_start_match(void);
void bw_net_client_send_ready(uint8_t ui_char_id, uint8_t ready);

/* Gameplay Packet Send (routes 0x486 -> UDP with 1.5s TCP fallback; all other opcodes -> TCP_NODELAY) */
void bw_net_send_game_pkt(const void* buf, uint32_t size, uint8_t from_slot);

/* Queries */
BwNetRole              bw_net_get_role(void);
int                    bw_net_is_active(void);
int                    bw_net_is_connected(void);
int                    bw_net_match_started(void);
uint8_t                bw_net_get_local_slot(void);
uint16_t               bw_net_get_host_port(void);
const char*            bw_net_get_status_text(void);
const BwNetLobbyState* bw_net_get_lobby(void);
int                    bw_net_get_lan_rooms(BwNetLanRoom* out_rooms, int max_rooms);
void                   bw_net_get_telemetry(BwNetTelemetry* out_tel);

#ifdef __cplusplus
}
#endif

#endif /* BW_NET_H */
