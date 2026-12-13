/* slippi_online/so_yg_msg.h
 * YouGame online play, as Melee Unlocked plays it over its own UDP: the
 * messages only (no networking; unit-tested on the host and big-endian).
 *
 * Wire facts, from Melee Unlocked's port/runtime/hle (yougame_link.cpp,
 * yougame_udp.h, yougame_transport.h, yougame_compatibility.h) and
 * yougame-native's online/src (host.cpp, rooms.cpp, match.cpp):
 *  - room key "mu-any-p2" (a Source port with no mods; Direct/Unranked);
 *  - a seat without YouGame links sends links:false and every seat of the
 *    match plays over its own UDP, its addresses (LAN, STUN) and a token
 *    passed point to point in a "mu-cand" v2 room message;
 *  - probes are 14 bytes, "YGP2", type, the token as an x86 PC writes a
 *    uint64 (little-endian), the sender's port 1-6;
 *  - seat 0 is the decider and names the match ("yg-" + 16 hex).
 */
#ifndef SO_YG_MSG_H
#define SO_YG_MSG_H
#include "global.h"
#include "so_json.h"

/* Melee Unlocked's room keys as its releases make them (yougame_squad.h
 * compatibility: every key from a Squad Strike build ends in "-sq", and its
 * releases are such builds). Without the "-sq" the Wii met only other Wiis.
 * Unranked and Direct share one; checked against Melee Unlocked's own code by
 * tests/host/yg_mu_ext_check.cpp. */
#define SO_YG_COMPAT "mu-any-p2-sq"
/* Ranked's room key: Melee Unlocked's key with its
 * vanilla ranked rules' digest (yougame_ranked_rules.h vanilla(), through
 * branch_digest: YOUGAME_RANKED_BRANCH is ON in its releases). Checked
 * against Melee Unlocked's own code by tests/host/yg_mu_ranked_key.cpp. */
#define SO_YG_COMPAT_RANKED "mu-any-p2-rb58b00f4-sq"
#define SO_YG_PROBE_LEN 14
#define SO_YG_PROBE 0
#define SO_YG_ACK 1
#define SO_YG_MAX_SEATS 6

/* A probe or ack from port `from_port` (1-6) carrying `token`. */
void so_yg_probe_build(u8 out[SO_YG_PROBE_LEN], u8 type, u64 token, u8 from_port);
/* Returns 0 and fills the fields for a well-formed probe, < 0 otherwise. */
int so_yg_probe_parse(const u8 *data, u32 len, u8 *type, u64 *token, u8 *player);

void so_yg_hex64(u64 v, char out[17]);
/* Hex digits (up to 16) to a number; 0 for anything else. */
u64 so_yg_parse_hex64(const char *text);

/* Where a ticket opens first, from its payload (base64url before the '.'):
 * returns 1 with the room code in `room` (payload "c"), 0 for the queue
 * (/match), < 0 when it is not a ticket. */
int so_yg_ticket_path(const char *ticket, char *room, int room_size);

/* POST /api/multiplayer/ticket's body for a 1v1 search (Unranked queue, or
 * a room by its code, or Direct: `direct` names the opponent's code, as
 * both players name each other; or Ranked: the ranked queue and Melee
 * Unlocked's set contract, ranked::set_contract). `stand_in`: the site stood
 * Melee Unlocked's live build in for this copy (copy_by listing, host.cpp);
 * `guest`: no sign-in (anonymous). Returns the length or < 0. */
int so_yg_ticket_body(char *out, int size, const char *slug, const char *build, const char *player_id,
	const char *name, const char *version, const char *compat, const char *room, const char *direct, int ranked,
	int stand_in, int guest);
/* The ticket's answer carries Ranked's best-of-3 contract back
 * (ranked::set_contract_matches): 1, else 0. */
int so_yg_ticket_contract_ok(const SoJson *answer);

/* The room message carrying our candidate to connection `to`. */
int so_yg_cand_msg(char *out, int size, const char *to, const char *compat, const char *code, const char *match,
	const char *lan, const char *ext, u64 token);

typedef struct {
	char id[64];
	char conn[64];
	char name[48];
	int slot;	/* 0-based */
} SoYgSeat;

/* welcome/join/leave: the room's participants (localIndex 0 only). Returns
 * how many, or < 0 when the frame has none. `me` is filled from a welcome. */
int so_yg_roster(const SoJson *frame, SoYgSeat *seats, int max, char *me, int me_size);

typedef struct {
	char from[64];
	char code[24];
	char match[40];
	char slippi[17];
	u32 lan_addr, ext_addr;	/* network byte order; 0: none */
	u16 lan_port, ext_port;
	u64 token;	/* theirs: their probes to us carry it */
} SoYgCand;

/* A room frame {t:"msg",from,d:{kind:"mu-cand",v:2,...}}: returns 1 with
 * `out` filled, 0 for another frame, < 0 (error text) for a candidate we
 * cannot play: another compatibility key, or no token (a links seat). */
int so_yg_cand_parse(const SoJson *frame, const char *compat, SoYgCand *out, char *error, int error_size);

/* The room relay's frame (yougame_room_relay.h frames()):
 * {"t":"msg","d":{"k":"mu.relay","s":<from>,"p":[[<to>,"<base64>"],...]}}.
 * so_yg_relay_add appends one datagram (starting the frame at len 0) and
 * returns the new length, or < 0 when it does not fit; so_yg_relay_end
 * closes it. */
int so_yg_relay_add(char *frame, int len, int size, int from_port, int to_port, const u8 *data, u32 n);
int so_yg_relay_end(char *frame, int len, int size);
/* Calls `fn` for each datagram in a relay frame addressed to `me`; returns
 * the sender's port, 0 for another frame, < 0 for a malformed one. */
int so_yg_relay_parse(const SoJson *frame, int me, void (*fn)(int from, const u8 *data, u32 n, void *ctx), void *ctx);
/* Strict padded base64 (room_relay::unb64). Returns the length or < 0. */
int so_yg_unb64(const char *s, int n, u8 *out, int max);
/* {"t":"linkReport",...} as Melee Unlocked sends it for own UDP. */
int so_yg_link_report(char *out, int size, int ok, const char *via, u32 ms);

/* Device-code sign-in answer: returns 0 when it has device_code and
 * user_code. */
typedef struct {
	char device[128];
	char user[24];
	char verify[96];
	char verify_complete[128];	/* the link with the code in it (a QR code of it) */
	u32 expires_s, interval_s;
} SoYgDeviceCode;
int so_yg_device_code_parse(const char *text, u32 len, SoYgDeviceCode *out);

/* application/x-www-form-urlencoded value. */
int so_yg_form_escape(const char *in, char *out, int size);
#endif
