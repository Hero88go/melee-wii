/* slippi_online/so_netplay.h
 * Peer-to-peer netplay: Slippi Dolphin's SlippiNetplayClient (Ishiiruka
 * v3.7.0) in C, so the Wii speaks exactly what a PC running Slippi expects.
 *
 * Wire format (SFML packets: big-endian, a u8 message id first):
 *   0x80 pad          s32 frame, u8 player, s32 checksum frame, u32 checksum,
 *                     then 9-byte pads newest first   unsequenced, channel 1
 *                     (8 input bytes, then the RNG bits)
 *   0x81 pad ack      s32 frame, u8 player            unsequenced, channel 2
 *   0x82 selections   u8 char, u8 color, u8 char selected, u8 player,
 *                     u16 stage, u8 stage selected, u32 rng offset, u8 team,
 *                     u8 alt stage mode                reliable, channel 0
 *   0x83 connection selected                           reliable, channel 0
 *   0x84 chat         s32 message id, u8 player        reliable, channel 0
 *   0x85 game prep step, 0x86 synced game state        reliable, channel 0
 *   0x87 pad suggestion (a PC's mid-frame hint)  ignored
 *   0x88 player drop  u8 sender, u8 dropped, s32 last frame, u8 count,
 *                     count 9-byte pads newest first  reliable, channel 0
 *
 * Every peer connects to every other peer at the same time (that is what
 * hole-punches the NATs), so a peer can end up with two connections to one
 * opponent; the lower player index keeps one and closes the rest, as Dolphin
 * does.
 *
 * Not thread-safe: the client calls everything under its lock. Sends are
 * flushed at once, so a pad goes out as soon as the game hands it over.
 */
#ifndef SO_NETPLAY_H
#define SO_NETPLAY_H

#include "global.h"
#include "so_mu_wire.h"
#include "so_mm.h"
#include "so_pads.h"

#define SO_REMOTE_MAX 3

typedef enum {
	SO_NP_IDLE,
	SO_NP_CONNECTING,
	SO_NP_CONNECTED,
	SO_NP_FAILED,	/* could not reach every opponent within 8 s */
	SO_NP_DISCONNECTED,
} SoNpStatus;

/* Dolphin's SlippiDisconnectReason, carried in the ENet disconnect data. */
enum {
	SO_DISCONNECT_UNSPECIFIED = 0,
	SO_DISCONNECT_POOR_PERFORMANCE = 1,
};

typedef struct {
	u8 player_idx;
	u8 character_id;
	u8 character_color;
	u8 team_id;
	u8 is_character_selected;
	u16 stage_id;
	u8 is_stage_selected;
	u8 alt_stage_mode;
	u32 rng_offset;
} SoSelections;

typedef struct {
	u8 step_idx;
	u8 char_selection;
	u8 char_color_selection;
	u8 stage_selections[2];
} SoGamePrepStep;

typedef struct {
	char match_id[96];
	u32 game_index;
	u32 tiebreak_index;
	u32 seconds_remaining;
	u8 stocks_remaining[4];
	u16 current_health[4];
} SoSyncedState;

typedef struct {
	u32 pad_packets_sent, pad_packets_received, pad_packets_stale, pad_packets_bad;
	u32 acks_sent, acks_received;
	u32 resends;	/* pad packets sent without a new pad */
	u32 suggestions_ignored;	/* 3.7.0 input suggestions (0x87) */
	u32 suggestions_sent;	/* this Wii's own (Early inputs), as 3.7.0's mid inputs */
	u32 early_sent;	/* as Melee Unlocked's early inputs (0xE1) */
	u32 test_dropped;
	u32 pad_copies_sent;	/* second copies of pad packets */
} SoNpStats;

int so_np_init(void);

/* Connects to the opponents of `match` from local UDP port `port`
 * (config: packet logging and the test drop rate). */
int so_np_start(const SoMatchResult *match, u16 port, const SoConfig *config);
/* Services ENet (never blocks). */
void so_np_poll(void);
/* How long the network thread may sleep before so_np_poll() has timed work
 * (a held ack), capped at `idle_us`. */
u32 so_np_wait_hint_us(u32 idle_us);
/* Disconnects (without waiting) and frees the socket. */
void so_np_stop(void);

