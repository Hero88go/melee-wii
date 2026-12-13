/* slippi_online/so_provider.c: see so_provider.h */
#include "so_provider.h"

#include <stdio.h>

SoSwitchResult so_provider_check(int off, int in_match, int have_account, int from, int to)
{
	if (off)
		return SO_SWITCH_OFF;
	if (from == to)
		return SO_SWITCH_SAME;
	if (in_match)
		return SO_SWITCH_BUSY;
	if ((to == SO_PROVIDER_SLIPPI_ID || to == SO_PROVIDER_BOTH_ID) && !have_account)
		return SO_SWITCH_NO_ACCOUNT;
	return SO_SWITCH_OK;
}

const char *so_provider_name(int provider)
{
	return provider == SO_PROVIDER_YOUGAME_ID ? "YouGame" : provider == SO_PROVIDER_BOTH_ID ? "Both" : "Slippi";
}

/* The modes the Wii plays with each service (the Online Play screen shows
 * Unranked and Direct; the boot codes lock Ranked, Teams and Party: see
 * so_client_find_match) */
#define SO_PROVIDER_MODES "Unranked, Direct"

void so_provider_hint(int provider, int have_account, char *out, int size)
{
	if (size <= 0)
		return;
	if (provider == SO_PROVIDER_YOUGAME_ID && !have_account)
		snprintf(out, (size_t)size, "YouGame: " SO_PROVIDER_MODES "  (Slippi: user.json)");
	else
		snprintf(out, (size_t)size, "%s: " SO_PROVIDER_MODES "   Z: %s", so_provider_name(provider),
			so_provider_name(!provider));
}

const char *so_provider_refusal(SoSwitchResult res)
{
	switch (res) {
	case SO_SWITCH_NO_ACCOUNT:
		return "Slippi needs user.json in apps/melee-unlocked/slippi";
	case SO_SWITCH_BUSY:
		return "Not during a match";
	default:
		return "";
	}
}
