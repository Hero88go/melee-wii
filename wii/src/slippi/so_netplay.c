/* slippi_online/so_netplay.c
 * Peer-to-peer netplay (see so_netplay.h). Function names in comments refer
 * to Slippi Dolphin's SlippiNetplayClient, which this follows step by step.
 */
#include "so_suggest.h"
#include "so_netplay.h"
#include "mu_pad_copies.h"
#include "so_gamelog.h"
#include "so_alloc.h"
#include "so_platform.h"
#include "so_socket.h"
#include "so_util.h"
#include "string.h"
#include "enet/enet.h"
#include "so_mu_wire.h"	/* Melee Unlocked's build and chat lines */
#include "so_yg.h"
#include "so_ygws.h"

#define CONNECT_TIMEOUT_MS 8000
#define MAX_CONNECTIONS 16
#define PREP_QUEUE 8
#define CHAT_DISABLED 0x10	/* SlippiPremadeText::CHAT_MSG_CHAT_DISABLED */

enum {
	MSG_PAD = 0x80,
	MSG_PAD_ACK = 0x81,
	MSG_SELECTIONS = 0x82,
	MSG_CONNECTION_SELECTED = 0x83,
	MSG_CHAT = 0x84,
	MSG_GAME_PREP_STEP = 0x85,
	MSG_SYNCED_STATE = 0x86,
	MSG_PAD_SUGGESTION = 0x87,	/* 3.7.0: mid-frame input hints (opt-in) */
	MSG_PLAYER_DROP = 0x88,	/* 3.7.0: what we have of a player we lost */
};

/* A dropped player: reports are awaited this long, then the player's last
 * input repeats until it despawns this many frames after it (3.7.0's
 * SLIPPI_DROP_*) */
#define DROP_REPORT_WAIT_MS 300
#define DROP_DESPAWN_FRAMES (2 * 7 + 2)
#define DROP_REPORT_INPUTS 64

#define RTT_SAMPLES 16

/* One ENet connection to an opponent (Dolphin's activeConnections). */
typedef struct {
	ENetPeer *peer;
	u32 host;
	u16 port;
	u8 player_idx;
	u8 disconnected;
} Connection;

typedef struct {
	SoNpStatus status;
	ENetHost *host;
	u8 remote_count;
	u8 local_idx;
	u8 decider;
	u8 log_packets;
	u8 drop_pct;
	u16 ack_delay_us;
	/* With ack_delay_us: the newest ack, held back until our next send
	 * (ENet sends whatever it has queued on every service call). */
	u8 ack_pending;
	/* Pad pacing (so_client.c): a due ack also waits until IOS has sent the
	 * previous datagram, then leaves with our next pad if one is ready. Sent
	 * on its own into a busy queue, each ack cost a whole send slot and
	 * delayed the pads behind it, which let more acks fall due: the queue
	 * filled up (PC test with Wi-Fi's 17 ms sends). */
	u8 pace_acks;
	s32 ack_frame;
	ENetPeer *ack_peer;
	u64 ack_due_us;
	u32 started_ms;

	ENetPeer *server[SO_REMOTE_MAX];	/* the connection used per opponent */
	ENetAddress remote_addr[SO_REMOTE_MAX];
	u8 connected[SO_REMOTE_MAX];
	Connection conns[MAX_CONNECTIONS];
	u8 player_active[SO_MAX_PLAYERS];
	u32 drop_ms[SO_MAX_PLAYERS];	/* when we lost the player; 0: not lost */
	s32 despawn_frame[SO_MAX_PLAYERS];	/* settled: their fighter goes then */
	u32 disconnect_reason;	/* ours, or the one an opponent sent */
	int drop_waiting;	/* a drop report is awaited: poll often */
	u32 pending_reason;	/* sent with our disconnects */

	/* game */
	int game_started;
	s32 last_pad_frame;	/* the newest pad frame sent (Early inputs stamps the one after) */
	SoLocalPads local_pads;
	SoRemotePads remote_pads[SO_REMOTE_MAX];
	/* the newest pad packet once more (mu_pad_copies.h): when (0: none waiting), and which copy */
	u64 copy_due_us;
	int copy_number;
	u32 copy_len;
	u8 copy[1500];
	/* this game's inputs from each opponent, those whose own packets were lost (they came with a later frame's), and
	 * those more than 10 ms later than usual */
	struct {
		u32 inputs, lost, saved, late, late_run;
		s32 usual_us, measured;
	} arrivals[SO_REMOTE_MAX];
	volatile u32 head_us[SO_REMOTE_MAX];	/* when its newest input came */
	SoAckTimers ack_timers[SO_REMOTE_MAX];
	SoTimeSync time_sync[SO_REMOTE_MAX];
	s32 last_frame[SO_REMOTE_MAX];	/* lastFrameTiming */
	u64 last_frame_us[SO_REMOTE_MAX];
	s32 last_acked[SO_REMOTE_MAX];
	u32 ping_us[SO_REMOTE_MAX];
	/* ENet's round trips to each opponent, the newest RTT_SAMPLES (ms): the
	 * ping before a game, when no pads are acked yet (so_np_connect_ping_ms) */
	u16 rtt_ms[SO_REMOTE_MAX][RTT_SAMPLES];
	u32 rtt_count[SO_REMOTE_MAX];
	u64 ping_sum_us;
	u32 ping_count;
	s32 checksum_frame[SO_REMOTE_MAX];
	u32 checksum[SO_REMOTE_MAX];

	/* menus */
	SoSelections local_sel;
	SoSelections remote_sel[SO_REMOTE_MAX];
	int chat_message;
	u8 chat_player;
	int connection_selected;
	SoGamePrepStep prep[PREP_QUEUE];
	u32 prep_head, prep_count;
	SoSyncedState synced[SO_REMOTE_MAX];

	/* A YouGame match: Melee Unlocked's build message to each opponent once
	 * connected (chat lines; Ranked's rules digest), its chat lines kept for
	 * the screen (so_np_take_mu_chat) */
	u8 mu_build, mu_ranked, mu_build_sent;
	/* YouGame Doubles (Melee Unlocked's Friends lobby match): the build says setup hash and Friends lobby,
	 * and the setup hash (0xE6) goes out before frame 1, as Melee Unlocked's lobby matches demand */
	u8 mu_doubles, hash_have, hash_sent;
	u8 mu_controls, controls_refused;
	u64 hash_inputs, hash_setup;
	u8 hash_logged[SO_MAX_PLAYERS];
	u8 remote_copies[3];	/* the peer's build takes and sends copies of pad packets */
	MuPadCopies copies[3];
	int copies_wanted[3];
	u8 pad_copies, rx_drop_pct;
	u8 remote_early[3];	/* the peer's build takes Melee Unlocked's early inputs (0xE1) */
	u32 early_seq[3];	/* order of their early inputs as they came */
	SoMuChat mu_chat[4];
	u8 mu_chat_player[4];
	u32 mu_chat_head, mu_chat_count;
	u32 mu_chat_window_ms[SO_MAX_PLAYERS];
	u8 mu_chat_in_window[SO_MAX_PLAYERS];

	SoNpStats stats;
	u8 packet[16 + SO_LOCAL_PAD_RING * SO_PAD_SIZE];
	u8 drop_packet[8 + DROP_REPORT_INPUTS * SO_PAD_SIZE];
} Netplay;

static Netplay *np;

/* ---- helpers ------------------------------------------------------------- */

/* PlayerIdxFromPort: player index -> remote index. */
static u8 remote_from_player(u8 player)
{
	return player > np->local_idx ? (u8)(player - 1) : player;
}

u8 so_np_remote_player_idx(int remote)
{
	return (u8)(remote >= np->local_idx ? remote + 1 : remote);
}

static int same_address(const ENetPeer *a, u32 host, u16 port)
{
	return a && a->address.host == host && a->address.port == port;
}

static Connection *find_connection(const ENetPeer *peer)
{
	int i;
	for (i = 0; i < MAX_CONNECTIONS; i++) {
		Connection *c = &np->conns[i];
		if (c->peer == peer && c->host == peer->address.host && c->port == peer->address.port)
			return c;
	}
	return NULL;
}

static void add_connection(ENetPeer *peer, u8 player_idx)
{
	Connection *c = find_connection(peer);
	int i;
	if (!c) {
		/* A free slot, else one whose connection is over. */
		for (i = 0; i < MAX_CONNECTIONS && !c; i++)
			if (!np->conns[i].peer)
				c = &np->conns[i];
		for (i = 0; i < MAX_CONNECTIONS && !c; i++)
			if (np->conns[i].disconnected)
				c = &np->conns[i];
		if (!c) {
			so_log("np: too many connections; ignoring one");
			return;
		}
	}
	c->peer = peer;
	c->host = peer->address.host;
	c->port = peer->address.port;
	c->player_idx = player_idx;
	c->disconnected = 0;
	np->player_active[player_idx] = 1;
}

