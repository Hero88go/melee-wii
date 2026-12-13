/* so_provider.c: the Slippi / YouGame switch of the Online Play screen's Z
 * (wii/src/online_switch.c), its refusals and its line. */
#include <stdio.h>
#include <string.h>

#include "so_provider.h"

static int fails;

#define CHECK(cond)                                                        \
	do {                                                               \
		if (!(cond)) {                                             \
			printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
			fails++;                                           \
		}                                                          \
	} while (0)

int main(void)
{
	char line[64];
	const int S = SO_PROVIDER_SLIPPI_ID, Y = SO_PROVIDER_YOUGAME_ID;

	/* off, in a match, account, from, to */
	CHECK(so_provider_check(0, 0, 1, S, Y) == SO_SWITCH_OK);
	CHECK(so_provider_check(0, 0, 1, Y, S) == SO_SWITCH_OK);
	CHECK(so_provider_check(0, 0, 0, S, Y) == SO_SWITCH_OK);	/* YouGame signs in itself */
	CHECK(so_provider_check(0, 0, 0, Y, S) == SO_SWITCH_NO_ACCOUNT);
	CHECK(so_provider_check(0, 1, 1, Y, S) == SO_SWITCH_BUSY);
	CHECK(so_provider_check(0, 1, 1, S, Y) == SO_SWITCH_BUSY);
	CHECK(so_provider_check(1, 0, 1, S, Y) == SO_SWITCH_OFF);
	CHECK(so_provider_check(0, 0, 1, Y, Y) == SO_SWITCH_SAME);
	CHECK(so_provider_check(0, 1, 0, S, S) == SO_SWITCH_SAME);	/* Z twice in a match: nothing */
	/* Unranked's slider: Both needs Slippi's account too */
	CHECK(so_provider_check(0, 0, 1, Y, SO_PROVIDER_BOTH_ID) == SO_SWITCH_OK);
	CHECK(so_provider_check(0, 0, 0, Y, SO_PROVIDER_BOTH_ID) == SO_SWITCH_NO_ACCOUNT);
	CHECK(so_provider_check(0, 1, 1, Y, SO_PROVIDER_BOTH_ID) == SO_SWITCH_BUSY);
	CHECK(strcmp(so_provider_name(SO_PROVIDER_BOTH_ID), "Both") == 0);

	so_provider_hint(Y, 1, line, sizeof(line));
	CHECK(strcmp(line, "YouGame: Unranked, Direct   Z: Slippi") == 0);
	so_provider_hint(S, 1, line, sizeof(line));
	CHECK(strcmp(line, "Slippi: Unranked, Direct   Z: YouGame") == 0);
	CHECK(strlen(line) <= 46);
	so_provider_hint(Y, 0, line, sizeof(line));
	CHECK(strstr(line, "user.json") != NULL);
	/* the screen's line fits in 46 characters (online_switch.c's OSD_W is wider) */
	CHECK(strlen(line) <= 46);
	CHECK(strlen(so_provider_refusal(SO_SWITCH_NO_ACCOUNT)) <= 46);
	CHECK(strlen(so_provider_refusal(SO_SWITCH_BUSY)) <= 46);
	CHECK(so_provider_refusal(SO_SWITCH_OK)[0] == '\0');
	/* tiny buffers stay terminated */
	so_provider_hint(Y, 1, line, 4);
	CHECK(strlen(line) == 3);

	if (fails == 0)
		printf("yg provider switch: ok\n");
	return fails != 0;
}
