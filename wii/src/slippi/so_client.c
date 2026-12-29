/* slippi_online/so_client.c
 * Lifecycle and network thread (see so_client.h).
 *
 * Search flow, as in SlippiMatchmaking: matchmaking, then netplay on the
 * same port. If the opponents cannot be reached within 8 s, search again
 * (Teams gives up instead). Unlike Dolphin, which picks a new random port per
 * ticket unless its port is forced, the port stays the same for the session.
 */
#define SO_FILE_ID "client"
#include "so_suggest.h"
#include "so_client.h"
#include "so_ygws.h"
#include "so_alloc.h"
#include "so_diag.h"
#include "so_exi.h"
#include "so_files.h"
#include "so_link.h"
#include "so_logsend.h"
#include "so_platform.h"
#include "so_selftest.h"
#include "so_socket.h"
#include "so_util.h"
#include "so_yg.h"
#include "so_provider.h"
#include "so_dual.h"
#include "string.h"
#include "enet/enet.h"
static void lock_c(void);
static void unlock_c(void);

static void load_rumble(void);
static void load_delay(void);
static void save_delay(void);

extern char __slippi_online_stack_addr, __slippi_online_stack_size;

#define NET_THREAD_PRIORITY 0x78
#define SERVICE_US 5000	/* ENet timers while active; datagrams wake us at once */
#define IDLE_US 100000
#define STATUS_PERIOD_MS 1000
#define LOG_PERIOD_MS 250
/* Pad pacing: the longest a pad packet waits for IOS to finish the previous
 * datagram (two frames), and how often the held packet is looked at. */
#define PAD_HOLD_MAX_US 33000
#define PAD_HOLD_CHECK_US 2000
/* Wi-Fi joins the access point and gets its address seconds after IOS
 * starts; a search waits this long for one, then retries the server's name. */
#define LINK_WAIT_MS 20000 /* 12-13: a Wi-Fi Wii had no address after 10 s; real Wiis take 4-7 s to start */
#define LINK_WAIT_STEP_US 250000
#define RESOLVE_ATTEMPTS 3
#define RESOLVE_RETRY_US 1000000

static struct {
	SoConfig config;
	SoUser user;
	SoMutex lock;
	SoEvent wake;
	SoClientState state;
	char error[128];
	SoSearch search;
	u8 search_requested;
	u8 cancel_requested;
	u16 port;
	u32 searches;	/* tickets this search, including retries */
	SoMatchResult match;
	u32 status_ms;
	u32 log_sent_ms;
	u32 init_ms;
	int main_priority;	/* as last set (SO_MAIN_THREAD_PRIORITY at start) */
	u8 game_asked;	/* the game has asked for a match: boot is over */
	u8 link;	/* SoLink: the connection the Wii's settings select */
	u8 pads_held;	/* pad pacing: pads queued in netplay, not sent yet */
	u64 pads_held_us;	/* since when */
} c;

/* Set by the launcher's "YouGame Online" (so_wii.c) before so_client_init */
static u8 s_provider;
static char s_yg_build[64];
static u8 s_have_account;	/* user.json loaded: Slippi's matchmaking can be used */
static u8 s_page;	/* the Online Play page (Z): SO_PROVIDER_* */
static s8 s_doubles;	/* the Online menu chose Doubles (or Ranked Doubles): Unranked's select searches YouGame Doubles */
static s8 s_unranked = -1;	/* Unranked's slider: SO_PROVIDER_* (Both too), or -1 the page's */
/* Both Unranked (so_dual.h): this search is the two services' */
static u8 s_dual_on;
static SoDual s_dual;
static SoMmServers s_dual_servers;
_Static_assert((int)SO_MM_IDLE == SO_DUAL_MM_IDLE && (int)SO_MM_STUN == SO_DUAL_MM_STUN &&
	(int)SO_MM_CONNECTING == SO_DUAL_MM_CONNECTING && (int)SO_MM_SEARCHING == SO_DUAL_MM_SEARCHING &&
	(int)SO_MM_MATCHED == SO_DUAL_MM_MATCHED && (int)SO_MM_ERROR == SO_DUAL_MM_ERROR, "so_dual.h's states");

void so_client_set_provider(int provider, const char *build_path)
{
	s_provider = (u8)provider;
	strlcpy(s_yg_build, build_path ? build_path : "", sizeof(s_yg_build));
}

static int yougame(void)
{
	return c.config.provider == SO_PROVIDER_YOUGAME;
}

static const char *const state_names[] = {
	"off", "idle", "searching", "connecting", "connected", "disconnected", "error", "in the room",
};

const char *so_client_state_name(SoClientState state)
{
	return (unsigned)state < sizeof(state_names) / sizeof(state_names[0]) ? state_names[state] : "?";
}

/* While searching or playing, the kernel's main loop runs below IOS's
 * network module (online_main_priority); otherwise at its usual 0x50. */
volatile u32 so_main_loop_sleep_us = 20;

/* Pads from the EXI device (main thread) to the network thread: one
 * producer, one consumer, no lock. */