/* AreAllPeersDisconnectedForKey */
static int all_disconnected_for(u32 host, u16 port)
{
	int i;
	for (i = 0; i < MAX_CONNECTIONS; i++) {
		const Connection *c = &np->conns[i];
		if (c->peer && c->host == host && c->port == port && !c->disconnected)
			return 0;
	}
	return 1;
}

static int all_disconnected(void)
{
	int i;
	for (i = 0; i < MAX_CONNECTIONS; i++)
		if (np->conns[i].peer && !np->conns[i].disconnected)
			return 0;
	return 1;
}

static const char *ip_text(u32 host, char *buf)
{
	so_format_ipv4(host, buf, 16);
	return buf;
}

static void send_to_peer(ENetPeer *peer, const u8 *data, u32 len, u8 channel, u32 flags)
{
	ENetPacket *packet = enet_packet_create(data, len, flags);
	if (!packet)
		return;
	if (enet_peer_send(peer, channel, packet) < 0)
		enet_packet_destroy(packet);	/* not connected: ENet did not take it */
}

static void send_ack(ENetPeer *peer, s32 frame, int copy)
{
	u8 ack[7];
	ack[0] = MSG_PAD_ACK;
	so_put_u32(ack + 1, (u32)frame);
	ack[5] = np->local_idx;
	ack[6] = (u8)(MU_PAD_COPY_MARK + copy);	/* only a copy brought it: the packets before were lost */
	send_to_peer(peer, ack, copy ? 7 : 6, 2, ENET_PACKET_FLAG_UNSEQUENCED);
	np->stats.acks_sent++;
}

/* Sends everything queued, a held-back ack included: queued together, ENet
 * puts them in one datagram per peer. */
static void flush(void)
{
	if (np->ack_pending) {
		np->ack_pending = 0;
		send_ack(np->ack_peer, np->ack_frame, 0);
	}
	enet_host_flush(np->host);
}

/* Acks a pad packet. Acking only the newest frame is enough: the sender
 * keeps its highest acked frame, and its ping timer skips older entries. */
static void ack_pad(ENetPeer *peer, s32 frame, u64 now_us, int copy)
{
	if (!np->ack_delay_us || copy) {
		send_ack(peer, frame, copy);
		flush();
		return;
	}
	if (np->ack_pending && np->ack_peer != peer)
		flush();	/* another opponent's: send it first */
	if (!np->ack_pending)
		np->ack_due_us = now_us + np->ack_delay_us;
	np->ack_pending = 1;
	np->ack_peer = peer;
	np->ack_frame = frame;
}

/* Send: to the chosen connection of every opponent still connected. Pads
 * and acks go unsequenced on channel 1; everything else reliable on 0. */
static void send_all(const u8 *data, u32 len)
{
	int unreliable = data[0] == MSG_PAD || data[0] == MSG_PAD_ACK || data[0] == MSG_PAD_SUGGESTION, i;
	for (i = 0; i < np->remote_count; i++) {
		Connection *c;
		if (!np->server[i])
			continue;
		c = find_connection(np->server[i]);
		if (c && c->disconnected)
			continue;
		send_to_peer(np->server[i], data, len, unreliable ? 1 : 0,
			unreliable ? ENET_PACKET_FLAG_UNSEQUENCED : ENET_PACKET_FLAG_RELIABLE);
	}
	flush();
}

/* Big-endian packet reader; `ok` turns 0 when the packet runs out. */
typedef struct {
	const u8 *p;
	u32 left;
	int ok;
} Reader;

static u8 rd_u8(Reader *r)
{
	if (r->left < 1) {
		r->ok = 0;
		return 0;
	}
	r->left--;
	return *r->p++;
}

static u16 rd_u16(Reader *r)
{
	u16 v;
	if (r->left < 2) {
		r->ok = 0;
		return 0;
	}
	v = so_get_u16(r->p);
	r->p += 2;
	r->left -= 2;
	return v;
}

static u32 rd_u32(Reader *r)
{
	u32 v;
	if (r->left < 4) {
		r->ok = 0;
		return 0;
	}
	v = so_get_u32(r->p);
	r->p += 4;
	r->left -= 4;
	return v;
}

/* ---- receiving (OnData) -------------------------------------------------- */

/* `frame` came, the newest before it was `before` */
static void count_arrivals(u8 remote, s32 before, s32 frame, u64 now_us)
{
	s32 f;
	for (f = before + 1 > frame - 60 ? before + 1 : frame - 60; f <= frame; f++) {
		s32 at = (s32)((u32)now_us - (u32)f * 16683u), more = at - np->arrivals[remote].usual_us;
		np->arrivals[remote].inputs++;
		if (f < frame)
			np->arrivals[remote].lost++;
		if (!np->arrivals[remote].measured) {
			np->arrivals[remote].usual_us = at;
			np->arrivals[remote].measured = f > 60;
		} else if (more > 10000) {
			np->arrivals[remote].late++;
			/* half a second of them is no lag but a new usual time (the opponent held a frame to stay in sync) */
			if (++np->arrivals[remote].late_run >= 30) {
				np->arrivals[remote].usual_us = at;
				np->arrivals[remote].late -= np->arrivals[remote].late_run;
				np->arrivals[remote].late_run = 0;
			}
		} else {
			np->arrivals[remote].usual_us += more / 16;
			np->arrivals[remote].late_run = 0;
		}
	}
}

static void on_pad(Reader *r, ENetPeer *peer, u64 now_us)
{
	s32 frame = (s32)rd_u32(r), checksum_frame;
	u8 player = rd_u8(r), remote;
	u32 checksum;
	int i, live = 0, current_live = 0, conn_idx = 0, added, copy = 0;
	s64 offset;
	checksum_frame = (s32)rd_u32(r);
	checksum = rd_u32(r);
	remote = remote_from_player(player);
	if (!r->ok || remote >= np->remote_count) {
		np->stats.pad_packets_bad++;
		return;
	}
	/* a player we lost has nothing more to say (3.7.0) */
	if (!np->player_active[player])
		return;
	if (np->rx_drop_pct && so_random() % 100 < np->rx_drop_pct)
		return;	/* tests: lost on the way */
	np->stats.pad_packets_received++;
	if (remote < 3 && np->remote_copies[remote] && r->left > 0)
		copy = mu_pad_copy_number(r->left % SO_PAD_SIZE, r->p[r->left - 1]);
	/* a copy from the game before, late: the queue is already cleared for the next one, which starts at frame 1 */
	if (copy && frame > MU_PAD_COPY_FIRST_FRAMES && np->remote_pads[remote].count == 0)
		return;

	/* Two connections to the same opponent: the lower player index keeps
	 * this one and closes the others. */
	for (i = 0; i < np->remote_count; i++)
		if (same_address(np->server[i], peer->address.host, peer->address.port)) {
			conn_idx = i;
			break;
		}
	for (i = 0; i < MAX_CONNECTIONS; i++) {
		Connection *c = &np->conns[i];
		if (!c->peer || c->disconnected || c->host != peer->address.host || c->port != peer->address.port)
			continue;
		live++;
		if (c->peer == peer)
			current_live = 1;
	}
	if (current_live && live > 1 && np->local_idx < player) {
		char ip[16];
		np->server[conn_idx] = peer;
		so_log("np: closing duplicate connections to %s:%u", ip_text(peer->address.host, ip),
			(unsigned)peer->address.port);
		for (i = 0; i < MAX_CONNECTIONS; i++) {
			Connection *c = &np->conns[i];
			if (!c->peer || c->disconnected || c->peer == peer || c->host != peer->address.host ||
			    c->port != peer->address.port)
				continue;
			enet_peer_disconnect(c->peer, 0);
			c->disconnected = 1;
		}
	}

	/* When their pad left them, compared with when ours for the same frame
	 * left us. Before our game starts, "now" stands for frame 0. */
	if (np->game_started)
		offset = so_time_sync_sample(now_us - (u64)copy * MU_PAD_COPY_US, np->ping_us[remote], frame, np->last_frame[remote],
			np->last_frame_us[remote]);
	else
		offset = so_time_sync_sample(now_us, np->ping_us[remote], frame, 0, now_us);

	{
		s32 before = np->remote_pads[remote].head_frame;
		added = so_remote_pads_add(&np->remote_pads[remote], frame, r->p, r->left);
		/* Resends, stale and rejected pads do not represent a fresh
		 * send time. Feeding them to sync makes us appear ahead. */
		if (added > 0) {
			np->head_us[remote] = (u32)so_time_us();
			count_arrivals(remote, before, frame, now_us);
			np->arrivals[remote].saved += copy != 0;
			so_time_sync_add(&np->time_sync[remote], (s32)offset);
		}
		/* each new real input against the mid-frame input that predicted it */
		if (added > 0 && so_suggest_configured()) {
			s32 f;
			u8 pad[16];
			for (f = before + 1; f <= np->remote_pads[remote].head_frame; f++)
				if (so_remote_pads_get(&np->remote_pads[remote], f, pad) >= 0)
					so_suggest_on_input(remote, f, pad);
		}
	}
	if (added < 0) {
		np->stats.pad_packets_bad++;
		so_log("np: bad pad packet (frame %d, %u bytes of pads)", (int)frame, (unsigned)r->left);
		return;
	}
	np->checksum_frame[remote] = checksum_frame;
	np->checksum[remote] = checksum;
	so_gamelog_packet(now_us, remote, frame, added, np->ping_us[remote]);
	if (np->log_packets)
		so_log("np: pad %d from player %u (+%d)", (int)frame, (unsigned)player, added);

	/* Ack only packets that brought new frames. */
	if (added > 0)
		ack_pad(peer, frame, now_us, copy);
	else
		np->stats.pad_packets_stale++;
}

