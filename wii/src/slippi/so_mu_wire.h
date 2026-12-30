/* slippi_online/so_mu_wire.h
 * Melee Unlocked's own netplay messages, as far as a Wii speaks them in a
 * YouGame match (port/runtime/hle/slippi_net.h, chat_wire.h; GPL-2.0-or-later):
 *  - 0xE0 the build message: who this side is and what it takes. Melee
 *    Unlocked sends its chat lines only to a peer whose build says so, and
 *    in YouGame Ranked it plays only a peer whose build carries the same
 *    ranked rules digest (yougame_ranked_rules.h peer_verdict).
 *  - 0xEC a chat line ('M' 'U' 'T'), read here and shown on the Wii.
 * Slippi Dolphin logs both ids as unknown and ignores them. No networking:
 * tested on the host against Melee Unlocked's own parsers.
 */
#ifndef SO_MU_WIRE_H
#define SO_MU_WIRE_H
#include "global.h"

#define SO_MU_MSG_BUILD 0xE0
#define SO_MU_MSG_EARLY 0xE1	/* Melee Unlocked's early inputs: 'M' 'U' 'E' 1, port, target frame, 8 pad bytes */
#define SO_MU_CAPS_EARLY 0x01	/* build caps: takes early inputs */
#define SO_MU_MSG_CHAT 0xEC
#define SO_MU_MSG_VOICE 0xED
#define SO_MU_MSG_SETUP_HASH 0xE6	/* mu_setup_hash.h: 'M' 'U' 'H' 1, port, inputs, setup (u64 big-endian) */
#define SO_MU_CAPS3_SETUP_HASH 0x08	/* caps3: sends 0xE6 and waits for the others' (slippi_net.cpp: caps3 0x08 is MU_SETUP_HASH_CAP) */
#define SO_MU_CAPS2_FRIENDS_LOBBY 0x01	/* caps2: plays the Friends lobby's frozen setup (mu_friends_lobby.h) */

/* the build's first capability byte: bit 3, a ranked rules digest follows */
#define SO_MU_CAPS_RULES_DIGEST 0x08
/* caps2 0x80: no feature (every bit below it is one); only a non-zero caps2
 * makes Melee Unlocked read on to caps3, the colours and caps4 */
#define SO_MU_CAPS2_LAYOUT 0x80
#define SO_MU_CAPS4_VOICE 0x02
#define SO_MU_CAPS4_CHAT 0x40
#define SO_MU_CAPS5_PAD_COPIES 0x40	/* caps5: takes each pad packet twice, and sends its own twice to a peer that set it */

/* Ranked's rules digest (yougame_ranked_rules.h vanilla(), branch_digest:
 * YOUGAME_RANKED_BRANCH ON in Melee Unlocked's releases); its first 8 digits
 * name Ranked's room (SO_YG_COMPAT_RANKED). */
#define SO_MU_RANKED_DIGEST "b58b00f4f006b56685799f6be3c9c3bfa8f2f31880883f615776d0a0932845fd"

/* The build message from player `player_idx`: retail (no mod), `digest` (64
 * hex) for Ranked or NULL, `caps4` what this side takes. Returns the length,
 * or 0 when `cap` is too small. */
u32 so_mu_build_msg(u8 *out, u32 cap, u8 player_idx, const char *digest, u8 caps4);

#define SO_MU_CHAT_HEADER 11
#define SO_MU_CHAT_MAX_BYTES 480	/* 120 characters of UTF-8 */
#define SO_MU_CHAT_TEXT 128	/* what the Wii shows: 120 characters, ASCII */

typedef struct {
	u8 team, sender, to;	/* sender: the port 0-5; to: a bit a port, 0 everyone */
	u16 seq;
	char text[SO_MU_CHAT_TEXT];	/* as the Wii's font shows it */
} SoMuChat;

/* A chat line after its message id (chat_wire.h decode: version 1, known
 * flags, a sender port, the length matching, a non-empty text). The text is
 * made ASCII for Melee's font: other characters become '?', and fighter
 * icons stay their ":fox:" codes. Returns 0 or < 0. */
int so_mu_chat_decode(const u8 *data, u32 len, SoMuChat *out);

/* The DEV badge (Melee Unlocked's h_player_badge): by the connect code
 * matchmaking named for the port, never a display name: 1 the owner's look,
 * 2 Seimi's, 0 none. */
int so_mu_badge(const char *connect_code);
#endif