#define PAD_QUEUE 32
typedef struct {
	SoLocalPad pad;
	u8 has_pad;
	u64 queued_us;
} QueuedPad;
static QueuedPad *pad_queue;	/* on the online heap (the kernel's bss is full) */
static volatile u32 pad_head, pad_tail;
static u32 pad_latency_max;

void so_client_queue_pad(const SoLocalPad *pad)
{
	u32 h = pad_head;
	if (!pad_queue || h - pad_tail >= PAD_QUEUE)
		return;	/* the network thread is far behind; it resends what is not acked */
	pad_queue[h % PAD_QUEUE].has_pad = pad != NULL;
	if (pad)
		pad_queue[h % PAD_QUEUE].pad = *pad;
	pad_queue[h % PAD_QUEUE].queued_us = so_time_us();
	pad_head = h + 1;
	so_event_signal(&c.wake);
}

/* How long the network thread held the lock in one pass (the game's
 * answers wait for it): the longest, and its parts (the pads' send, the
 * service's step) */
static u32 s_hold_max, s_hold_send, s_hold_step;

void so_client_take_hold_us(u32 *total, u32 *send, u32 *step_us)
{
	*total = s_hold_max;
	*send = s_hold_send;
	*step_us = s_hold_step;
	s_hold_max = s_hold_send = s_hold_step = 0;
}

u32 so_client_take_pad_latency_us(void)
{
	u32 v = pad_latency_max;
	pad_latency_max = 0;
	return v;
}

/* Sends the queued pads (the lock is held). Each pad packet carries every
 * pad not yet acked, so pads queued together leave in one packet. With
 * pad_pacing, the packet waits (up to PAD_HOLD_MAX_US) until IOS has sent
 * the previous datagram: on Wi-Fi, IOS sends only about 50 datagrams a
 * second, and a queue of them only adds latency (FEASIBILITY.md, M1b),
 * while the next packet carries the held pads anyway. */
static void send_queued_pads(void)
{
	int queued = 0;
	u64 now;
	while (pad_queue && pad_tail != pad_head) {
		u32 t = pad_tail;
		u32 waited = (u32)(so_time_us() - pad_queue[t % PAD_QUEUE].queued_us);
		if (so_np_status() == SO_NP_CONNECTED) {
			so_np_queue_pad(pad_queue[t % PAD_QUEUE].has_pad ? &pad_queue[t % PAD_QUEUE].pad : NULL);
			queued = 1;
		}
		if (waited > pad_latency_max)
			pad_latency_max = waited;
		pad_tail = t + 1;
	}
	now = so_time_us();
	if (queued && !c.pads_held) {
		c.pads_held = 1;
		c.pads_held_us = now;
	}
	if (!c.pads_held)
		return;
	if (c.config.pad_pacing && !so_socket_send_idle() && now - c.pads_held_us < PAD_HOLD_MAX_US)
		return;	/* the socket wakes us when its queue empties */
	c.pads_held = 0;
	if (so_np_status() == SO_NP_CONNECTED)
		so_np_send_pads();
}

static void update_main_priority(void)
{
	int online = c.state == SO_CLIENT_SEARCHING || c.state == SO_CLIENT_CONNECTING ||
		c.state == SO_CLIENT_CONNECTED;
	int want = online && c.config.online_main_priority ? c.config.online_main_priority : SO_MAIN_THREAD_PRIORITY;
	so_main_loop_sleep_us = online && c.config.online_loop_us ? c.config.online_loop_us : 20;
	if (want == c.main_priority)
		return;
	if (so_set_main_thread_priority(want) >= 0) {
		so_log("client: kernel main thread priority 0x%02x", want);
		c.main_priority = want;
	}
}

static void set_state(SoClientState state)
{
	if (c.state != state)
		so_log("client: %s -> %s", so_client_state_name(c.state), so_client_state_name(state));
	c.state = state;
	c.status_ms = 0;	/* refresh the broadcast status now */
	update_main_priority();
}

static void set_error(const char *text)
{
	/* (owner 12-13: as easy as possible) Slippi's server text assumes a PC with its launcher */
	if (text && strstr(text, "verify email") != NULL)
		text = "One-time step: open Slippi Launcher on any computer and accept the rules. YouGame works now.";
	strlcpy(c.error, text, sizeof(c.error));
	set_state(SO_CLIENT_ERROR);
	so_logsend_trigger(text);	/* the log, to fix what failed */
}

/* The client lock held */
void so_client_fail(const char *text)
{
	set_error(text);
}

static void stop_all(void)
{
	so_np_stop();
	so_mm_stop();
	so_yg_stop();
}

#define PORT_ATTEMPTS 15	/* as SlippiMatchmaking */

/* Opens the session's UDP socket, trying new random ports when binding
 * fails (unless local_port fixes it). One port serves the whole session,
 * like Dolphin with a forced netplay port, so the socket never has to close
 * (see so_socket.h). The lock is held. */
static int open_session_socket(void)
{
	int attempt, res = -1;
	for (attempt = 0; attempt < PORT_ATTEMPTS; attempt++) {
		if (!c.port)
			c.port = c.config.local_port ? c.config.local_port : (u16)(41000 + so_random() % 10000);
		res = so_socket_open(c.port);
		if (res >= 0)
			return 0;
		so_log("client: could not open UDP port %u (%d)", (unsigned)c.port, res);
		if (c.config.local_port)
			break;
		c.port = 0;
	}
	return res;
}