void so_np_log_arrivals(void)
{
	int i;
	for (i = 0; np && i < np->remote_count; i++)
		if (np->arrivals[i].inputs > 120)
			so_log("np: opponent %d's inputs: %u, %u lost on the way (came with a later one), %u saved by a copy, %u more than 10 ms later than usual; %s, %u sent", i + 1,
				(unsigned)np->arrivals[i].inputs, (unsigned)np->arrivals[i].lost, (unsigned)np->arrivals[i].saved, (unsigned)np->arrivals[i].late,
				i < 3 && np->remote_copies[i] ? "copies when packets get lost" : "no copies", (unsigned)np->stats.pad_copies_sent);
}

static void on_ack(Reader *r, u64 now_us)
{
	s32 frame = (s32)rd_u32(r), acked;
	u8 remote = remote_from_player(rd_u8(r));
	s64 rtt;
	if (!r->ok || remote >= np->remote_count)
		return;
	/* An ACK from the previous game can arrive after a rematch reset.
	 * Do not discard input history or RTT timers for unsent frames. */
	if (!np->game_started || frame > np->last_frame[remote])
		return;
	np->stats.acks_received++;
	acked = np->last_acked[remote];
	if (frame > np->last_acked[remote])
		np->last_acked[remote] = frame;
	{
		/* a frame nobody acked, or one that only a copy brought: packets get lost on the way (mu_pad_copies.h) */
		int copies = remote < 3 && np->remote_copies[remote], by_copy = copies ? mu_pad_copy_number(r->left, r->left ? r->p[0] : 0) : 0;
		s32 oldest = so_ack_timers_oldest(&np->ack_timers[remote]);
		if (copies && (by_copy || (oldest > acked && oldest < frame)))	/* (one sent again while this side waits was acked) */
			mu_pad_copies_lost(&np->copies[remote]);
		rtt = so_ack_timers_ack(&np->ack_timers[remote], frame, now_us);
		if (rtt >= 0)
			rtt = rtt > by_copy * MU_PAD_COPY_US ? rtt - by_copy * MU_PAD_COPY_US : 0;
	}
	if (rtt >= 0) {
		np->ping_us[remote] = (u32)rtt;
		np->ping_sum_us += (u64)rtt;
		np->ping_count++;
	}
}

/* SlippiPlayerSelections::Merge */
static void merge_selections(SoSelections *into, const SoSelections *s)
{
	into->rng_offset = s->rng_offset;
	if (s->is_stage_selected) {
		into->stage_id = s->stage_id;
		into->is_stage_selected = 1;
		into->alt_stage_mode = s->alt_stage_mode;
	}
	if (s->is_character_selected) {
		into->character_id = s->character_id;
		into->character_color = s->character_color;
		into->team_id = s->team_id;
		into->is_character_selected = 1;
	}
}

static void reset_selections(SoSelections *s)
{
	u8 player = s->player_idx, alt = s->alt_stage_mode;
	memset(s, 0, sizeof(*s));
	s->player_idx = player;
	s->alt_stage_mode = alt;	/* Reset() keeps it */
}

static void on_selections(Reader *r)
{
	SoSelections s;
	u8 remote;
	memset(&s, 0, sizeof(s));
	s.character_id = rd_u8(r);
	s.character_color = rd_u8(r);
	s.is_character_selected = rd_u8(r) != 0;
	s.player_idx = rd_u8(r);
	s.stage_id = rd_u16(r);
	s.is_stage_selected = rd_u8(r) != 0;
	s.rng_offset = rd_u32(r);
	s.team_id = rd_u8(r);
	s.alt_stage_mode = rd_u8(r);
	remote = remote_from_player(s.player_idx);
	if (!r->ok || remote >= np->remote_count) {
		so_log("np: bad selections packet");
		return;
	}
	so_log("np: selections from player %u: char %u/%u%s, stage %u%s", (unsigned)s.player_idx,
		(unsigned)s.character_id, (unsigned)s.character_color, s.is_character_selected ? " (picked)" : "",
		(unsigned)s.stage_id, s.is_stage_selected ? " (picked)" : "");
	merge_selections(&np->remote_sel[remote], &s);
	/* The next game cannot start before this message, so the per-game
	 * remote state restarts here. */
	np->game_started = 0;
	so_remote_pads_reset(&np->remote_pads[remote]);
}

static int chat_id_allowed(int id)
{
	static const u8 allowed[] = { 136, 129, 130, 132, 34, 40, 33, 36, 72, 66, 68, 65, 24, 18, 20, 17,
		CHAT_DISABLED };
	unsigned i;
	for (i = 0; i < sizeof(allowed); i++)
		if (allowed[i] == id)
			return 1;
	return 0;
}

static void on_chat(Reader *r)
{
	int id = (int)rd_u32(r);
	u8 player = rd_u8(r);
	if (!r->ok || !chat_id_allowed(id) || player == np->local_idx ||
		remote_from_player(player) >= np->remote_count) {
		so_log("np: bad chat message %d", id);
		return;
	}
	np->chat_message = id;
	np->chat_player = player;
}

static void on_game_prep_step(Reader *r)
{
	SoGamePrepStep s;
	s.step_idx = rd_u8(r);
	s.char_selection = rd_u8(r);
	s.char_color_selection = rd_u8(r);
	s.stage_selections[0] = rd_u8(r);
	s.stage_selections[1] = rd_u8(r);
	if (!r->ok)
		return;
	if (np->prep_count == PREP_QUEUE) {
		np->prep_head = (np->prep_head + 1) % PREP_QUEUE;
		np->prep_count--;
	}
	np->prep[(np->prep_head + np->prep_count) % PREP_QUEUE] = s;
	np->prep_count++;
}

static void on_synced_state(Reader *r)
{
	SoSyncedState s;
	u8 remote = remote_from_player(rd_u8(r));
	u32 id_len = rd_u32(r), i;
	memset(&s, 0, sizeof(s));
	if (!r->ok || remote >= np->remote_count || id_len > r->left)
		return;
	for (i = 0; i < id_len; i++) {
		char c = (char)rd_u8(r);
		if (i < sizeof(s.match_id) - 1)
			s.match_id[i] = c;
	}
	s.game_index = rd_u32(r);
	s.tiebreak_index = rd_u32(r);
	s.seconds_remaining = rd_u32(r);
	for (i = 0; i < 4; i++) {
		s.stocks_remaining[i] = rd_u8(r);
		s.current_health[i] = rd_u16(r);
	}
	if (r->ok)
		np->synced[remote] = s;
}

static int process_drops(void);
static void disconnect_all(void);

/* ForceDisconnectPlayer: losing a player to anyone means losing them to
 * everyone */
static void drop_player(u8 player)
{
	int i, any = 0;
	if (player >= SO_MAX_PLAYERS)
		return;
	np->player_active[player] = 0;
	for (i = 0; i < np->remote_count; i++)
		if (np->player_active[so_np_remote_player_idx(i)])
			any = 1;
	if (!any && np->status == SO_NP_CONNECTED) {
		so_log("np: every opponent is gone");
		np->status = SO_NP_DISCONNECTED;
		disconnect_all();
	}
}

