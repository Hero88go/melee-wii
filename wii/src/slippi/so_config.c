/* slippi_online/so_config.c
 * config.ini and user.json (see so_config.h).
 */
#include "so_config.h"
#include "so_json.h"
#include "so_platform.h"
#include "so_util.h"
#include "string.h"

void so_config_defaults(SoConfig *config)
{
	memset(config, 0, sizeof(*config));
	config->input_hold = 1;
	config->pad_copies = 1;
	strlcpy(config->user_path, SO_USER_PATH, sizeof(config->user_path));
	strlcpy(config->mm_host, SO_MM_HOST_DEFAULT, sizeof(config->mm_host));
	strlcpy(config->yg_site, "https://yougame.co", sizeof(config->yg_site));
	strlcpy(config->yg_slug, "melee-unlocked", sizeof(config->yg_slug));
	strlcpy(config->yg_version, "melee-wii", sizeof(config->yg_version));
	strlcpy(config->yg_system, "linux-x64", sizeof(config->yg_system));

	config->mm_port = SO_MM_PORT_DEFAULT;
	strlcpy(config->mm_path, SO_MM_PATH_DEFAULT, sizeof(config->mm_path));
	config->mm_tls = 1;
	strlcpy(config->app_version, SO_APP_VERSION_DEFAULT, sizeof(config->app_version));
	config->boot_quiet_s = 60;
	config->selftest_stage_pause_s = 3;
	/* Above the network threads (0x78): Melee's EXI requests (the 0xB0 every
	 * frame, the replay data) are served first. A low main loop (0x30)
	 * let network work hold them for milliseconds: missed refreshes. */
	config->online_main_priority = 0x7C;
	config->online_loop_us = 200;
	config->log_port = 51450;
	config->selftest_frames = 600;
	config->chat = 1;
	config->rumble = 1;
	config->ack_delay_us = SO_AUTO_U16;
	config->pad_pacing = SO_AUTO;
	config->poll_ms = 2;
	config->wifi_rateset = SO_AUTO_U16;
	config->wifi_retry = SO_AUTO;
}

void so_config_apply_link(SoConfig *config, int detected)
{
	int link = config->connection != SO_CONNECTION_AUTO ? config->connection : detected;
	config->wifi = link == SO_CONNECTION_WIFI;
	/* The input delay goes with the connection and the opponent's ping,
	 * unless it is manual (so_client_match_delay):
	 * until there is a measured round trip, use two frames */
	config->delay = config->delay_override ? config->delay_override : so_config_auto_delay(config->wifi, 0);
	if (config->net_io == SO_NET_IO_AUTO)
		config->net_io = config->wifi ? SO_NET_IO_POLL : SO_NET_IO_THREADS;
	if (config->pad_pacing == SO_AUTO)
		config->pad_pacing = config->wifi;
	if (config->ack_delay_us == SO_AUTO_U16)
		config->ack_delay_us = config->wifi ? SO_WIFI_ACK_DELAY_US : 0;
}

/* Keep Auto fixed for the match. Unknown RTT and wireless links use two
 * frames. Early input predictions are never required for this choice. */
u8 so_config_auto_delay(int wifi, u32 ping_ms)
{
	return !wifi && ping_ms > 0 && ping_ms <= 20 ? 1 : 2;
}

/* One of `names` (index = value); "auto" is 0 in every list. */
static int parse_choice(const char *value, const char *const *names, int count, u8 *out)
{
	int i;
	for (i = 0; i < count; i++)
		if (!strcmp(value, names[i])) {
			*out = (u8)i;
			return 0;
		}
	return -1;
}

static const char *const connection_names[] = {"auto", "wired", "wifi"};
static const char *const net_io_names[] = {"auto", "threads", "poll"};

static int parse_ranged(const char *value, long min, long max, long *out)
{
	const char *end;
	long v = so_parse_long(value, &end);
	if (end == value || *end != '\0' || v < min || v > max)
		return -1;
	*out = v;
	return 0;
}

