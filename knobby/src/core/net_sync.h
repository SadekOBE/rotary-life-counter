#ifndef _NET_SYNC_H
#define _NET_SYNC_H

#include <stdbool.h>
#include <stdint.h>

/* Table Sync v2: mirrors the full game state between Knobby devices over
   ESP-NOW (life totals, counters, commander & partner commander damage,
   turn tracking, chess/Blitz clocks, synchronized roulette, seat claims,
   player names, commander names, and on-the-fly JPEG commander art relay). */

#define NET_SYNC_MAX_PLAYERS 6   /* == MAX_DISPLAY_PLAYERS */
#define NET_SYNC_MAX_SOURCES 6   /* == MAX_GAME_PLAYERS    */
#define NET_SYNC_NAME_LEN    16  /* == sizeof(player_names[0]) */
#define NET_SYNC_CMDR_LEN    28  /* == COMMANDER_NAME_LEN */
#define NET_SYNC_ART_CHUNK   192 /* bytes per ESP-NOW JPEG chunk */

#define NET_SYNC_ELIM        0x01 /* eliminated flag bits */
#define NET_SYNC_ELIM_MANUAL 0x02
#define NET_SYNC_MATCH_STARTED_BIT 0x80u /* high bit of day_night: Host started match */

typedef struct __attribute__((packed)) {
    uint16_t version;                          /* per-player Lamport version */
    int16_t  life;
    int16_t  counters[4];                      /* == COUNTER_TYPE_COUNT */
    uint8_t  cmd_damage[NET_SYNC_MAX_SOURCES]; /* column of cmd_damage_totals */
    uint8_t  eliminated;                       /* NET_SYNC_ELIM* bits */
    uint8_t  reserved;                         /* keeps u16 fields even-aligned */
} net_sync_player_t;

typedef struct __attribute__((packed)) {
    uint16_t epoch;
    int8_t   monarch;           /* -1 = none, 0..5 */
    int8_t   initiative;        /* -1 = none, 0..5 */
    uint8_t  day_night;         /* 0=none, 1=day, 2=night */
    uint8_t  player_count;      /* 2..6 */
    int8_t   match_winner;      /* -1 = none, 0..5 */
    uint8_t  seat_claims;       /* bitmask (1<<seat) of claimed seats */
    uint16_t turn_version;      /* Lamport version for turn + clock state */
    int8_t   turn_active;       /* 0..5 */
    int8_t   turn_starting;     /* 0..5 */
    uint16_t turn_number;       /* 1.. */
    uint8_t  chess_mode;        /* chess_timer_mode_t */
    int8_t   chess_active;      /* 0..5 */
    uint8_t  chess_running;     /* 0/1 */
    uint8_t  roulette_seq;      /* increments on each host roulette roll */
    int8_t   roulette_target;   /* 0..5 */
    uint8_t  reserved_flags;    /* starting_life (1..255, 0 = unspecified) */
    int32_t  chess_ms[NET_SYNC_MAX_PLAYERS];
    uint8_t  blitz_hg[NET_SYNC_MAX_PLAYERS];
    net_sync_player_t players[NET_SYNC_MAX_PLAYERS];
    uint8_t  partner_cmd_damage[NET_SYNC_MAX_SOURCES][NET_SYNC_MAX_PLAYERS];
} net_sync_state_t;

typedef struct __attribute__((packed)) {
    uint16_t version;
    char names[NET_SYNC_MAX_SOURCES][NET_SYNC_NAME_LEN];
} net_sync_names_t;

typedef struct __attribute__((packed)) {
    uint16_t version;
    uint8_t  colors[NET_SYNC_MAX_PLAYERS];
    uint8_t  borrowed_mask; /* bit (1<<seat) set when seat is borrowing a deck */
    char     commanders[NET_SYNC_MAX_PLAYERS][NET_SYNC_CMDR_LEN];
} net_sync_commanders_t;

typedef struct __attribute__((packed)) {
    uint8_t  seat;
    uint8_t  reserved;
    uint16_t reserved2;
    uint32_t art_hash;
    char     card_name[NET_SYNC_CMDR_LEN];
} net_sync_art_req_t;

typedef struct __attribute__((packed)) {
    uint8_t  seat;
    uint8_t  data_len;
    uint16_t chunk_idx;
    uint16_t total_chunks;
    uint16_t reserved;
    uint32_t art_hash;
    uint32_t total_bytes;
    uint8_t  data[NET_SYNC_ART_CHUNK];
} net_sync_art_chunk_t;

/* Implemented in game.c */
void net_sync_fill_state(net_sync_state_t *out);
void net_sync_apply_state(const net_sync_state_t *in, int wins_ties);
void net_sync_fill_names(net_sync_names_t *out);
void net_sync_apply_names(const net_sync_names_t *in, int wins_ties);
void net_sync_commit_names(void);   /* rename hook: bump + broadcast */
void net_sync_begin_game(void);     /* host: new epoch, fresh versions */
void net_sync_reset_versions(void); /* joiner: forget all, adopt the table */
bool net_sync_host_match_started(void);

/* Implemented in profiles.c */
void net_sync_fill_commanders(net_sync_commanders_t *out);
void net_sync_apply_commanders(const net_sync_commanders_t *in, int wins_ties);
void net_sync_commit_commanders(void);

typedef enum {
    NET_SYNC_OFF = 0,
    NET_SYNC_JOINING,  /* listening for an invite */
    NET_SYNC_HOSTING,  /* in game, invite window still open */
    NET_SYNC_IN_GAME,
} net_sync_status_t;

/* Radio bridges: knobby_net.cpp on firmware, sim_stubs.c in the sim. */
void    net_sync_send_state(void);
void    net_sync_send_names(void);
void    net_sync_send_commanders(void);
void    net_sync_send_reply(void);
void    net_sync_request_art(int seat, const char *card_name);
int     net_sync_start_game(void);
int     net_sync_join_game(void);
void    net_sync_leave_game(void);
int      net_sync_status(void);     /* net_sync_status_t */
int      net_sync_code(void);       /* 4-digit game code, -1 when no session */
uint32_t net_sync_session_id(void); /* full 32-bit session ID, 0 when off */
bool     net_sync_is_host(void);
int     net_sync_get_local_seat(void);
void    net_sync_set_local_seat(int seat);
uint8_t net_sync_get_seat_claims(void);
void    net_sync_merge_seat_claims(uint8_t mask);

#endif