static void on_player_drop(Reader *r)
{
	u8 sender = rd_u8(r), dropped = rd_u8(r), count;
	s32 last_frame = (s32)rd_u32(r);
	int added;
	count = rd_u8(r);
	if (!r->ok || r->left < (u32)count * SO_PAD_SIZE) {
		so_log("np: player drop packet too small");
		return;
	}
	if (sender == np->local_idx || sender == dropped || last_frame < 0 || sender >= SO_MAX_PLAYERS ||
		dropped >= SO_MAX_PLAYERS || remote_from_player(sender) >= np->remote_count ||
		remote_from_player(dropped) >= np->remote_count) {
		so_log("np: invalid player drop packet (sender %u, dropped %u, frame %d)", (unsigned)sender,
			(unsigned)dropped, (int)last_frame);
		return;
	}
	/* about us: the others remove us; from a player we lost: no say */
	if (dropped == np->local_idx || !np->player_active[sender])
		return;
	so_log("np: player %u says player %u is gone (last frame %d)", (unsigned)sender, (unsigned)dropped,
		(int)last_frame);
	drop_player(dropped);
	process_drops();
	if (np->despawn_frame[dropped] != 0) {
		if (last_frame + DROP_DESPAWN_FRAMES > np->despawn_frame[dropped])
			so_log("np: report about player %u came too late (frame %d, despawn %d)", (unsigned)dropped,
				(int)last_frame, (int)np->despawn_frame[dropped]);
		return;
	}
	added = so_remote_pads_add_report(&np->remote_pads[remote_from_player(dropped)], last_frame, count, r->p);
	if (added < 0)
		so_log("np: player drop packet has too many frames");
}

/* A Melee Unlocked chat line (0xEC) from an opponent we play: kept for the
 * screen, at most 4 a sender in 5 s (chat_wire.h RateLimit, the receiver's) */
static void on_mu_chat(const u8 *data, u32 len, ENetPeer *peer)
{
	Connection *c = find_connection(peer);
	SoMuChat m;
	u32 now = so_time_ms(), at;
	if (!np->mu_build || !c || c->player_idx >= SO_MAX_PLAYERS || so_mu_chat_decode(data, len, &m) < 0)
		return;
	if (now - np->mu_chat_window_ms[c->player_idx] >= 5000) {
		np->mu_chat_window_ms[c->player_idx] = now;
		np->mu_chat_in_window[c->player_idx] = 0;
	}
	if (++np->mu_chat_in_window[c->player_idx] > 4)
		return;
	at = (np->mu_chat_head + np->mu_chat_count) % 4;
	if (np->mu_chat_count == 4) {
		np->mu_chat_head = (np->mu_chat_head + 1) % 4;	/* the oldest goes */
		np->mu_chat_count--;
	}
	np->mu_chat[at] = m;
	np->mu_chat_player[at] = c->player_idx;
	np->mu_chat_count++;
	so_log("np: chat line from player %u (%u characters)", (unsigned)c->player_idx + 1, (unsigned)strlen(m.text));
}

/* Build capabilities and input hints belong to the connected player.
 * A payload's port is never sufficient to select a remote queue. */
static int hint_owner(ENetPeer *peer, u8 port)
{
	Connection *c = find_connection(peer);
	return c && !c->disconnected && port < SO_MAX_PLAYERS &&
		port != np->local_idx && port == c->player_idx &&
		remote_from_player(port) < np->remote_count;
}

static void on_data(const u8 *data, u32 len, ENetPeer *peer, u64 now_us)
{
	Reader r;
	r.p = data;
	r.left = len;
	r.ok = 1;
	switch (rd_u8(&r)) {
	case MSG_PAD:
		on_pad(&r, peer, now_us);
		break;
	case MSG_PAD_ACK:
		on_ack(&r, now_us);
		break;
	case MSG_SELECTIONS:
		on_selections(&r);
		break;
	case MSG_CHAT:
		on_chat(&r);
		break;
	case MSG_CONNECTION_SELECTED:
		np->connection_selected = 1;
		break;
	case MSG_GAME_PREP_STEP:
		on_game_prep_step(&r);
		break;
	case MSG_SYNCED_STATE:
		on_synced_state(&r);
		break;
	case MSG_PAD_SUGGESTION: {
		/* 3.7.0's mid-frame inputs (Slippi Dolphin and Melee Unlocked send
		 * them): port, target pad frame, sequence, the 8 pad bytes. They
		 * only feed predictions (so_suggest.c); used with Early inputs on */
		u8 port = rd_u8(&r), remote;
		s32 target = (s32)rd_u32(&r);
		u32 seq = rd_u32(&r);
		remote = remote_from_player(port);
		if (!r.ok || r.left != SO_SUGGEST_PAD || !hint_owner(peer, port)) {
			np->stats.suggestions_ignored++;
			break;
		}
		if (so_suggest_configured())
			so_suggest_on_suggestion(remote, target, seq, r.p);
		break;
	}
	case MSG_PLAYER_DROP:
		on_player_drop(&r);
		break;
	case SO_MU_MSG_CHAT:
		on_mu_chat(data + 1, len - 1, peer);
		break;
	case SO_MU_MSG_SETUP_HASH: {
		/* 'M' 'U' 'H' version 1, port, inputs and setup (u64 big-endian): Melee Unlocked's mu_setup_hash */
		const u8 *b = data + 1;
		u64 in = 0, su = 0;
		int k;
		if (len - 1 != 21 || b[0] != 'M' || b[1] != 'U' || b[2] != 'H' || b[3] != 1 || b[4] >= SO_MAX_PLAYERS)
			break;
		for (k = 0; k < 8; k++) {
			in = (in << 8) | b[5 + k];
			su = (su << 8) | b[13 + k];
		}
		if (np->hash_logged[b[4]] != 1 + (np->hash_have && in == np->hash_inputs && su == np->hash_setup)) {
			np->hash_logged[b[4]] = 1 + (np->hash_have && in == np->hash_inputs && su == np->hash_setup);
			so_log("np: setup hash from player %u: %08x%08x (inputs %08x%08x): %s", (unsigned)b[4], (unsigned)(su >> 32),
				(unsigned)su, (unsigned)(in >> 32), (unsigned)in,
				!np->hash_have ? "ours not built yet" : in != np->hash_inputs ? "another match's inputs"
				: su == np->hash_setup ? "agree" : "MISMATCH");
		}
		break;
	}
	case 0xEA: {
		/* controls_wire.h version 3: 'M' 'U' 'C' 3, kind, sender; an offer adds its sequence, bits and movement */
		const u8 *b = data + 1;
		if (np->mu_controls != 2 || len - 1 != 9 || b[0] != 'M' || b[1] != 'U' || b[2] != 'C' || b[3] != 3 || b[4] != 0 ||
		    !hint_owner(peer, b[5]))
			break;
		np->controls_refused = (b[7] & 0x0F) || b[8];
		so_log("np: player %u offers control options %02x, movement %02x%s", (unsigned)b[5] + 1, (unsigned)b[7], (unsigned)b[8],
			np->controls_refused ? ": this Wii can't play them" : "");
		if (b[7] & 0x20) {	/* 20XX 1.03: no */
			u8 no[10] = { 0xEA, 'M', 'U', 'C', 3, 1, 0, 0, 0, 0 };
			no[6] = np->local_idx;
			no[7] = b[5];
			no[8] = b[6];
			send_all(no, sizeof(no));
			flush();
		}
		break;
	}
	case SO_MU_MSG_BUILD: {
		/* 'M' 'U' 'B' version, port, mod view, fingerprint, name (each a
		 * length and its bytes), caps: bit 0 "takes early inputs" */
		const u8 *b = data + 1;
		u32 left = len - 1, at;
		u8 remote;
		if (left < 8 || !hint_owner(peer, b[4]) || b[0] != 'M' || b[1] != 'U' || b[2] != 'B' || b[3] != 1)
			break;
		remote = remote_from_player(b[4]);
		at = 6 + 1 + b[6];	/* past the fingerprint */
		if (at >= left)
			break;
		at += 1 + b[at];	/* past the name */
		if (at >= left || remote >= np->remote_count || remote >= 3)
			break;
		np->remote_early[remote] = (b[at] & SO_MU_CAPS_EARLY) != 0;
		{
			/* caps5: past the rules digest (caps bit 3), the shield colour (a length of 0 or 1 and 3 bytes), caps2,
			 * caps3, two port colours and caps4 */
			u32 q = at + 1 + ((b[at] & SO_MU_CAPS_RULES_DIGEST) ? 64 : 0);
			if (q < left)
				q += 1 + (b[q] ? 3 : 0) + 5;
			np->remote_copies[remote] = q < left && (b[q] & SO_MU_CAPS5_PAD_COPIES) && np->pad_copies;
			if (np->remote_copies[remote]) {
				mu_pad_copies_start(&np->copies[remote]);
				so_log("np: player %u takes copies of inputs while packets get lost", (unsigned)b[4] + 1);
			}
		}
		if (np->remote_early[remote] && so_suggest_configured())
			so_log("np: player %u advertised MU early inputs", (unsigned)b[4]);
		break;
	}
	case SO_MU_MSG_EARLY: {
		/* Melee Unlocked's early inputs: 'M' 'U' 'E' 1, port, target pad
		 * frame, the 8 pad bytes; into the same predictions as 3.7.0's */
		const u8 *b = data + 1;
		u8 remote;
		if (len != 1 + 9 + SO_SUGGEST_PAD || !hint_owner(peer, b[4]) || b[0] != 'M' || b[1] != 'U' || b[2] != 'E' || b[3] != 1)
			break;
		remote = remote_from_player(b[4]);
		if (!so_suggest_configured() || remote >= np->remote_count || remote >= 3 || !np->remote_early[remote])
			break;
		so_suggest_on_suggestion(remote, (s32)so_get_u32(b + 5), ++np->early_seq[remote], b + 9);
		break;
	}
	case SO_MU_MSG_VOICE:
		break;	/* Melee Unlocked's: nothing the Wii needs from them */
	default:
		if (r.ok)
			so_log("np: unknown message 0x%02x", data[0]);
		break;
	}
}