#define NO_ADDRESS (-100)

/* Waits (the lock not held) until the console has an IP address: on Wi-Fi
 * the first search can come before DHCP has finished. Returns 0, 1 when the
 * search was superseded meanwhile, or NO_ADDRESS after LINK_WAIT_MS. */
static int wait_for_address(void)
{
	u32 started = so_time_ms();
	int logged = 0;
	while (!so_local_ip()) {
		if (c.cancel_requested || c.search_requested)
			return 1;	/* the caller sees why */
		if (so_time_ms() - started >= LINK_WAIT_MS)
			return NO_ADDRESS;
		if (!logged) {
			so_log("client: waiting for an IP address (%s)", so_link_name((SoLink)c.link));
			logged = 1;
		}
		so_sleep_us(LINK_WAIT_STEP_US);
	}
	return 0;
}

/* DNS through IOS, a few times: on Wi-Fi a lookup right after joining the
 * access point can fail. The lock is not held. */
static int resolve_with_retries(const char *host, u32 *server)
{
	int attempt, res = -1;
	for (attempt = 0; attempt < RESOLVE_ATTEMPTS; attempt++) {
		if (attempt) {
			if (c.cancel_requested || c.search_requested)
				break;
			so_log("client: resolving %s failed (%d); trying again", host, res);
			so_sleep_us(RESOLVE_RETRY_US);
		}
		res = so_resolve(host, server);
		if (res >= 0)
			break;
	}
	return res;
}

/* Starts (or restarts) matchmaking. Called with the lock held; drops it
 * while the server's name resolves, since DNS blocks. */
/* The public STUN servers, asked in this order (SlippiMatchmaking.h's
 * STUN_SERVERS; the non-Google ones for networks that block Google) */
static const struct {
	const char *host;
	u16 port;
} stun_servers[SO_STUN_SERVERS] = {
	{ "stun.l.google.com", 19302 },
	{ "stun1.l.google.com", 19302 },
	{ "stun.cloudflare.com", 3478 },
	{ "global.stun.twilio.com", 3478 },
};

static void begin_search(void)
{
	char host[sizeof(c.config.mm_host)];
	SoMmServers servers;
	int res, i;

	c.searches++;
	strlcpy(host, c.config.mm_host, sizeof(host));
	memset(&servers, 0, sizeof(servers));
	SO_TRACE(SO_THREAD_NET);
	SO_STEP("mm resolve");
	unlock_c();
	res = wait_for_address();
	if (res == 0 && !yougame())	/* (YouGame's servers: so_ygws.c resolves them) */
		res = resolve_with_retries(host, &servers.mm_addr);
	/* a STUN server that does not resolve is left out */
	for (i = 0; res == 0 && i < SO_STUN_SERVERS && !c.cancel_requested && !c.search_requested; i++) {
		u32 addr;
		if (so_resolve(stun_servers[i].host, &addr) == 0) {
			servers.stun_addr[servers.stun_count] = addr;
			servers.stun_port[servers.stun_count] = stun_servers[i].port;
			servers.stun_count++;
		} else {
			so_log("client: could not resolve the STUN server %s", stun_servers[i].host);
		}
	}
	lock_c();
	SO_TRACE(SO_THREAD_NET);
	if (c.cancel_requested || c.search_requested)
		return;	/* superseded while resolving */
	if (res == NO_ADDRESS) {
		so_log("client: no IP address after %u s", (unsigned)(LINK_WAIT_MS / 1000));
		set_error("No internet connection: check Wii Settings > Internet");
		return;
	}
	if (res < 0) {
		so_log("client: could not resolve %s (%d)", host, res);
		set_error(yougame() ? "Could not reach the STUN servers" : "Could not reach the Slippi server");
		return;
	}
	SO_TRACE(SO_THREAD_NET);
	SO_STEP("mm open socket");
	if (open_session_socket() < 0) {
		set_error("Failed to create mm client");
		return;
	}
	SO_TRACE(SO_THREAD_NET);
	if (s_dual_on) {
		s_dual_servers = servers;
		so_dual_init(&s_dual);
		so_log("client: Both Unranked: Slippi's search, then YouGame's");
	}
	if (yougame() ? so_yg_start(&c.config, &c.search, &servers, c.port) < 0
		      : so_mm_start(&c.config, &c.user, &c.search, &servers, c.port) < 0) {
		set_error(yougame() ? so_yg_error() : so_mm_error());
		return;
	}
	set_state(SO_CLIENT_SEARCHING);
}

/* One step of the state machine; the lock is held. */
/* Both Unranked: one step of the two searches (so_dual.h's turns on the socket) */
static void room_next(void)
{
	const SoYgdPlan *plan = yougame() ? so_yg_doubles_plan() : NULL;
	so_np_doubles_next(plan != NULL);
	so_np_controls_next(plan && plan->friends ? plan->controls ? 2 : 1 : 0);
}