static int copy_value(char *out, int size, const char *value)
{
	if ((int)strlen(value) >= size)
		return -1;
	strlcpy(out, value, size);
	return 0;
}

/* Applies one setting; returns < 0 for a bad value or unknown key. */
static int apply(SoConfig *c, const char *key, const char *value)
{
	long v;
	if (!strcmp(key, "user_path"))
		return copy_value(c->user_path, sizeof(c->user_path), value);
	if (!strcmp(key, "mm_host"))
		return copy_value(c->mm_host, sizeof(c->mm_host), value);
	if (!strcmp(key, "online_provider")) {
		if (!strcmp(value, "yougame"))
			c->provider = 1;
		else if (!strcmp(value, "slippi"))
			c->provider = 0;
		else
			return -1;
		return 0;
	}
	if (!strcmp(key, "yougame_site"))
		return copy_value(c->yg_site, sizeof(c->yg_site), value);
	if (!strcmp(key, "yougame_slug"))
		return copy_value(c->yg_slug, sizeof(c->yg_slug), value);
	if (!strcmp(key, "yougame_build"))
		return copy_value(c->yg_build_path, sizeof(c->yg_build_path), value);
	if (!strcmp(key, "yougame_system"))
		return copy_value(c->yg_system, sizeof(c->yg_system), value);
	if (!strcmp(key, "yougame_compat"))
		return copy_value(c->yg_compat, sizeof(c->yg_compat), value);
	if (!strcmp(key, "yougame_guest")) {
		c->yg_guest = value[0] == '1';
		return 0;
	}
	if (!strcmp(key, "yougame_build_sha"))
		return copy_value(c->yg_build_sha, sizeof(c->yg_build_sha), value);
	if (!strcmp(key, "mm_path"))
		return copy_value(c->mm_path, sizeof(c->mm_path), value);
	if (!strcmp(key, "app_version"))
		return copy_value(c->app_version, sizeof(c->app_version), value);
	if (!strcmp(key, "selftest_code"))
		return copy_value(c->selftest_code, sizeof(c->selftest_code), value);
	if (!strcmp(key, "lan_ip"))
		return so_parse_ipv4(value, &c->lan_ip);
	if (!strcmp(key, "delay"))	/* (no longer a setting: input_delay) */
		return 0;
	if (!strcmp(key, "input_delay") && !strcmp(value, "auto")) {
		c->delay_override = 0;
		return 0;
	}
	if (!strcmp(key, "input_delay") && !strcmp(value, "manual")) {
		c->delay_override = SO_MANUAL_DELAY_DEFAULT;
		return 0;
	}
	if (!strcmp(key, "connection"))
		return parse_choice(value, connection_names, 3, &c->connection);
	if (!strcmp(key, "net_io"))
		return parse_choice(value, net_io_names, 3, &c->net_io);
	if (!strcmp(key, "pad_pacing") && !strcmp(value, "auto")) {
		c->pad_pacing = SO_AUTO;
		return 0;
	}
	if (!strcmp(key, "ack_delay_us") && !strcmp(value, "auto")) {
		c->ack_delay_us = SO_AUTO_U16;
		return 0;
	}
	if (!strcmp(key, "wifi_rate")) {
		static const char *const names[] = {"wii", "54", "1"};
		static const u16 rates[] = {SO_AUTO_U16, 0x0800, 0x0001};
		u8 i;
		if (parse_choice(value, names, 3, &i) < 0)
			return -1;
		c->wifi_rateset = rates[i];
		return 0;
	}
	if (!strcmp(key, "wifi_retries") && !strcmp(value, "wii")) {
		c->wifi_retry = SO_AUTO;
		return 0;
	}
	if (!strcmp(key, "log_host"))
		return so_parse_endpoint(value, &c->log_host, &c->log_port) == 0 ? 0 :
			so_parse_ipv4(value, &c->log_host);

#define RANGED(name, field, min, max) \
	if (!strcmp(key, name)) { \
		if (parse_ranged(value, min, max, &v) < 0) \
			return -1; \
		c->field = v; \
		return 0; \
	}
	RANGED("mm_port", mm_port, 1, 65535)
	RANGED("mm_tls", mm_tls, 0, 1)
	RANGED("local_port", local_port, 0, 65535)
	RANGED("log_packets", log_packets, 0, 1)
	RANGED("boot_quiet_s", boot_quiet_s, 0, 255)
	RANGED("status_beacon", status_beacon, 0, 1)
	RANGED("ack_delay_us", ack_delay_us, 0, 50000)
	RANGED("pad_pacing", pad_pacing, 0, 1)
	RANGED("poll_ms", poll_ms, 1, 20)
	RANGED("input_delay", delay_override, 1, 9)
	RANGED("delay_adjust", delay_adjust, 0, 1)
	RANGED("wifi_retries", wifi_retry, 1, 15)
	RANGED("selftest", selftest, 0, 1)
	RANGED("selftest_frames", selftest_frames, 1, 36000)
	RANGED("selftest_allow_real_mm", selftest_allow_real_mm, 0, 1)
	RANGED("selftest_async_probe", selftest_async_probe, 0, 1)
	RANGED("selftest_stage_pause_s", selftest_stage_pause_s, 1, 120)
	RANGED("diag_step_pause_ms", diag_step_pause_ms, 0, 10000)
	RANGED("selftest_memory_walk", selftest_memory_walk, 0, 1)
	RANGED("diag_main_priority", diag_main_priority, 0, 0x7F)
	RANGED("online_main_priority", online_main_priority, 0, 0x7F)
	RANGED("online_loop_us", online_loop_us, 20, 5000)
	RANGED("chat", chat, 0, 1)
	RANGED("rumble", rumble, 0, 1)
	RANGED("test_drop_pct", test_drop_pct, 0, 90)
	RANGED("input_hold", input_hold, 0, 1)
	RANGED("pad_copies", pad_copies, 0, 1)
	RANGED("test_rx_drop_pct", test_rx_drop_pct, 0, 90)
	RANGED("test_rx_delay_ms", test_rx_delay_ms, 0, 500)
	RANGED("test_late_us", test_late_us, 0, 16000)
	RANGED("test_work_us", test_work_us, 0, 16000)
	RANGED("test_lead_us", test_lead_us, 0, 40000)
	RANGED("test_spike_frames", test_spike_frames, 0, 6)
	RANGED("test_rx_stall_ms", test_rx_stall_ms, 0, 1000)
	RANGED("test_stage", test_stage, 0, 0x3F)
	RANGED("test_slow_save_us", test_slow_save_us, 0, 60000)
	RANGED("test_slow_load_us", test_slow_load_us, 0, 60000)
#undef RANGED
	return -2;
}