/* ---- connection events (ThreadFunc) -------------------------------------- */

/* The remote whose matchmaking address is the peer's; 0 if none matches. */
static int remote_for_address(const ENetPeer *peer, int use_server)
{
	int i;
	for (i = 0; i < np->remote_count; i++) {
		if (use_server ? same_address(np->server[i], peer->address.host, peer->address.port) :
				(np->remote_addr[i].host == peer->address.host &&
				 np->remote_addr[i].port == peer->address.port))
			return i;
	}
	return 0;
}

static void on_connect(ENetPeer *peer)
{
	char ip[16];
	int i, remote;
	/* no packets dropped while the round trip rises (3.7.0's
	 * disablePacketThrottleDrops: connections recover after a lag spike) */
	enet_peer_throttle_configure(peer, ENET_PEER_PACKET_THROTTLE_INTERVAL, ENET_PEER_PACKET_THROTTLE_ACCELERATION, 0);
	if (np->status == SO_NP_CONNECTING) {
		remote = remote_for_address(peer, 0);
		add_connection(peer, so_np_remote_player_idx(remote));
		so_log("np: connection with %s:%u", ip_text(peer->address.host, ip), (unsigned)peer->address.port);
		/* Already connected to this address: use the newer connection. */
		for (i = 0; i < np->remote_count; i++) {
			if (np->connected[i] && same_address(np->server[i], peer->address.host, peer->address.port)) {
				np->server[i] = peer;
				return;
			}
		}
		/* Match by IP only: some routers change the port. */
		for (i = 0; i < np->remote_count; i++) {
			if (np->remote_addr[i].host == peer->address.host && !np->connected[i]) {
				np->server[i] = peer;
				np->connected[i] = 1;
				break;
			}
		}
	} else {
		u8 player;
		remote = remote_for_address(peer, 1);
		player = so_np_remote_player_idx(remote);
		if (np->drop_ms[player] != 0) {
			/* a dropped player stays dropped: the others went on without them */
			Connection *c;
			add_connection(peer, player);
			np->player_active[player] = 0;
			c = find_connection(peer);
			if (c)
				c->disconnected = 1;
			enet_peer_disconnect(peer, 0);
			return;
		}
		add_connection(peer, player);
		so_log("np: late connection with %s:%u", ip_text(peer->address.host, ip), (unsigned)peer->address.port);
	}
}

static void disconnect_all(void)
{
	int i;
	for (i = 0; i < MAX_CONNECTIONS; i++) {
		Connection *c = &np->conns[i];
		if (c->peer && !c->disconnected) {
			enet_peer_disconnect(c->peer, np->pending_reason);
			c->disconnected = 1;
		}
	}
	flush();
}

static void set_disconnected(void)
{
	if (np->status == SO_NP_DISCONNECTED)
		return;
	np->status = SO_NP_DISCONNECTED;
	disconnect_all();
}

/* SendPlayerDropReport: the newest inputs we have of `player` */
static void send_drop_report(u8 player)
{
	u8 *p = np->drop_packet;
	s32 newest;
	int n = so_remote_pads_report(&np->remote_pads[remote_from_player(player)], p + 8, DROP_REPORT_INPUTS, &newest);
	p[0] = MSG_PLAYER_DROP;
	p[1] = np->local_idx;
	p[2] = player;
	so_put_u32(p + 3, (u32)newest);
	p[7] = (u8)n;
	send_all(p, 8 + (u32)n * SO_PAD_SIZE);
}

/* ProcessPlayerDrops: reports the players we just lost to the others, and
 * after DROP_REPORT_WAIT_MS settles on each one's last input. Returns
 * whether a report is still awaited. */
static int process_drops(void)
{
	u32 now = so_time_ms();
	int i, waiting = 0;
	for (i = 0; i < np->remote_count; i++) {
		u8 player = so_np_remote_player_idx(i);
		s32 last;
		if (np->player_active[player])
			continue;
		/* we are the one leaving: nobody else is affected */
		if (np->status == SO_NP_DISCONNECTED)
			return 0;
		last = np->remote_pads[i].count ? np->remote_pads[i].head_frame : 0;
		if (np->drop_ms[player] == 0) {
			so_log("np: lost player %u, last input frame %d", (unsigned)player, (int)last);
			np->drop_ms[player] = now ? now : 1;
			send_drop_report(player);
		}
		if (np->despawn_frame[player] != 0)
			continue;
		if (now - np->drop_ms[player] < DROP_REPORT_WAIT_MS) {
			waiting = 1;
			continue;
		}
		np->despawn_frame[player] = last + DROP_DESPAWN_FRAMES;
		so_log("np: settled on player %u: last input frame %d, despawn frame %d", (unsigned)player, (int)last,
			(int)np->despawn_frame[player]);
	}
	return waiting;
}

static void on_disconnect(ENetPeer *peer, u32 data)
{
	Connection *c = find_connection(peer);
	char ip[16];
	int i, is_server = 0, all_for_key;
	u32 host = peer->address.host;
	u16 port = peer->address.port;
	so_log("np: %s:%u disconnected (reason %u)", ip_text(host, ip), (unsigned)port, (unsigned)data);
	if (np->status != SO_NP_CONNECTED)
		return;	/* during the connect phase only the timeout matters */
	if (c)
		c->disconnected = 1;
	all_for_key = all_disconnected_for(host, port);
	/* Only a connection we actually play over counts; a failed duplicate
	 * from a port-changing router does not. Losing a player sets off drop
	 * reports (3.7.0), so only such a connection marks them gone. */
	for (i = 0; i < np->remote_count; i++)
		if (same_address(np->server[i], host, port))
			is_server = 1;
	if (is_server && all_for_key && c)
		np->player_active[c->player_idx] = 0;
	if (is_server && data)
		np->disconnect_reason = data;
	if (is_server && all_for_key && all_disconnected())
		set_disconnected();
	if (is_server && all_for_key)
		so_ygws_ranked_lost();	/* (outside YouGame Ranked: nothing) */
}

/* ---- API ----------------------------------------------------------------- */

/* ENet's hook (enet/ios.h): a round trip to an opponent, from so_np_poll's
 * enet_host_service (the client lock held) */
static void on_rtt(struct _ENetPeer *peer, unsigned int ms)
{
	int i;
	if (!np || !np->host)
		return;
	for (i = 0; i < np->remote_count; i++) {
		if (np->remote_addr[i].host == peer->address.host) {
			np->rtt_ms[i][np->rtt_count[i] % RTT_SAMPLES] = (u16)(ms > 0xFFFF ? 0xFFFF : ms);
			np->rtt_count[i]++;
			return;
		}
	}
}

/* The round trip to the opponent as ENet has measured it since connecting:
 * the median of its newest readings (a ping every 500 ms, and every reliable
 * message), the slowest opponent's when there are several. `samples`: how
 * many readings it is of (the fewest any opponent has); 0, none yet. */