static void dual_step(void)
{
	SoDual *d = &s_dual;
	if (!d->mm_out)
		d->mm_state = (int)so_mm_state();
	if (d->yg_started && !d->yg_out) {
		d->yg_state = (int)so_yg_state();
		d->yg_phase = so_yg_phase();
	}
	so_dual_step(d);
	if (d->stop_mm) {
		so_log("client: Both Unranked: Slippi's search stopped");
		so_mm_stop();
	}
	if (d->stop_yg) {
		so_log("client: Both Unranked: YouGame's search stopped");
		so_yg_stop();
	}
	if (d->start_yg) {
		d->yg_started = 1;
		if (so_yg_start(&c.config, &c.search, &s_dual_servers, c.port) < 0) {
			so_log("client: Both Unranked: YouGame's search did not start: %s", so_yg_error());
			d->yg_state = SO_DUAL_MM_ERROR;
		}
	}
	if (d->poll_mm)
		so_mm_poll();
	if (d->poll_yg)
		so_yg_poll();
	if (d->winner == 0) {
		so_log("client: Both Unranked: Slippi's match");
		c.match = *so_mm_result();
		so_mm_stop();
		c.config.provider = SO_PROVIDER_SLIPPI;
	} else if (d->winner == 1) {
		so_log("client: Both Unranked: YouGame's match");
		c.match = *so_yg_result();	/* (its room stays open for the match) */
		c.config.provider = SO_PROVIDER_YOUGAME;
	} else {
		if (d->failed)	/* YouGame's first: it may be its sign-in code */
			set_error(so_yg_error()[0] ? so_yg_error() : so_mm_error());
		return;
	}
	s_dual_on = 0;
	if ((room_next(), so_np_start(&c.match, c.port, &c.config)) < 0)
		set_error("Failed to start netplay");
	else
		set_state(SO_CLIENT_CONNECTING);
}

static u8 s_in_room, s_room_picked;	/* a Friends room after its first match; locked in for the next */

int so_client_in_room(void)
{
	return s_in_room && (c.state == SO_CLIENT_ROOM || c.state == SO_CLIENT_CONNECTING);
}

void so_client_room_pick(int ch, int color)
{
	lock_c();
	if (c.state == SO_CLIENT_ROOM && !s_room_picked) {
		s_room_picked = 1;
		so_log("client: locked in for the room's next match");
		so_yg_room_go(ch, color);
	}
	unlock_c();
	so_event_signal(&c.wake);
}

static void step(void)
{
	switch (c.state) {
	case SO_CLIENT_ROOM:
		so_yg_poll();
		if (so_yg_state() == SO_MM_ERROR) {
			set_error(so_yg_error());
		} else if (so_yg_state() == SO_MM_MATCHED) {
			c.match = *so_yg_result();
			if ((room_next(), so_np_start(&c.match, c.port, &c.config)) < 0)
				set_error("Failed to start netplay");
			else
				set_state(SO_CLIENT_CONNECTING);
		}
		break;
	case SO_CLIENT_SEARCHING:
		if (s_dual_on) {
			dual_step();
			break;
		}
		if (yougame()) {
			/* YouGame: the same result; its room stays open for the match */
			so_yg_poll();
			if (so_yg_state() == SO_MM_ERROR) {
				set_error(so_yg_error());
			} else if (so_yg_state() == SO_MM_MATCHED) {
				c.match = *so_yg_result();
				if ((room_next(), so_np_start(&c.match, c.port, &c.config)) < 0)
					set_error("Failed to start netplay");
				else
					set_state(SO_CLIENT_CONNECTING);
			}
			break;
		}
		so_mm_poll();
		if (so_mm_state() == SO_MM_ERROR) {
			set_error(so_mm_error());
		} else if (so_mm_state() == SO_MM_MATCHED) {
			c.match = *so_mm_result();
			so_mm_stop();
			if ((room_next(), so_np_start(&c.match, c.port, &c.config)) < 0)
				set_error("Failed to start netplay");
			else
				set_state(SO_CLIENT_CONNECTING);
		}
		break;
	case SO_CLIENT_CONNECTING:
		so_np_poll();
		if (so_np_status() == SO_NP_CONNECTED) {
			set_state(SO_CLIENT_CONNECTED);
		} else if (so_np_status() == SO_NP_FAILED) {
			so_np_stop();
			if (c.search.mode == SO_MODE_TEAMS) {
				set_error("Timed out waiting for other players to connect");
			} else {
				so_log("client: could not reach the opponent; searching again");
				begin_search();
			}
		}
		break;
	case SO_CLIENT_CONNECTED:
		so_np_poll();
		if (so_np_status() == SO_NP_DISCONNECTED) {
			if (yougame() && so_yg_room_hold()) {
				so_np_stop();
				s_in_room = 1;
				s_room_picked = 0;
				set_state(SO_CLIENT_ROOM);
			} else {
				set_state(SO_CLIENT_DISCONNECTED);
			}
		}
		break;
	case SO_CLIENT_DISCONNECTED:
		so_np_poll();	/* lets the disconnects complete */
		break;
	default:
		break;
	}
}

/* Sends pending log lines to the PC (log_host) in batched datagrams, at most
 * every LOG_PERIOD_MS: IOS sends are slow. */
