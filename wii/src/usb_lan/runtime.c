/* Native PowerPC runtime for the optional SlippWii USB drivers. */
#include <gccore.h>
#include <ogc/usb.h>
#include <string.h>
#include <unistd.h>
#include "so_platform.h"
#include "device.h"
#include "rtlk_drv.h"
#include "lwip/init.h"
#include "lwip/dhcp.h"
#include "lwip/etharp.h"
#include "lwip/timeouts.h"
#include "netif/ethernet.h"

#define MAX_FRAME 1536
static RtlNetHandoff dev;
static const RtlkDriver *drv;
static SoMutex lock;
static struct netif netif;
static int link_up;
static volatile int running,active;
static volatile int initializing,initialized;
static struct { u32 rx_frames,rx_dropped,rx_errors,tx_frames,tx_errors; s32 last_error; } st;
static u8 rx_buf[RTLK_RX_XFER_MAX] ATTRIBUTE_ALIGN(32);
static u8 tx_buf[MAX_FRAME+32] ATTRIBUTE_ALIGN(32);
static u8 ctrl[32] ATTRIBUTE_ALIGN(32);
static lwp_t receiver,timer;
extern int rtlk_sock_init(void);
void rtlk_lock(void) { so_mutex_lock(&lock); }
void rtlk_unlock(void) { so_mutex_unlock(&lock); }
int rtlk_link_up(void) { return link_up; }
int mu_lan_active(void) { return active; }
void rtlk_rx_error(void) { st.rx_errors++; }
u32_t sys_now(void) { return so_time_ms(); }
unsigned int rtlk_random(void) {
    static u32 seed;
    if (!seed) seed=(u32)so_timebase()|1;
    seed^=seed<<13;
    seed^=seed>>17;
    seed^=seed<<5;
    return seed;
}
s32 rtlk_ctrl(int in,u8 req,u16 val,u16 idx,u16 len,void *data) {
    if (len>sizeof(ctrl)) return -1;
    if (in) {
        memset(ctrl,0,sizeof(ctrl));
        s32 rc=USB_ReadCtrlMsg(dev.device_id,0xc0,req,val,idx,len,ctrl);
        if (rc>=0) memcpy(data,ctrl,len);
        return rc;
    }
    memcpy(ctrl,data,len);
    return USB_WriteCtrlMsg(dev.device_id,0x40,req,val,idx,len,ctrl);
}
#include "ethernet.inc"

static void *rx_loop(void *arg) {
    while (running) {
        s32 n=USB_ReadBlkMsg(dev.device_id,dev.ep_in,dev.rx_bufsz,rx_buf);
        if (n<=0 || n>dev.rx_bufsz) { usleep(20000); continue; }
        rtlk_lock();
        if (running) drv->rx(rx_buf,n);
        rtlk_unlock();
    }
    return NULL;
}
static void *tick_loop(void *arg) {
    u32 last=so_time_ms()-500;
    while (running) {
        u32 now=so_time_ms();
        if (now-last>=500) {
            int speed=0,fdx=0;
            int up=drv->link(&speed,&fdx);
            last=now;
            rtlk_lock();
            if (up>0 && !link_up) {
                link_up=1;
                netif_set_link_up(&netif);
                if (dhcp_start(&netif)!=ERR_OK) {
                    netif_set_link_down(&netif);
                    link_up=0;
                }
                so_log("USB LAN: %s %d Mbps, DHCP",drv->name,speed);
            } else if (up<=0 && link_up) {
                link_up=0;
                dhcp_stop(&netif);
                netif_set_link_down(&netif);
                so_log("USB LAN: link down");
            }
            rtlk_unlock();
        }
        rtlk_lock();
        sys_check_timeouts();
        rtlk_unlock();
        usleep(5000);
    }
    return NULL;
}
u32 mu_lan_ip(void) {
    rtlk_lock();
    u32 ip=link_up && dhcp_supplied_address(&netif) ? ip4_addr_get_u32(netif_ip4_addr(&netif)) : 0;
    rtlk_unlock();
    return ip;
}
void mu_lan_mac(void *mac) { memcpy(mac,dev.mac,6); }

static int start_lan(void) {
    if (USB_Initialize()<0 || mu_detect(&dev)<0) return 0;
    switch (dev.driver) {
    case RTLNET_DRIVER_RTL815X: drv=&rtlk_drv_rtl815x; break;
    case RTLNET_DRIVER_RTL8156: drv=&rtlk_drv_rtl8156; break;
    case RTLNET_DRIVER_AX88179: drv=&rtlk_drv_ax88179; break;
    case RTLNET_DRIVER_AX88179A: drv=&rtlk_drv_ax88179a; break;
    default: goto fail;
    }
    if (!dev.ep_out_mps || !dev.ep_in || !dev.ep_out || so_mutex_init(&lock)<0) goto fail;
    if (!dev.rx_bufsz || dev.rx_bufsz>sizeof(rx_buf)) dev.rx_bufsz=sizeof(rx_buf);
    lwip_init();
    if (!netif_add(&netif,IP4_ADDR_ANY4,IP4_ADDR_ANY4,IP4_ADDR_ANY4,NULL,netif_setup,ethernet_input)) goto fail;
    netif_set_default(&netif);
    netif_set_up(&netif);
    if (rtlk_sock_init()<0) goto fail;
    running=1;
    if (LWP_CreateThread(&timer,tick_loop,NULL,NULL,16384,65)<0) goto fail;
    if (LWP_CreateThread(&receiver,rx_loop,NULL,NULL,16384,66)<0) {
        running=0;
        LWP_JoinThread(timer,NULL);
        goto fail;
    }
    for (int i=0;i<150;i++) {
        if (mu_lan_ip()) return 1;
        usleep(100000);
    }
    running=0;
    LWP_JoinThread(timer,NULL);
    so_log("USB LAN: DHCP timed out, trying IOS");
fail:
    running=0;
    /* Never deinitialize USB globally. Storage can share the bus. */
    mu_close_adapter(dev.driver);
    return 0;
}

extern s32 __real_net_init(void);
s32 __wrap_net_init(void) {
    /* The launcher and online client can both request networking. Publish
     * the backend only once and never split concurrent callers across stacks. */
    for (;;) {
        u32 irq=IRQ_Disable();
        if (initialized) {
            IRQ_Restore(irq);
            break;
        }
        if (initializing) {
            IRQ_Restore(irq);
            usleep(10000);
            continue;
        }
        initializing=1;
        IRQ_Restore(irq);
        active=start_lan();
        so_log("USB LAN: %s",active ? drv->name : "using IOS networking");
        irq=IRQ_Disable();
        initialized=1;
        initializing=0;
        IRQ_Restore(irq);
        break;
    }
    return active ? (mu_lan_ip() ? 0 : -1) : __real_net_init();
}