u32 so_np_connect_ping_ms(int *samples)
{
	u32 worst = 0;
	int i, j, k, fewest = -1;
	if (samples)
		*samples = 0;
	if (!np)
		return 0;
	for (i = 0; i < np->remote_count; i++) {
		u16 sorted[RTT_SAMPLES];
		int n = np->rtt_count[i] < RTT_SAMPLES ? (int)np->rtt_count[i] : RTT_SAMPLES;
		if (fewest < 0 || n < fewest)
			fewest = n;
		if (n == 0)
			continue;
		for (j = 0; j < n; j++) {	/* insertion sort */
			u16 v = np->rtt_ms[i][j];
			for (k = j; k > 0 && sorted[k - 1] > v; k--)
				sorted[k] = sorted[k - 1];
			sorted[k] = v;
		}
		if (sorted[n / 2] > worst)
			worst = sorted[n / 2];
	}
	if (samples)
		*samples = fewest < 0 ? 0 : fewest;
	return worst;
}

int so_np_init(void)
{
	enet_ios_rtt_hook = on_rtt;
	if (!np) {
		np = (Netplay *)so_malloc(sizeof(Netplay));
		if (!np)
			return -1;
		memset(np, 0, sizeof(*np));
	}
	return 0;
}

static u8 s_doubles_next;
static u8 s_controls_next;	/* 0 not a room, 1 a room, 2 a personal one */

void so_np_controls_next(int on)
{
	s_controls_next = (u8)on;
}

int so_np_controls_refused(void)
{
	return np && np->controls_refused;
}

void so_np_doubles_next(int on)
{
	s_doubles_next = on ? 1 : 0;
}

void so_np_setup_hash(u64 inputs, u64 setup)
{
	u8 b[22];
	int k;
	if (!np || !np->mu_doubles)
		return;
	if (np->hash_have && np->hash_sent && np->hash_inputs == inputs && np->hash_setup == setup)
		return;
	np->hash_inputs = inputs;
	np->hash_setup = setup;
	np->hash_have = 1;
	memset(np->hash_logged, 0, sizeof(np->hash_logged));
	b[0] = SO_MU_MSG_SETUP_HASH;
	b[1] = 'M';
	b[2] = 'U';
	b[3] = 'H';
	b[4] = 1;
	b[5] = np->local_idx;
	for (k = 0; k < 8; k++) {
		b[6 + k] = (u8)(inputs >> (56 - 8 * k));
		b[14 + k] = (u8)(setup >> (56 - 8 * k));
	}
	send_all(b, sizeof(b));
	flush();
	np->hash_sent = 1;
	so_log("np: setup hash %08x%08x (inputs %08x%08x) sent", (unsigned)(setup >> 32), (unsigned)setup,
		(unsigned)(inputs >> 32), (unsigned)inputs);
}

int so_np_start(const SoMatchResult *match, u16 port, const SoConfig *config)
{
	ENetAddress bind_address;
	char ip[16];
	int i, remote = 0;
	if (!np && so_np_init() < 0)
		return -1;
	so_np_stop();
	memset(np, 0, sizeof(*np));
	np->local_idx = match->local_player_index;
	np->decider = match->is_host;
	np->log_packets = config->log_packets;
	np->drop_pct = config->test_drop_pct;
	np->rx_drop_pct = config->test_rx_drop_pct;
	np->pad_copies = config->pad_copies && !config->wifi;	/* (Wi-Fi: IOS sends about 50 datagrams a second) */
	so_socket_set_test_rx_delay_us((u32)config->test_rx_delay_ms * 1000);
	so_socket_set_test_rx_stall_us((u32)config->test_rx_stall_ms * 1000);
	np->ack_delay_us = config->ack_delay_us;
	np->pace_acks = config->pad_pacing && config->ack_delay_us;
	np->local_sel.player_idx = np->local_idx;
	np->mu_build = config->provider == SO_PROVIDER_YOUGAME;
	np->mu_ranked = np->mu_build && config->yg_ranked;
	np->mu_doubles = np->mu_build && s_doubles_next;
	np->mu_controls = np->mu_doubles ? s_controls_next : 0;
	np->hash_have = np->hash_sent = 0;
	memset(np->hash_logged, 0, sizeof(np->hash_logged));

	/* The same port matchmaking used: that is the one the NATs opened. */
	bind_address.host = ENET_HOST_ANY;
	bind_address.port = port;
	np->host = enet_host_create(&bind_address, 10, 3, 0, 0);
	if (!np->host) {
		so_log("np: could not create the ENet host");
		np->status = SO_NP_FAILED;
		return -2;
	}

	for (i = 0; i < match->player_count && remote < SO_REMOTE_MAX; i++) {
		const SoMmPlayer *p = &match->players[i];
		if (p->port - 1 == np->local_idx)
			continue;
		np->remote_addr[remote].host = p->addr;
		np->remote_addr[remote].port = p->udp_port;
		np->remote_sel[remote].player_idx = so_np_remote_player_idx(remote);
		np->server[remote] = enet_host_connect(np->host, &np->remote_addr[remote], 3, 0);
		if (np->server[remote])
			add_connection(np->server[remote], so_np_remote_player_idx(remote));
		so_log("np: connecting to %s (%s) at %s:%u", p->display_name, p->connect_code, ip_text(p->addr, ip),
			(unsigned)p->udp_port);
		remote++;
	}
	np->remote_count = (u8)remote;
	enet_host_flush(np->host);
	np->started_ms = so_time_ms();
	np->status = SO_NP_CONNECTING;
	return 0;
}

/* Early inputs: this Wii's newest mid-frame change (wii/src/pad.c, read at
 * the game's controller polls) as 3.7.0's input suggestion: port, the pad
 * frame it first applies to (the one after the newest sent), its sequence
 * and the 8 pad bytes. Only predictions for the others: the real input still
 * decides every frame. */
static int can_send_pads(void);

/* The newest pad packet once more, to the opponents whose connection loses packets (mu_pad_copies.h) */
static void send_copy(void)
{
	int i, sent = 0, more = 0, number = np->copy_number;
	if (np->copy_due_us == 0 || so_time_us() < np->copy_due_us)
		return;
	if (!can_send_pads() || !np->game_started) {
		np->copy_due_us = 0;
		return;
	}
	np->copy[np->copy_len - 1] = (u8)(MU_PAD_COPY_MARK + number);
	for (i = 0; i < np->remote_count && i < 3; i++) {
		Connection *c;
		if (!np->server[i] || np->copies_wanted[i] < number)
			continue;
		more |= np->copies_wanted[i] > number;
		c = find_connection(np->server[i]);
		if (c && c->disconnected)
			continue;
		if (np->drop_pct && so_random() % 100 < np->drop_pct) {
			np->stats.test_dropped++;
			continue;
		}
		send_to_peer(np->server[i], np->copy, np->copy_len, 1, ENET_PACKET_FLAG_UNSEQUENCED);
		np->stats.pad_copies_sent++;
		sent = 1;
	}
	np->copy_number = number + 1;
	np->copy_due_us = more ? np->copy_due_us + MU_PAD_COPY_US : 0;
	if (sent)
		flush();
}

static void send_suggestion(void)
{
	u8 msg[18], early[18], pad[SO_SUGGEST_PAD];
	u32 seq;
	int i;
	if (!so_suggest_take(pad, &seq) || !can_send_pads() || !np->game_started)
		return;
	/* 3.7.0's mid input, for Slippi Dolphin and older builds */
	msg[0] = MSG_PAD_SUGGESTION;
	msg[1] = np->local_idx;
	so_put_u32(msg + 2, (u32)(np->last_pad_frame + 1));
	so_put_u32(msg + 6, seq);
	memcpy(msg + 10, pad, SO_SUGGEST_PAD);
	/* Melee Unlocked's early input, for a build that takes them */
	early[0] = SO_MU_MSG_EARLY;
	early[1] = 'M';
	early[2] = 'U';
	early[3] = 'E';
	early[4] = 1;
	early[5] = np->local_idx;
	so_put_u32(early + 6, (u32)(np->last_pad_frame + 1));
	memcpy(early + 10, pad, SO_SUGGEST_PAD);
	for (i = 0; i < np->remote_count; i++) {
		Connection *c;
		if (!np->server[i])
			continue;
		c = find_connection(np->server[i]);
		if (c && c->disconnected)
			continue;
		/* MU accepts this extension only from peers that advertised it.
		 * Slippi searches do not send MU_BUILD. Use 3.7.0 suggestions
		 * there, even if an MU opponent advertised its own support. */
		if (np->mu_build_sent && i < 3 && np->remote_early[i]) {
			send_to_peer(np->server[i], early, sizeof(early), 1, ENET_PACKET_FLAG_UNSEQUENCED);
			np->stats.early_sent++;
		} else {
			send_to_peer(np->server[i], msg, sizeof(msg), 1, ENET_PACKET_FLAG_UNSEQUENCED);
			np->stats.suggestions_sent++;
		}
	}
}

