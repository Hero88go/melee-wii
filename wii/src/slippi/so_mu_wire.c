/* slippi_online/so_mu_wire.c
 * Melee Unlocked's build and chat messages (see so_mu_wire.h). No networking.
 */
#include "so_mu_wire.h"
#include "string.h"

u32 so_mu_build_msg(u8 *out, u32 cap, u8 player_idx, const char *digest, u8 caps4)
{
	u32 n = 0, i, dlen = digest ? (u32)strlen(digest) : 0;
	if (dlen != 0 && dlen != 64)
		return 0;
	static const char platform[]="Melee for the Wii";
    if (cap < 16 + sizeof(platform)-1 + dlen)
		return 0;
	out[n++] = SO_MU_MSG_BUILD;
	out[n++] = 'M';
	out[n++] = 'U';
	out[n++] = 'B';
	out[n++] = 1;	/* version */
	out[n++] = player_idx;
	out[n++] = 0;	/* mod view: retail */
	out[n++] = 0;	/* fingerprint: none */
	out[n++] = sizeof(platform)-1; memcpy(out+n,platform,sizeof(platform)-1); n+=sizeof(platform)-1;
	/* caps: no early inputs, no pre-match pings, not the Static engine, no
	 * setup hash, no pick previews; bit 3 when the rules digest follows */
	out[n++] = dlen ? SO_MU_CAPS_RULES_DIGEST : 0;
	for (i = 0; i < dlen; i++)
		out[n++] = (u8)digest[i];
	out[n++] = 0;	/* no shield colour of its own */
	out[n++] = SO_MU_CAPS2_LAYOUT;
	out[n++] = 0;	/* caps3: no Squad Strike, warm-up, pause rule or arena */
	out[n++] = 0;	/* port colours: none picked */
	out[n++] = 0;
	out[n++] = caps4;
	return n;
}

/* One code point from s (advancing *i), or -1 for a byte that starts no valid
 * sequence (*i then moves one byte): chat_wire.h next_code_point. */
static long next_code_point(const u8 *s, u32 len, u32 *i)
{
	static const long least[4] = { 0, 0x80, 0x800, 0x10000 };
	u8 c = s[*i];
	int n, k;
	long cp;
	if (c < 0x80) {
		(*i)++;
		return c;
	}
	if ((c & 0xE0) == 0xC0) {
		n = 1;
		cp = c & 0x1F;
	} else if ((c & 0xF0) == 0xE0) {
		n = 2;
		cp = c & 0x0F;
	} else if ((c & 0xF8) == 0xF0) {
		n = 3;
		cp = c & 0x07;
	} else {
		(*i)++;
		return -1;
	}
	for (k = 1; k <= n; k++) {
		if (*i + (u32)k >= len || (s[*i + (u32)k] & 0xC0) != 0x80) {
			(*i)++;
			return -1;
		}
		cp = (cp << 6) | (s[*i + (u32)k] & 0x3F);
	}
	if (cp < least[n] || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
		(*i)++;
		return -1;
	}
	*i += (u32)n + 1;
	return cp;
}

int so_mu_chat_decode(const u8 *data, u32 len, SoMuChat *out)
{
	u32 n, i, o = 0;
	if (!data || !out || len < SO_MU_CHAT_HEADER || data[0] != 'M' || data[1] != 'U' || data[2] != 'T' || data[3] != 1)
		return -1;
	if (data[4] & ~1u)
		return -1;	/* a flag this layout does not know */
	if (data[5] >= 6)
		return -1;
	n = ((u32)data[9] << 8) | data[10];
	if (n == 0 || n > SO_MU_CHAT_MAX_BYTES || len != SO_MU_CHAT_HEADER + n)
		return -1;
	memset(out, 0, sizeof(*out));
	out->team = data[4] & 1;
	out->sender = data[5];
	out->to = data[6];
	out->seq = (u16)((data[7] << 8) | data[8]);
	data += SO_MU_CHAT_HEADER;
	for (i = 0; i < n && o + 1 < sizeof(out->text);) {
		long cp = next_code_point(data, n, &i);
		if (cp < 0)
			return -1;	/* the sender sanitizes: an invalid byte is a bad line */
		out->text[o++] = cp >= 0x20 && cp < 0x7F ? (char)cp : cp == '\t' ? ' ' : '?';
	}
	out->text[o] = '\0';
	return o ? 0 : -1;
}

int so_mu_badge(const char *code)
{
	char c[16];
	int i;
	if (!code)
		return 0;
	for (i = 0; code[i] && i < (int)sizeof(c) - 1; i++)
		c[i] = code[i] >= 'a' && code[i] <= 'z' ? (char)(code[i] - 32) : code[i];
	c[i] = '\0';
	if (strcmp(c, "DEV-A#000") == 0 || strcmp(c, "DEV-B#000") == 0)
		return 1;
	if (strcmp(c, "DEV-C#000") == 0) return 4;
	return strcmp(c, "DEV-D#000") == 0 ? 2 : 0;
}