static void forward_logs(void)
{
	static char datagram[1200];
	char line[192];
	int len, n;
	u32 now = so_time_ms();
	if (!c.config.log_host || now - c.log_sent_ms < LOG_PERIOD_MS || !so_client_traffic_allowed())
		return;
	c.log_sent_ms = now;
	len = so_snprintf(datagram, sizeof(datagram), "SLPWII LOGS\n");
	while ((n = so_log_take(line, sizeof(line))) > 0) {
		if (len + n + 1 >= (int)sizeof(datagram)) {
			so_socket_send_aux(c.config.log_host, c.config.log_port, datagram, len);
			len = so_snprintf(datagram, sizeof(datagram), "SLPWII LOGS\n");
		}
		memcpy(datagram + len, line, n);
		len += n;
		datagram[len++] = '\n';
	}
	if (len > 12)
		so_socket_send_aux(c.config.log_host, c.config.log_port, datagram, len);
}

/* The short status in the LAN broadcast's nickname field. */
static void update_status(void)
{
	u32 now = so_time_ms();
	if (c.status_ms && now - c.status_ms < STATUS_PERIOD_MS)
		return;
	c.status_ms = now ? now : 1;
	if (c.state == SO_CLIENT_CONNECTED)
		so_set_status("SO connected %ums", (unsigned)(so_np_ping_us(0) / 1000));
	else if (c.state == SO_CLIENT_SEARCHING)
		so_set_status("SO searching #%u", (unsigned)c.searches);
	else
		so_set_status("SO %s", so_client_state_name(c.state));
}

static int in_match(void);
/* (1.2.71) The client lock. In a match its holder keeps the VI interrupt off from before it takes the lock until
 * after it gives it back: Slippi's input code runs there and read what the holder was halfway through writing (a
 * desync without a rollback). The retrace waits for the holder (under a millisecond in a match), never a frame.
 * Inside an interrupt (the input code itself, over a holder) nothing is held and the holder's flag is left alone. */
static int s_vi_held;	/* the holder's: it holds the VI interrupt off */
static void lock_c(void)
{
	int hold = !so_in_interrupt() && in_match();
	if (hold)
		so_vi_irq_hold();
	so_mutex_lock(&c.lock);
	if (!so_in_interrupt())
		s_vi_held = hold;
}
static void unlock_c(void)
{
	int release = 0;
	if (!so_in_interrupt()) {
		release = s_vi_held;
		s_vi_held = 0;
	}
	so_mutex_unlock(&c.lock);
	if (release)
		so_vi_irq_release();	/* after the unlock: a retrace waiting since the hold fires now, over no holder */
}

static u32 NetworkThread(void *unused)
{
	(void)unused;
	for (;;) {
		u32 wait = IDLE_US, t_held, t_send, t_step;
		if (c.state == SO_CLIENT_SEARCHING || c.state == SO_CLIENT_CONNECTING ||
		    c.state == SO_CLIENT_CONNECTED || c.state == SO_CLIENT_DISCONNECTED || c.state == SO_CLIENT_ROOM)
			wait = so_np_wait_hint_us(SERVICE_US);
		if (c.pads_held && wait > PAD_HOLD_CHECK_US)
			wait = PAD_HOLD_CHECK_US;	/* also woken when the socket's queue empties */
		if (so_suggest_sending() && wait > 1000)
			wait = 1000;	/* Early inputs: a mid-frame change goes out within a millisecond */
		SO_TRACE(SO_THREAD_NET);
		if (wait)
			so_event_wait(&c.wake, wait);
		so_exi_hold_watch();	/* (1.2.83) */

		SO_TRACE(SO_THREAD_NET);
		lock_c();
		t_held = so_time_us();
		if (c.cancel_requested) {
			c.cancel_requested = 0;
			stop_all();
			set_state(SO_CLIENT_IDLE);
		}
		if (c.search_requested) {
			c.search_requested = 0;
			stop_all();
			c.searches = 0;
			begin_search();
		}
		SO_TRACE(SO_THREAD_NET);
		t_send = so_time_us();
		send_queued_pads();	/* first: they are the game's inputs */
		t_step = so_time_us();
		step();
		update_status();
		{
			u32 now = so_time_us();
			if (c.state == SO_CLIENT_CONNECTED && now - t_held > s_hold_max) {	/* (in play: not a search's start) */
				s_hold_max = now - t_held;
				s_hold_send = t_step - t_send;
				s_hold_step = now - t_step;
			}
		}
		unlock_c();

		forward_logs();
		so_exi_save_history();	/* after a search added a code (an SD write; not in a game) */
		save_delay();
		if (!in_match())
			so_ygws_flush_session();	/* YouGame's refreshed sign-in (an SD write; not in a match) */
	}
	return 0;
}

/* Detects the connection and resolves the settings that follow it
 * (so_config_apply_link): the network profile. */
static void apply_link(void)
{
	c.link = (u8)so_link_detect();
	so_config_apply_link(&c.config, c.link);
	so_socket_set_io_mode(c.config.net_io == SO_NET_IO_POLL ? SO_IO_POLL : SO_IO_THREADS, c.config.poll_ms);
	so_socket_set_wifi(c.link != SO_LINK_WIRED,c.config.wifi_rateset, c.config.wifi_retry);
	so_log("client: connection %s (settings: %s); %s profile: socket %s, pad pacing %s, ack delay %u us",
		so_link_name((SoLink)c.link),
		c.config.connection == SO_CONNECTION_AUTO ? "auto" : so_link_name((SoLink)c.config.connection),
		c.config.wifi ? "Wi-Fi" : "wired", c.config.net_io == SO_NET_IO_POLL ? "poll" : "threads",
		c.config.pad_pacing ? "on" : "off", (unsigned)c.config.ack_delay_us);
}