void so_np_poll(void)
{
	ENetEvent event;
	int i, all;
	if (!np || !np->host)
		return;
	send_suggestion();
	while (enet_host_service(np->host, &event, 0) > 0) {
		switch (event.type) {
		case ENET_EVENT_TYPE_CONNECT:
			on_connect(event.peer);
			break;
		case ENET_EVENT_TYPE_RECEIVE:
			on_data(event.packet->data, (u32)event.packet->dataLength, event.peer, so_time_us());
			enet_packet_destroy(event.packet);
			break;
		case ENET_EVENT_TYPE_DISCONNECT:
			on_disconnect(event.peer, event.data);
			break;
		default:
			break;
		}
	}

	send_copy();

	if (np->ack_pending && so_time_us() >= np->ack_due_us && (!np->pace_acks || so_socket_send_idle()))
		flush();

	if (np->status == SO_NP_CONNECTED) {
		int kicked = 0;
		np->drop_waiting = process_drops();
		/* a player marked gone keeps no connection */
		for (i = 0; i < MAX_CONNECTIONS; i++) {
			Connection *c = &np->conns[i];
			if (!c->peer || c->disconnected || np->player_active[c->player_idx])
				continue;
			enet_peer_disconnect(c->peer, np->pending_reason);
			c->disconnected = 1;
			kicked = 1;
		}
		if (kicked)
			flush();
	}

	if (np->status == SO_NP_CONNECTING) {
		all = 1;
		for (i = 0; i < np->remote_count; i++)
			if (!np->connected[i])
				all = 0;
		if (all) {
			np->status = SO_NP_CONNECTED;
			if (np->mu_build && !np->mu_build_sent) {
				u8 b[128];
				u32 len = so_mu_build_msg(b, sizeof(b), np->local_idx, np->mu_ranked ? SO_MU_RANKED_DIGEST : NULL,
					SO_MU_CAPS4_CHAT);
				/* Early inputs: "takes early inputs" (caps, after the two empty
				 * strings), so Melee Unlocked sends its own (0xE1) */
				if (len > 9 && 9u+b[8]<len && so_suggest_configured())
                    b[9u+b[8]] |= SO_MU_CAPS_EARLY;
				/* Doubles: the Friends lobby's frozen setup (caps2 0x01) and the setup hash (caps3 0x08: with a
				 * third byte Melee Unlocked reads its own flags there); no rules digest follows here, so caps2 and
				 * caps3 are two and three bytes past caps (the shield byte between) */
				if (np->mu_doubles && !np->mu_ranked && 12u + b[8] < len) {
					b[11u + b[8]] |= SO_MU_CAPS2_FRIENDS_LOBBY;
					b[12u + b[8]] |= SO_MU_CAPS3_SETUP_HASH;
				}
				if (np->mu_controls && len) {
					/* a Friends room: the host's item settings; a personal room's control options and rules (caps4, caps5) */
					b[len - 1] |= 0x80 | (np->mu_controls == 2 ? 0x01 : 0);
					b[len++] = np->mu_controls == 2 ? 0x10 : 0;
				} else if (len && np->pad_copies) {
					b[len++] = 0;	/* caps5 */
				}
				if (len && np->pad_copies)
					b[len - 1] |= SO_MU_CAPS5_PAD_COPIES;
				if (len) {
					send_all(b, len);
					if (np->mu_controls == 2) {
						u8 o[10] = { 0xEA, 'M', 'U', 'C', 3, 0, 0, 1, 0, 0 };
						o[6] = np->local_idx;
						send_all(o, sizeof(o));	/* our offer: none */
					}
					flush();
				}
				np->mu_build_sent = 1;
				so_log("np: build message sent (chat%s%s)", np->mu_ranked ? ", ranked rules" : "",
					np->mu_doubles ? ", setup hash, Friends lobby" : "");
			}
			SO_PHASE("np connected");
			so_log("np: connected to %d opponent%s", np->remote_count, np->remote_count == 1 ? "" : "s");
		} else if (so_time_ms() - np->started_ms >= CONNECT_TIMEOUT_MS) {
			np->status = SO_NP_FAILED;
			so_log("np: could not connect to every opponent");
		}
	}
}

void so_np_stop(void)
{
	int i;
	if (!np || !np->host)
		return;
	for (i = 0; i < MAX_CONNECTIONS; i++) {
		Connection *c = &np->conns[i];
		if (c->peer && !c->disconnected)
			enet_peer_disconnect_now(c->peer, np->pending_reason);
	}
	enet_host_destroy(np->host);
	np->host = NULL;
	np->ack_pending = 0;
	np->copy_due_us = 0;
	if (np->status == SO_NP_CONNECTING || np->status == SO_NP_CONNECTED)
		np->status = SO_NP_DISCONNECTED;
}

SoNpStatus so_np_status(void)
{
	return np ? np->status : SO_NP_IDLE;
}

u8 so_np_remote_count(void)
{
	return np ? np->remote_count : 0;
}

u8 so_np_local_player_idx(void)
{
	return np ? np->local_idx : 0;
}

u32 so_np_wait_hint_us(u32 idle_us)
{
	u64 now, left;
	if (np && np->drop_waiting && idle_us > 10000)
		idle_us = 10000;	/* everyone may be halted: no packets wake us */
	if (np && np->host && np->copy_due_us) {
		now = so_time_us();
		left = np->copy_due_us > now ? np->copy_due_us - now : 0;
		if (left < idle_us)
			idle_us = (u32)left;
	}
	if (!np || !np->ack_pending)
		return idle_us;
	now = so_time_us();
	if (np->ack_due_us <= now)
		return np->pace_acks ? (idle_us < 2000 ? idle_us : 2000) : 0;	/* paced: the socket wakes us */
	left = np->ack_due_us - now;
	return left < idle_us ? (u32)left : idle_us;
}

int so_np_is_decider(void)
{
	return np && np->decider;
}

int so_np_player_active(u8 player_idx)
{
	return np && player_idx < SO_MAX_PLAYERS && np->player_active[player_idx];
}

u32 so_np_disconnect_reason(void)
{
	return np ? np->disconnect_reason : 0;
}

/* ---- game ---------------------------------------------------------------- */

int so_np_opponents_mainline(void)
{
	int i, mainline = 0;
	if (np == NULL || np->mu_build || np->remote_count == 0)
		return 0;	/* (YouGame's: Melee Unlocked, and Wiis) */
	for (i = 0; i < np->remote_count; i++) {
		if (np->server[i] == NULL)
			return 0;
		so_log("np: opponent %d's packets: at most %u bytes", i + 1, (unsigned)np->server[i]->mtu);
		mainline += np->server[i]->mtu == 1392;
	}
	return mainline == np->remote_count;
}

void so_np_start_game(void)
{
	u64 now = so_time_us();
	int i;
	memset(np->arrivals, 0, sizeof(np->arrivals));
	np->copy_due_us = 0;
	np->stats.pad_copies_sent = 0;
	np->game_started = 0;
	so_local_pads_reset(&np->local_pads);
	for (i = 0; i < np->remote_count; i++) {
		np->last_frame[i] = 0;
		np->last_frame_us[i] = now;
		np->last_acked[i] = 0;
		so_ack_timers_reset(&np->ack_timers[i]);
		reset_selections(&np->remote_sel[i]);
	}
	np->prep_head = np->prep_count = 0;
	reset_selections(&np->local_sel);
}

static int can_send_pads(void)
{
	return np->status != SO_NP_FAILED && np->status != SO_NP_DISCONNECTED && np->host;
}

void so_np_send_pad(const SoLocalPad *pad)
{
	so_np_queue_pad(pad);
	so_np_send_pads();
}

void so_np_queue_pad(const SoLocalPad *pad)
{
	if (!can_send_pads())
		return;
	if (pad)
		so_local_pads_push(&np->local_pads, pad);
	else
		np->stats.resends++;
}