static char *trim(char *s)
{
	char *end;
	while (*s == ' ' || *s == '\t')
		s++;
	end = s + strlen(s);
	while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r'))
		*--end = '\0';
	return s;
}

void so_config_parse(SoConfig *config, const char *text, u32 len)
{
	char line[128];
	u32 pos = 0;
	while (pos < len) {
		u32 n = 0;
		char *key, *value, *eq;
		int res;
		while (pos < len && text[pos] != '\n') {
			if (n + 1 < sizeof(line))
				line[n++] = text[pos];
			pos++;
		}
		pos++;	/* '\n' */
		line[n] = '\0';
		if (line[0] == '#' || line[0] == ';')
			continue;
		key = trim(line);
		if (!*key)
			continue;
		eq = strchr(key, '=');
		if (!eq) {
			so_log("config: ignoring line without '=': %s", key);
			continue;
		}
		*eq = '\0';
		key = trim(key);
		value = trim(eq + 1);
		res = apply(config, key, value);
		if (res == -2)
			so_log("config: unknown setting '%s'", key);
		else if (res < 0)
			so_log("config: bad value for '%s'", key);
	}
}

/* (1.2.72) " (Wii test)" at a name's end reads " (Wii)" (owner 12-19) */
static void wii_label(char *name)
{
	static const char from[] = " (Wii test)";
	size_t n = strlen(name), f = sizeof(from) - 1;
	if (n >= f && strcmp(name + n - f, from) == 0)
		strcpy(name + n - f, " (Wii)");
}

