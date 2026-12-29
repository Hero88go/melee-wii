/* One Wii client's YouGame search (so_yg.c + so_ygws.c, unchanged) on the
 * host: STUN-less (LAN address only), against a test site (yg_fixture.py).
 * Acts as the player: when the sign-in code shows, searches again. On a
 * match, prints it, then proves the punched path with 20 numbered datagrams
 * each way and prints the round-trip times.
 *
 * usage: yg_e2e SITE PORT BUILD_SHA [direct CODE | ranked WINNERS]
 * ranked: the Ranked queue, then a set played as the game would tell it to
 * so_ygws (each game's start with its key, then its outcome): WINNERS the
 * ports that win each game, "1" or "2" a game, "0" a void one, "q" this
 * side quits there (e.g. "121", "11", "1q").
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "so_config.h"
#include "so_platform.h"
#include "so_socket.h"
#include "so_util.h"
#include "so_yg.h"
#include "so_ygws.h"

int main(int argc, char **argv)
{
	SoConfig cfg;
	SoSearch search;
	SoMmServers servers;
	u16 port;
	u32 start, retries = 0;
	if (argc < 4)
		return 2;
	port = (u16)atoi(argv[2]);
	so_config_defaults(&cfg);
	strlcpy(cfg.yg_site, argv[1], sizeof(cfg.yg_site));
	strlcpy(cfg.yg_build_sha, argv[3], sizeof(cfg.yg_build_sha));
	strlcpy(cfg.yg_version, "melee-wii-test", sizeof(cfg.yg_version));
	cfg.provider = SO_PROVIDER_YOUGAME;
	/* live tests on the real site: YG_GUEST=1 (no sign-in), YG_COMPAT (a pool of their own), YG_NO_SHA=1
	 * the Wii build's hash, which no build row names: the stand-in build */
	if (getenv("YG_GUEST"))
		cfg.yg_guest = 1;
	if (getenv("YG_COMPAT"))
		strlcpy(cfg.yg_compat, getenv("YG_COMPAT"), sizeof(cfg.yg_compat));
	memset(&search, 0, sizeof(search));
	memset(&servers, 0, sizeof(servers));
	search.mode = SO_MODE_UNRANKED;
	if (argc > 5 && !strcmp(argv[4], "ranked"))
		search.mode = SO_MODE_RANKED;
	/* Doubles (so_yg_dbl.h): the home, its search, the match room's setup, then a punch to each other seat */
	if (argc > 4 && !strcmp(argv[4], "doubles")) {
		search.mode = SO_MODE_TEAMS;
		so_yg_doubles_pick(argc > 5 ? atoi(argv[5]) : 2, 0);
	}
	if (argc > 5 && !strcmp(argv[4], "direct")) {
		/* the code as the game hands it over: full-width Shift-JIS */
		const char *c = argv[5];
		int n = 0;
		search.mode = SO_MODE_DIRECT;
		for (; *c && n + 2 <= SO_CONNECT_CODE_MAX; c++) {
			u16 w = *c >= 'A' && *c <= 'Z' ? 0x8260 + (*c - 'A') : *c >= '0' && *c <= '9' ? 0x824F + (*c - '0') : 0x8194;
			search.connect_code[n++] = (u8)(w >> 8);
			search.connect_code[n++] = (u8)w;
		}
		search.connect_code_len = (u8)n;
	}
	if (so_socket_open(port) < 0) {
		printf("bind failed\n");
		return 2;
	}
	so_yg_start(&cfg, &search, &servers, port);
	start = so_time_ms();
	while (so_time_ms() - start < 60000) {
		so_yg_poll();
		if (so_yg_state() == SO_MM_ERROR) {
			if (strncmp(so_yg_error(), "YouGame: go to", 14) == 0 && retries++ < 10) {
				printf("[%u] shown on the TV: %s\n", port, so_yg_error());
				so_sleep_us(1500000);	/* the player approves on a phone */
				so_yg_start(&cfg, &search, &servers, port);
				continue;
			}
			if (getenv("YG_PASS") && strstr(so_yg_error(), "has a password")) {
				/* the player searches again and types the password (capitals, as the Wii's code entry) */
				const char *w = getenv("YG_PASS");
				int k = 0;
				printf("[%u] ASKED: %s\n", port, so_yg_error());
				for (; *w && k + 1 < (int)sizeof(search.connect_code); w++) {
					u16 z = (u16)(*w >= 'A' ? 0x8260 + (*w - 'A') : 0x824F + (*w - '0'));
					search.connect_code[k++] = (u8)(z >> 8);
					search.connect_code[k++] = (u8)z;
				}
				search.connect_code_len = (u8)k;
				unsetenv("YG_PASS");
				so_yg_stop();
				so_yg_start(&cfg, &search, &servers, port);
				continue;
			}
			printf("[%u] ERROR: %s\n", port, so_yg_error());
			return 1;
		}
		if (so_yg_state() == SO_MM_MATCHED && search.mode == SO_MODE_TEAMS) {
			/* every other port: 20 numbered pings each, answered over the punched path */
			const SoMatchResult *r = so_yg_result();
			const SoYgdPlan *plan = so_yg_doubles_plan();
			u32 got[SO_MAX_PLAYERS] = {0}, sent = 0, last = 0, t0 = so_time_ms();
			int i, ok = 1;
			printf("[%u] MATCHED doubles match=%s me=port%d of %d host=%d stage=%d\n", port, r->match_id,
				r->local_player_index + 1, r->player_count, r->is_host, plan ? plan->stage : -1);
			for (i = 0; plan && i < plan->ports; i++)
				printf("[%u] port %d: %s team %d char %d%s\n", port, i + 1, plan->port[i].id, plan->port[i].team,
					plan->port[i].ch, i == r->local_player_index ? " (me)" : "");
			while (so_time_ms() - t0 < 4000) {
				u8 b[16];
				u32 a;
				u16 p;
				int n;
				if (sent < 20 && so_time_ms() - last >= 20) {
					for (i = 0; i < r->player_count; i++) {
						if (i == r->local_player_index)
							continue;
						b[0] = 'P';
						b[1] = (u8)r->local_player_index;
						so_socket_send(r->players[i].addr, r->players[i].udp_port, b, 2);
					}
					sent++;
					last = so_time_ms();
				}
				so_sleep_us(2000);
				while ((n = so_socket_receive(&a, &p, b, sizeof(b), NULL)) > 0) {
					if (b[0] == 'P' && n == 2) {
						b[0] = 'R';
						b[1] = (u8)r->local_player_index;
						so_socket_send(a, p, b, 2);
					} else if (b[0] == 'R' && n == 2 && b[1] < SO_MAX_PLAYERS) {
						got[b[1]]++;
					}
				}
			}
			for (i = 0; i < r->player_count; i++) {
				char ip[16];
				if (i == r->local_player_index)
					continue;
				so_format_ipv4(r->players[i].addr, ip, sizeof(ip));
				printf("[%u] port %d at %s:%u: %u/20 pongs\n", port, i + 1, ip, (unsigned)r->players[i].udp_port, got[i]);
				if (got[i] < 18)
					ok = 0;
			}
			printf("[%u] doubles path: %s\n", port, ok ? "ok" : "FAIL");
			so_yg_stop();
			so_sleep_us(500000);
			return ok ? 0 : 1;
		}
		if (so_yg_state() == SO_MM_MATCHED) {
			const SoMatchResult *r = so_yg_result();
			const SoMmPlayer *o = &r->players[1 - r->local_player_index];
			char ip[16];
			u32 i, got = 0, rtt_sum = 0, rtt_max = 0, pings;
			u32 sent_at[3000], last_sent = 0, late = 0;
			u8 answered[3000] = {0};
			so_format_ipv4(o->addr, ip, sizeof(ip));
			printf("[%u] MATCHED match=%s me=port%d host=%d opponent=%s at %s:%u\n", port, r->match_id,
				r->local_player_index + 1, r->is_host, o->display_name, ip, (unsigned)o->udp_port);
			/* the path the netplay will use: ping/pong both ways */
			{
				const char *e = getenv("YG_PINGS");
				pings = e ? (u32)atoi(e) : 20;
			}
			if (!pings || pings > 3000)
				return 1;
			/* Keep both peers answering while the last relay round trips
			 * complete. Sleeping after printing the result lost those replies. */
			i = 0;
			while (i < pings || so_time_ms() - last_sent < 1500) {
				u8 b[64];
				u32 a, sent = so_time_ms(), now;
				u16 p;
				int n;
				if (i < pings && (!i || sent - last_sent >= 20)) {
					b[0] = 'P';
					memcpy(b + 1, &sent, 4);
					sent_at[i++] = last_sent = sent;
					so_socket_send(o->addr, o->udp_port, b, 5);
				}
				so_sleep_us(2000);
				while ((n = so_socket_receive(&a, &p, b, sizeof(b), NULL)) > 0) {
					if (b[0] == 'P' && n == 5) {
						b[0] = 'R';
						so_socket_send(a, p, b, 5);
					} else if (b[0] == 'R' && n == 5) {
						u32 then, j;
						memcpy(&then, b + 1, 4);
						now = so_time_ms();
						for (j = i; j && sent_at[j - 1] != then; --j) {}
						if (!j || answered[j - 1])
							continue;
						answered[j - 1] = 1;
						if (i == pings && now - last_sent > 20)
							late++;
						rtt_sum += now - then;
						if (now - then > rtt_max)
							rtt_max = now - then;
						got++;
					}
				}
			}
			printf("[%u] replies beyond final 20 ms window: %u\n", port, late);
			for (i = 0; i < pings; ++i)
				if (!answered[i])
					printf("[%u] missing probe %u of %u\n", port, i + 1, pings);
			printf("[%u] path: %u/%u pongs, rtt avg %u ms max %u ms\n", port, got, pings, got ? rtt_sum / got : 0, rtt_max);
			if (search.mode == SO_MODE_RANKED) {
				/* the set: each game started (its key as both games agreed it) and
				 * ended, about as fast as the room answers */
				const char *w = argv[5];
				char score[48] = {0}, key[48];
				if (!so_ygws_ranked_status(NULL, 0, NULL)) {
					fprintf(stderr, "ERROR: expected a ranked room\n");
					return 1;
				}
				int g, over = 0;
				for (g = 0; w[g] && !over; g++) {
					SoYgrGame game;
					if (w[g] == 'q') {
						printf("[%u] ranked: quitting before game %d\n", port, g + 1);
						so_ygws_ranked_quit();
						break;
					}
					so_ygr_game_key(0x1000 + g, 31, key, sizeof(key));
					so_ygws_ranked_game_start(key);
					so_sleep_us(800000);
					so_ygr_game_outcome(&game, 2, -1, w[g] == '0' ? -1 : w[g] - '1');
					game.stage = 31;
					game.frames = 3600;
					so_ygws_ranked_game_end(&game);
					so_sleep_us(1500000);	/* the room settles the game */
					so_ygws_ranked_status(score, sizeof(score), &over);
					printf("[%u] ranked: after game %d: %s\n", port, g + 1, score);
				}
				so_ygws_ranked_status(score, sizeof(score), &over);
				printf("[%u] RANKED %s (over %d)\n", port, score, over);
				so_yg_stop();	/* leaving: the room's result first (the drain) */
				/* (a set left undecided waits for the room's leave rule: up to the drain) */
				so_sleep_us(over ? 6000000 : 22000000);
				so_ygws_ranked_status(score, sizeof(score), &over);
				printf("[%u] RANKED after leaving: %s (over %d)\n", port, score, over);
				return 0;
			}
			so_yg_stop();
			so_sleep_us(300000);
			return got ? 0 : 1;
		}
		so_sleep_us(5000);
	}
	printf("[%u] TIMEOUT state %d\n", port, so_yg_state());
	return 1;
}