void so_np_send_pads(void)
{
	s32 min_acked = 0x7FFFFFFF, frame;
	u64 now;
	int i, len, any = 0;
	if (!can_send_pads())
		return;

	/* Drop what every active opponent has acked. */
	for (i = 0; i < np->remote_count; i++) {
		if (!np->player_active[so_np_remote_player_idx(i)])
			continue;
		any = 1;
		if (np->last_acked[i] < min_acked)
			min_acked = np->last_acked[i];
	}
	so_local_pads_drop_acked(&np->local_pads, any ? min_acked : 0x7FFFFFFF);

	len = so_local_pads_encode(&np->local_pads, np->local_idx, np->packet, sizeof(np->packet));
	if (len <= 0)
		return;
	frame = so_local_pads_newest(&np->local_pads)->frame;
	np->last_pad_frame = frame;

	if (np->drop_pct && so_random() % 100 < np->drop_pct)
		np->stats.test_dropped++;	/* tests: lose this packet on purpose */
	else
		send_all(np->packet, (u32)len);
	np->stats.pad_packets_sent++;

	now = so_time_us();
	{
		int copies = 0;
		for (i = 0; i < 3; i++) {
			np->copies_wanted[i] = i < np->remote_count && np->remote_copies[i] ? mu_pad_copies_packet(&np->copies[i]) : 0;
			if (np->copies_wanted[i] > copies)
				copies = np->copies_wanted[i];
		}
		np->copy_due_us = 0;
		if (copies && (u32)len + 1 <= sizeof(np->copy)) {
			memcpy(np->copy, np->packet, len);
			np->copy_len = (u32)len + 1;
			np->copy_number = 1;
			np->copy_due_us = now + MU_PAD_COPY_US;
		}
	}
	np->game_started = 1;
	for (i = 0; i < np->remote_count; i++) {
		np->last_frame[i] = frame;
		np->last_frame_us[i] = now;
		so_ack_timers_push(&np->ack_timers[i], frame, now);
	}
}

int so_np_remote_pad(int remote, s32 frame, u8 *out)
{
	if (remote < 0 || remote >= np->remote_count)
		return -1;
	return so_remote_pads_get(&np->remote_pads[remote], frame, out);
}

s32 so_np_remote_head_frame(int remote)
{
	s32 so_exi_test_head(s32 head) __attribute__((weak));
	s32 head = remote >= 0 && remote < np->remote_count ? np->remote_pads[remote].head_frame : 0;
	return so_exi_test_head ? so_exi_test_head(head) : head;
}

/* The newest input that came and when (any thread, an interrupt) */
s32 so_np_remote_arrival(int remote, u32 *us)
{
	*us = np->head_us[remote];
	return np->remote_pads[remote].head_frame;
}

void so_np_remote_checksum(int remote, s32 *frame, u32 *checksum)
{
	*frame = np->checksum_frame[remote];
	*checksum = np->checksum[remote];
}

static s32 time_offset_us(int recent)
{
	s32 best = 0;
	int i, have = 0, valid;
	for (i = 0; i < np->remote_count; i++) {
		s32 offset;
		if (!np->player_active[so_np_remote_player_idx(i)])
			continue;
		offset = recent ? so_time_sync_recent(&np->time_sync[i], &valid) :
		                 so_time_sync_offset(&np->time_sync[i], &valid);
		if (!valid)
			continue;
		if (!have || offset < best)
			best = offset;
		have = 1;
	}
	return best;
}

s32 so_np_time_offset_us(void)
{
	return time_offset_us(0);
}

s32 so_np_recent_offset_us(void)
{
	return time_offset_us(1);
}

u32 so_np_ping_us(int remote)
{
	return np && remote >= 0 && remote < np->remote_count ? np->ping_us[remote] : 0;
}

u32 so_np_max_ping_us(void)
{
	u32 most = 0;
	int i;
	for (i = 0; np && i < np->remote_count && i < SO_REMOTE_MAX; i++)
		if (np->ping_us[i] > most)
			most = np->ping_us[i];
	return most;
}

u32 so_np_take_avg_ping_us(void)
{
	u32 avg = np->ping_count ? (u32)(np->ping_sum_us / np->ping_count) : 0;
	np->ping_sum_us = 0;
	np->ping_count = 0;
	return avg;
}

/* ---- menus --------------------------------------------------------------- */

void so_np_set_selections(const SoSelections *s)
{
	SoSelections *l = &np->local_sel;
	u8 *p = np->packet;
	merge_selections(l, s);
	l->player_idx = np->local_idx;
	np->copy_due_us = 0;	/* the next game's: no copy of the last one's inputs may follow it */
	p[0] = MSG_SELECTIONS;
	p[1] = l->character_id;
	p[2] = l->character_color;
	p[3] = l->is_character_selected;
	p[4] = l->player_idx;
	so_put_u16(p + 5, l->stage_id);
	p[7] = l->is_stage_selected;
	so_put_u32(p + 8, l->rng_offset);
	p[12] = l->team_id;
	p[13] = l->alt_stage_mode;
	send_all(p, 14);
}

const SoSelections *so_np_local_selections(void)
{
	return &np->local_sel;
}

const SoSelections *so_np_remote_selections(int remote)
{
	return &np->remote_sel[remote];
}

void so_np_send_chat(int message_id)
{
	u8 p[6];
	p[0] = MSG_CHAT;
	so_put_u32(p + 1, (u32)message_id);
	p[5] = np->local_idx;
	send_all(p, sizeof(p));
}

int so_np_take_mu_chat(SoMuChat *out, u8 *player_idx)
{
	if (!np || !np->mu_chat_count)
		return 0;
	*out = np->mu_chat[np->mu_chat_head];
	*player_idx = np->mu_chat_player[np->mu_chat_head];
	np->mu_chat_head = (np->mu_chat_head + 1) % 4;
	np->mu_chat_count--;
	return 1;
}

int so_np_take_chat(u8 *player_idx)
{
	int id = np->chat_message;
	*player_idx = np->chat_player;
	np->chat_message = 0;
	np->chat_player = 0;
	return id;
}

void so_np_send_connection_selected(void)
{
	u8 p = MSG_CONNECTION_SELECTED;
	np->connection_selected = 1;
	send_all(&p, 1);
}

int so_np_connection_selected(void)
{
	return np->connection_selected;
}

void so_np_send_game_prep_step(const SoGamePrepStep *s)
{
	u8 p[6];
	if (!np || !np->host)
		return;
	p[0] = MSG_GAME_PREP_STEP;
	p[1] = s->step_idx;
	p[2] = s->char_selection;
	p[3] = s->char_color_selection;
	p[4] = s->stage_selections[0];
	p[5] = s->stage_selections[1];
	send_all(p, sizeof(p));
}

int so_np_game_prep_results(u8 step_idx, SoGamePrepStep *out)
{
	if (!np)
		return -1;
	/* GetGamePrepResults: discard older steps until the wanted one. */
	while (np->prep_count > 0) {
		SoGamePrepStep *s = &np->prep[np->prep_head];
		if (s->step_idx == step_idx) {
			*out = *s;
			return 0;
		}
		np->prep_head = (np->prep_head + 1) % PREP_QUEUE;
		np->prep_count--;
	}
	return -1;
}

void so_np_send_synced_state(const SoSyncedState *s)
{
	u8 *p = np->packet;
	u32 id_len = strlen(s->match_id), n = 0, i;
	p[n++] = MSG_SYNCED_STATE;
	p[n++] = np->local_idx;
	so_put_u32(p + n, id_len);
	n += 4;
	memcpy(p + n, s->match_id, id_len);
	n += id_len;
	so_put_u32(p + n, s->game_index);
	so_put_u32(p + n + 4, s->tiebreak_index);
	so_put_u32(p + n + 8, s->seconds_remaining);
	n += 12;
	for (i = 0; i < 4; i++) {
		p[n++] = s->stocks_remaining[i];
		so_put_u16(p + n, s->current_health[i]);
		n += 2;
	}
	send_all(p, n);
}

const SoSyncedState *so_np_remote_synced_state(int remote)
{
	return &np->synced[remote];
}

void so_np_force_disconnect(u32 reason)
{
	int i;
	np->pending_reason = reason;
	np->disconnect_reason = reason;
	/* the status first: we are the one leaving, so the players marked gone
	 * below are not reported to anyone (process_drops) */
	if (np->status == SO_NP_CONNECTED)
		set_disconnected();
	for (i = 0; i < np->remote_count; i++)
		np->player_active[so_np_remote_player_idx(i)] = 0;
}

void so_np_force_disconnect_player(u8 player_idx)
{
	drop_player(player_idx);
}

s32 so_np_despawn_frame(int remote)
{
	return np && remote >= 0 && remote < np->remote_count ? np->despawn_frame[so_np_remote_player_idx(remote)] : 0;
}

void so_np_fill_dropped(s32 frame)
{
	int i;
	for (i = 0; np && i < np->remote_count; i++)
		if (np->despawn_frame[so_np_remote_player_idx(i)] != 0)
			so_remote_pads_fill(&np->remote_pads[i], frame);
}

void so_np_stats(SoNpStats *out)
{
	*out = np->stats;
}