int so_client_init(void)
{
	void *arena;
	u32 arena_size;
	int res;
	if (so_platform_init() < 0)
		return -1;
	so_capture_main_thread();
	c.main_priority = SO_MAIN_THREAD_PRIORITY;
	SO_PHASE("init");
	arena = so_platform_arena(&arena_size);
	if (so_alloc_init(arena, arena_size) < 0)
		return -1;
	if (so_mutex_init(&c.lock) < 0 || so_event_init(&c.wake) < 0)
		return -2;
	pad_queue = (QueuedPad *)so_malloc(PAD_QUEUE * sizeof(QueuedPad));
	SO_PHASE("init socket");
	if (so_socket_init() < 0 || enet_ios_initialize() < 0 || so_np_init() < 0)
		return -3;
	so_socket_set_wake(&c.wake);

	c.init_ms = so_time_ms();
	SO_PHASE("init config");
	res = so_config_load(&c.config, &c.user);
	s_have_account = res == 0;
	if (s_provider)
		c.config.provider = s_provider;
	s_page = c.config.provider;
	if (s_yg_build[0] && !c.config.yg_build_path[0])
		strlcpy(c.config.yg_build_path, s_yg_build, sizeof(c.config.yg_build_path));
	if (res < 0 && yougame()) {
		/* YouGame signs in itself (so_ygws.c): no Slippi account needed */
		so_log("client: no Slippi account; YouGame Online");
		res = 0;
	}
	load_delay();
	apply_link();
	load_rumble();
	so_step_pause_us = (u32)c.config.diag_step_pause_ms * 1000;
	so_diag_start(&c.config);
	if (yougame())
		so_log("client: matchmaking YouGame (%s, %s), Slippi netplay", c.config.yg_site, c.config.yg_slug);
	else if (so_config_is_real_mm(&c.config))
		so_log("client: matchmaking %s%s, app version %s, delay %s%u", c.config.mm_host,
			c.config.mm_path, c.config.app_version,
			c.config.delay_override ? "manual, " : "by the opponent's ping, from ", (unsigned)c.config.delay);
	else
		so_log("client: TEST matchmaking server %s:%u", c.config.mm_host, (unsigned)c.config.mm_port);

	SO_PHASE("init threads");
	if (so_thread_start(NetworkThread, NULL, &__slippi_online_stack_addr, (u32)(size_t)&__slippi_online_stack_size,
			NET_THREAD_PRIORITY) < 0)
		return -4;

	lock_c();
	set_state(res == 0 ? SO_CLIENT_IDLE : SO_CLIENT_OFF);
	unlock_c();
	SO_PHASE(res < 0 ? "no account" : "idle");
	if (res < 0)
		return -5;

	/* Slippi's codeset and menu files, for the game's online modes. */
	so_files_init();
	if (so_client_online_game())
		so_files_preload();
	if (c.config.selftest)
		so_selftest_start(&c.config);
	return 0;
}

int so_client_online_game(void)
{
	const u8 *gct;
	return c.state != SO_CLIENT_OFF && !c.config.selftest && so_files_gct(&gct) > 0;
}

const SoConfig *so_client_config(void)
{
	return &c.config;
}

/* The input delay for the next game, as the game is told it (the client
 * lock held): the manual one, else by the connection and the round
 * trip to the opponent measured since connecting (so_config_auto_delay).
 * Without a reading yet, the middle one. */
static u32 delay_ping_ms;
static int delay_samples;

u8 so_client_match_delay(void)
{
	int samples = 0;
	u32 ping;
	u8 delay;
	if (c.config.delay_override) {
		c.config.delay = c.config.delay_override;
		return c.config.delay;
	}
	ping = so_np_connect_ping_ms(&samples);
	delay = so_config_auto_delay(c.config.wifi, samples ? ping : 75);
	if (delay != c.config.delay || (samples != 0) != (delay_samples != 0))
		so_log("client: delay %u (%s, ping %u ms from %d readings)", (unsigned)delay,
			c.config.wifi ? "Wi-Fi" : "wired", (unsigned)ping, samples);
	delay_ping_ms = ping;
	delay_samples = samples;
	c.config.delay = delay;
	return delay;
}

/* How the delay was chosen (the Diagnostics record): 1 automatic, with the
 * ping and its readings; 0 manual */
int so_client_delay_info(u32 *ping_ms, int *samples)
{
	*ping_ms = delay_ping_ms;
	*samples = delay_samples;
	return !c.config.delay_override;
}

#define SO_RUMBLE_PATH "/slippi/rumble.txt"

/* rumble.txt, the launcher's Rumble setting, wins over config.ini. */
static void load_rumble(void)
{
	char text[8];
	int n = so_read_file(SO_RUMBLE_PATH, text, sizeof(text) - 1);
	if (n > 0 && (text[0] == '0' || text[0] == '1'))
		c.config.rumble = (u8)(text[0] - '0');
}