SoNpStatus so_np_status(void);
u8 so_np_remote_count(void);
u8 so_np_local_player_idx(void);
int so_np_is_decider(void);
/* Remote index (0..count-1) <-> player index (0..3). */
u8 so_np_remote_player_idx(int remote);
int so_np_player_active(u8 player_idx);
u32 so_np_disconnect_reason(void);

/* ---- game ---------------------------------------------------------------- */

/* Resets per-game state before a game starts (StartSlippiGame). */
void so_np_start_game(void);
/* 1: every opponent runs mainline Slippi Dolphin (4.0); 0: Ishiiruka (3.x), Melee Unlocked, another Wii, or a mix.
 * Mainline's newer ENet asks for packets of at most 1392 bytes, Ishiiruka's (and ours) of 1400. */
int so_np_opponents_mainline(void);

/* Queues our pad (NULL: resend what is not yet acked) and sends every
 * un-acked pad to each opponent (SendSlippiPad). */
void so_np_send_pad(const SoLocalPad *pad);
/* The same in two steps, so several pads leave in one packet: queue each
 * (NULL counts a resend; no network traffic), then send everything not yet
 * acked once. */
void so_np_queue_pad(const SoLocalPad *pad);
void so_np_send_pads(void);

/* Lockstep access to an opponent's pads. */
int so_np_remote_pad(int remote, s32 frame, u8 *out);
s32 so_np_remote_head_frame(int remote);
s32 so_np_remote_arrival(int remote, u32 *us);
void so_np_log_arrivals(void);	/* at a game's end: the opponents' inputs that were lost on the way or late */
void so_np_remote_checksum(int remote, s32 *frame, u32 *checksum);

/* How far we run ahead of the slowest opponent (CalcTimeOffsetUs). */
s32 so_np_time_offset_us(void);
s32 so_np_recent_offset_us(void);
u32 so_np_ping_us(int remote);
/* The round trip (ms) as ENet has measured it since connecting, before and
 * between games: the median of its newest readings, the slowest opponent's;
 * `samples` (optional): how many readings, 0 for none yet */
u32 so_np_connect_ping_ms(int *samples);
/* The highest of the opponents' round trips (any context: just reads) */
u32 so_np_max_ping_us(void);
/* Average ping over the samples since the last call, in microseconds. */
u32 so_np_take_avg_ping_us(void);

/* ---- menus --------------------------------------------------------------- */

void so_np_set_selections(const SoSelections *s);
const SoSelections *so_np_local_selections(void);
const SoSelections *so_np_remote_selections(int remote);

void so_np_send_chat(int message_id);
/* Returns the last chat message received (0: none) and clears it. */
int so_np_take_chat(u8 *player_idx);
/* A Melee Unlocked chat line (YouGame matches), oldest first: 1 with it, else 0. */
int so_np_take_mu_chat(SoMuChat *out, u8 *player_idx);

void so_np_send_connection_selected(void);
int so_np_connection_selected(void);

void so_np_send_game_prep_step(const SoGamePrepStep *s);
int so_np_game_prep_results(u8 step_idx, SoGamePrepStep *out);
void so_np_send_synced_state(const SoSyncedState *s);
const SoSyncedState *so_np_remote_synced_state(int remote);

/* Disconnects every opponent and tells them why. */
void so_np_force_disconnect(u32 reason);
/* Drops one opponent (a 7 s stall on them): the others are told, and the
 * game goes on without them (3.7.0's ForceDisconnectPlayer) */
void so_np_force_disconnect_player(u8 player_idx);
/* The frame a dropped opponent's fighter despawns on, 0 while they play or
 * until the reports about them are in (3.7.0) */
s32 so_np_despawn_frame(int remote);
/* Repeats each settled dropped opponent's last input up to `frame` */
void so_np_fill_dropped(s32 frame);

void so_np_stats(SoNpStats *out);

/* YouGame Doubles: the next match is one (its build says setup hash and Friends lobby); then the setup hash
 * Melee Unlocked compares before frame 1 (sent once per value, on the reliable channel) */
void so_np_doubles_next(int on);
/* The next so_np_start is a Friends room's match whose rules are personal: the build says so, and the control options
 * (0xEA, wire version 3) are exchanged: this Wii offers none. */
void so_np_controls_next(int on);
/* 1 when an opponent plays with options this Wii can't (tap jump off, tilt stick, movement assists) */
int so_np_controls_refused(void);
void so_np_setup_hash(u64 inputs, u64 setup);
#endif
