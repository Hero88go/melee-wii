/* The launcher's "YouGame account": which account this Wii plays as, and the
 * sign-in by code before a game (the same sign-in Online Play asks for on its
 * first search: so_ygws.c, RFC 8628). The code shows on the TV; the player
 * approves it on a phone or PC at yougame.co/link. The sign-in is kept in
 * /apps/melee-unlocked/slippi/yougame.json with the account's name. */

#include "update.h"
#include "yougame.h"

#include <gccore.h>
#include <network.h>
#include <string.h>

#include "../slippi/so_entropy.h"
#include "../slippi/so_platform.h"
#include "../slippi/so_socket.h"
#include "../slippi/so_ygws.h"

static volatile int s_state = YG_IDLE;
static char s_error[128];

int yg_account(char* name, int size)
{
    return so_ygws_saved_account(name, size);
}

void yg_forget(void)
{
    so_ygws_forget_account();
}

/* The network, then the session thread in sign-in-only mode (its own thread:
 * net_init blocks for seconds) */
static u32 SigninThread(void* unused)
{
    SoYgwsParams p;
    (void) unused;
    /* The start's update check brings the network up. Never a second net_init beside it (a tester
     * 12-11: a Wii whose network did not come up waited on two of them, silently, for good): wait for
     * that one, and say so when it does not come up. */
    so_log("yg: sign-in: waiting for the Wii's network (the start's update check brings it up)");
    for (int waited = 0; update_net_state() == 1 && waited < 45000; waited += 100) {
        so_sleep_us(100000);
    }
    if (update_net_state() == 1) {
        so_log("yg: sign-in: the Wii's network did not come up in 45 s");
        strcpy(s_error, "Your Wii isn't online. Run the Connection Test in Wii Settings > Internet.");
        s_state = YG_FAILED;
        return 0;
    }
    so_log("yg: sign-in: bringing the network up (the start's: %d)", update_net_state());
    for (int tries = 0; update_net_state() != 2; tries++) {
        if (net_init() >= 0) {
            break;
        }
        if (tries >= 2) {
            strcpy(s_error, "No internet connection. Check Wii Settings.");
            s_state = YG_FAILED;
            return 0;
        }
        so_sleep_us(2000000);
    }
    so_socket_note_net_up();
    so_log("yg: sign-in: network up; starting the session");
    so_entropy_init();
    memset(&p, 0, sizeof(p));
    strcpy(p.site, SO_YG_SITE_DEFAULT);
    strcpy(p.slug, SO_YG_SLUG_DEFAULT);
    p.token = 1; /* (no match: no probes) */
    p.signin_only = 1;
    if (so_ygws_start(&p) < 0) {
        strcpy(s_error, "Couldn't start the YouGame sign-in.");
        s_state = YG_FAILED;
        return 0;
    }
    s_state = YG_WORKING;
    return 0;
}

void yg_signin_start(void)
{
    s_error[0] = '\0';
    s_state = YG_STARTING;
    if (so_thread_start(SigninThread, NULL, NULL, 32 * 1024, 0) < 0) {
        strcpy(s_error, "Couldn't start the YouGame sign-in.");
        s_state = YG_FAILED;
    }
}

int yg_signin_poll(char* text, int size)
{
    if (s_state == YG_WORKING) {
        switch (so_ygws_state()) {
        case SO_YGWS_SIGNIN:
            so_ygws_signin_text(text, size);
            return YG_CODE;
        case SO_YGWS_SIGNED_IN:
            /* the sign-in onto the card, from this thread (so_ygws.c save_session) */
            so_ygws_flush_session();
            so_log("yg: sign-in: saved");
            s_state = YG_DONE;
            break;
        case SO_YGWS_FAILED:
            so_ygws_error(s_error, sizeof(s_error));
            s_state = YG_FAILED;
            break;
        default:
            break;
        }
    }
    if (s_state == YG_FAILED) {
        strncpy(text, s_error[0] ? s_error : "The YouGame sign-in failed.", size - 1);
        text[size - 1] = '\0';
    }
    return s_state;
}

void yg_signin_cancel(void)
{
    if (s_state == YG_WORKING) {
        so_ygws_cancel();
    }
    s_state = YG_IDLE;
}