#define SO_DELAY_PATH "/slippi/delay.txt"
static volatile int delay_dirty;

u8 so_client_step_delay(int step)
{
	int d = c.config.delay_override;
	if (d == 0)
		return c.config.delay;
	d += step < 0 ? -1 : step > 0 ? 1 : 0;
	if (d < 1)
		d = 1;
	if (d > 9)
		d = 9;
	if (d != c.config.delay_override) {
		c.config.delay_override = (u8)d;
		c.config.delay = (u8)d;
		delay_dirty = 1;
		so_log("client: delay %d (set on the character select screen)", d);
	}
	return c.config.delay_override;
}

/* delay.txt, written from the character select screen, is the manual
 * delay (only when the launcher's setting is Manual). */
static void load_delay(void)
{
	char text[8];
	int n;
	if (c.config.delay_override == 0)
		return;
	n = so_read_file(SO_DELAY_PATH, text, sizeof(text) - 1);
	if (n > 0 && text[0] >= '1' && text[0] <= '9')
		c.config.delay_override = (u8)(text[0] - '0');
}

static void save_delay(void)
{
	char text[3];
	if (!delay_dirty)
		return;
	delay_dirty = 0;
	text[0] = (char)('0' + c.config.delay_override);
	text[1] = '\n';
	text[2] = 0;
	if (so_write_file(SO_DELAY_PATH, text, 2) < 0)
		so_log("client: could not save the input delay");
}

const SoUser *so_client_user(void)
{
	return &c.user;
}

int so_client_set_doubles(int on)
{
	lock_c();
	if (s_doubles != (on ? 1 : 0))
		so_log("client: the Online menu chose %s", on ? "Doubles" : "a 1v1 row");
	s_doubles = on ? 1 : 0;
	unlock_c();
	return 0;
}

int so_client_doubles(void)
{
	return s_doubles;
}

int so_client_search_mode(void)
{
	int mode;
	lock_c();
	mode = c.search_requested || c.state != SO_CLIENT_IDLE ? c.search.mode : -1;
	unlock_c();
	return mode;
}

void so_client_find_match(const SoSearch *asked)
{
	SoSearch doubles;
	const SoSearch *search = asked;
	lock_c();
	/* Doubles (YouGame's page): the codeset's Unranked select, played as Melee Unlocked's Doubles row
	 * (so_yg_dbl.h) on the Teams mode's 4-player match */
	if (s_doubles && asked->mode == SO_MODE_UNRANKED && s_page == SO_PROVIDER_YOUGAME_ID) {
		doubles = *asked;
		doubles.mode = SO_MODE_TEAMS;
		doubles.connect_code_len = 0;
		search = &doubles;
	}
	c.game_asked = 1;
	if (c.state != SO_CLIENT_OFF && search->mode == SO_MODE_RANKED && s_page != SO_PROVIDER_YOUGAME_ID) {
		/* Slippi's Ranked is Slippi's protected mode: not on the Wii. The menu
		 * hides it on Slippi's page (the boot codes, g_online_boot.bin); this is
		 * the backstop. YouGame's Ranked is YouGame's (so_yg_ranked.c). */
		so_log("client: Ranked is not available on the Wii");
		c.cancel_requested = 1;
		c.search_requested = 0;
		set_error("Ranked is not available on the Wii");
	} else if (c.state != SO_CLIENT_OFF && ((search->mode == SO_MODE_TEAMS && search == asked) || search->mode == SO_MODE_PARTY)) {
		/* Not supported yet: 3- and 4-player games are untested on the Wii.
		 * The menu hides them as it does Ranked; this is the backstop. */
		so_log("client: %s is not available on the Wii yet", search->mode == SO_MODE_TEAMS ? "Teams" : "Party");
		c.cancel_requested = 1;
		c.search_requested = 0;
		set_error(search->mode == SO_MODE_TEAMS ? "Teams is not available on the Wii yet" :
			"Party is not available on the Wii yet");
#if 0	/* Wi-Fi plays again (2026-11-10): the profile follows Wii Settings' connection */
	} else if (c.state != SO_CLIENT_OFF && c.link != SO_LINK_WIRED) {
		/* Online play only over a wired connection: on Wi-Fi the Wii's link
		 * stops for some 150 ms twice every 10 s (the Diagnostics records of
		 * 2026-11-10), a rollback of 5 to 7 frames each time. The launcher
		 * says so before the game starts; this is the backstop. */
		so_log("client: the Wii's connection is %s, not wired: no online play", so_link_name((SoLink)c.link));
		c.cancel_requested = 1;
		c.search_requested = 0;
		set_error("Slippi Online on the Wii needs a wired (LAN) connection");
#endif
	} else if (c.state != SO_CLIENT_OFF) {
		/* the service: the page's (Z), or for Unranked its slider's */
		/* YouGame Ranked: the codeset's Ranked on YouGame's page */
		int ranked = search->mode == SO_MODE_RANKED;
		/* Unranked's slider, on either page (Melee Unlocked's pages_unranked_value): -1 the page's own */
		int slider = s_unranked;
		s_dual_on = !ranked && search->mode == SO_MODE_UNRANKED && slider == SO_PROVIDER_BOTH_ID && s_have_account;
		/* (Both: Slippi's search first, YouGame's from so_dual) */
		if (search->mode == SO_MODE_TEAMS) {
			/* YouGame Doubles only: never Slippi's or Both */
			s_dual_on = 0;
			so_log("client: YouGame Doubles (2v2)");
		}
		c.config.provider = ranked || search->mode == SO_MODE_TEAMS ? SO_PROVIDER_YOUGAME : s_dual_on ? SO_PROVIDER_SLIPPI
				  : search->mode == SO_MODE_UNRANKED && slider >= 0 ? (u8)slider : s_page;
		c.config.yg_ranked = (u8)ranked;
		if (ranked)
			so_log("client: YouGame Ranked: a best-of-3 set");
		c.search = *search;
		s_in_room = 0;
		c.search_requested = 1;
		c.cancel_requested = 0;
		c.error[0] = '\0';
		set_state(SO_CLIENT_SEARCHING);
	}
	unlock_c();
	so_event_signal(&c.wake);
}