int so_user_parse(SoUser *user, const char *text, u32 len)
{
	SoJson doc;
	memset(user, 0, sizeof(*user));
	/* A byte order mark, as Windows editors may add when the file is copied
	 * or fixed by hand: Slippi Dolphin's reader skips it too. */
	if (len >= 3 && (u8)text[0] == 0xEF && (u8)text[1] == 0xBB && (u8)text[2] == 0xBF) {
		text += 3;
		len -= 3;
	}
	if (so_json_parse(&doc, text, len) < 0 || so_json_type(&doc) != SO_JSON_OBJECT)
		return -1;
	so_json_get_string(&doc, "uid", user->uid, sizeof(user->uid), "");
	so_json_get_string(&doc, "playKey", user->play_key, sizeof(user->play_key), "");
	so_json_get_string(&doc, "connectCode", user->connect_code, sizeof(user->connect_code), "");
	so_json_get_string(&doc, "displayName", user->display_name, sizeof(user->display_name), "");
	wii_label(user->display_name);
	if (!user->uid[0] || !user->play_key[0] || !strchr(user->connect_code, '#'))
		return -2;
	return 0;
}

int so_version_newer(const char *a, const char *b)
{
	while (*a || *b) {
		unsigned long x = 0, y = 0;
		while (*a >= '0' && *a <= '9')
			x = x * 10 + (unsigned long)(*a++ - '0');
		while (*b >= '0' && *b <= '9')
			y = y * 10 + (unsigned long)(*b++ - '0');
		if (x != y)
			return x > y;
		while (*a && (*a < '0' || *a > '9'))
			a++;
		while (*b && (*b < '0' || *b > '9'))
			b++;
	}
	return 0;
}

int so_config_is_real_mm(const SoConfig *config)
{
	return strstr(config->mm_host, "slippi.gg") != NULL;
}

/* Test builds only (slippi-wii tools/sweep writes it, then restores the
 * empty default): settings compiled in, applied over config.ini, so an
 * automated test needs nothing on the SD card. */
static const char test_overrides[] =
#include "so_test_config.inc"
;

int so_config_load(SoConfig *config, SoUser *user)
{
	static char text[4096];
	int n, res;

	so_config_defaults(config);
	n = so_read_file(SO_CONFIG_PATH, text, sizeof(text) - 1);
	if (n >= 0)
		so_config_parse(config, text, (u32)n);
	if (test_overrides[0]) {
		so_config_parse(config, test_overrides, (u32)strlen(test_overrides));
		/* A test server never gets the player's own account. */
		if (!so_config_is_real_mm(config))
			strlcpy(config->user_path, SO_TEST_USER_PATH, sizeof(config->user_path));
		so_log("config: TEST BUILD: compiled-in settings over %s", SO_CONFIG_PATH);
	}

	memset(user, 0, sizeof(*user));
	n = so_read_file(config->user_path, text, sizeof(text) - 1);
	if (n < 0) {
		so_log("account: %s not found", config->user_path);
		return -1;
	}
	res = so_user_parse(user, text, (u32)n);
	memset(text, 0, sizeof(text));	/* do not leave the play key around */
	if (res < 0) {
		so_log("account: %s is not a valid Slippi user.json", config->user_path);
		return -2;
	}
	/* Never the play key itself. */
	so_log("account: %s (%s), play key %d chars", user->connect_code, user->display_name,
		(int)strlen(user->play_key));
	return 0;
}