void so_client_cancel(void)
{
	lock_c();
	if (c.state != SO_CLIENT_OFF) {
		c.cancel_requested = 1;
		c.search_requested = 0;
		/* The game's next question must already see it (0xBA); the network
		 * thread tears down. */
		set_state(SO_CLIENT_IDLE);
	}
	unlock_c();
	so_event_signal(&c.wake);
}

int so_client_diagnostics(void)
{
	return c.config.status_beacon;
}

const char *so_client_beacon(void)
{
	return c.config.status_beacon ? so_diag_beacon() : NULL;
}

void so_client_apply_settings(const char *text, u32 len)
{
	lock_c();
	so_config_parse(&c.config, text, len);
	so_config_apply_link(&c.config, c.link);	/* settings set back to auto */
	so_step_pause_us = (u32)c.config.diag_step_pause_ms * 1000;
	unlock_c();
}

int so_client_open_socket(u16 *port)
{
	int res;
	lock_c();
	res = open_session_socket();
	*port = c.port;
	unlock_c();
	return res;
}

int so_client_traffic_allowed(void)
{
	return c.game_asked || so_time_ms() - c.init_ms >= (u32)c.config.boot_quiet_s * 1000;
}

SoClientState so_client_state(void)
{
	return c.state;
}

void so_client_error(char *out, int size)
{
	lock_c();
	strlcpy(out, c.state == SO_CLIENT_ERROR ? c.error : "", size);
	unlock_c();
}

const SoMatchResult *so_client_match(void)
{
	return &c.match;
}

void so_client_lock(void)
{
	lock_c();
}

void so_client_unlock(void)
{
	unlock_c();
}

/* ---- the service, switched from the Online Play screen (Z) -------------- */

int so_client_provider(void)
{
	return s_page;
}

int so_client_unranked_provider(void)
{
	return s_unranked >= 0 ? s_unranked : s_page;
}

int so_client_have_account(void)
{
	return s_have_account;
}

static int in_match(void)
{
	return c.state == SO_CLIENT_CONNECTING || c.state == SO_CLIENT_CONNECTED;
}

/* (1.2.70) for the YouGame sign-in's poll: not while a match is on */
int so_client_in_match(void)
{
	return in_match();
}

/* The lock held: a search of the old service (or its room, after a match)
 * ends on the network thread; begin_search, if it is resolving, sees
 * cancel_requested and gives up */
static void cancel_for_switch(void)
{
	if (c.state == SO_CLIENT_SEARCHING || c.state == SO_CLIENT_DISCONNECTED || c.state == SO_CLIENT_ERROR) {
		c.cancel_requested = 1;
		c.search_requested = 0;
		set_state(SO_CLIENT_IDLE);
	}
	c.error[0] = '\0';
}

int so_client_switch_provider(int provider)
{
	SoSwitchResult res;
	lock_c();
	res = so_provider_check(c.state == SO_CLIENT_OFF, in_match(), s_have_account, s_page, provider);
	if (res == SO_SWITCH_OK) {
		cancel_for_switch();
		s_page = (u8)provider;
		s_unranked = -1;	/* (as Melee Unlocked: a page turn resets the slider) */
		c.config.provider = s_page;
		so_log("client: Online Play page: %s", so_provider_name(provider));
	} else if (res != SO_SWITCH_SAME) {
		so_log("client: no switch to %s (%d)", so_provider_name(provider), (int)res);
	}
	unlock_c();
	so_event_signal(&c.wake);
	return (int)res;
}

int so_client_set_unranked(int provider)
{
	SoSwitchResult res;
	lock_c();
	res = so_provider_check(c.state == SO_CLIENT_OFF, in_match(), s_have_account,
		so_client_unranked_provider(), provider);
	if (res == SO_SWITCH_OK) {
		cancel_for_switch();
		s_unranked = provider == s_page ? -1 : (s8)provider;
		so_log("client: Unranked searches %s", so_provider_name(provider));
	}
	unlock_c();
	so_event_signal(&c.wake);
	return (int)res;
}
