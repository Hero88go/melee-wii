/* kernel/rtlnet/lwipopts.h
 * lwIP for the kernel's Realtek USB LAN path (common/include/RtlNet.h).
 *
 * Single-threaded lwIP (NO_SYS): every lwIP call is made with rtlk_lock held
 * (rtlk.c). IPv4, UDP, TCP, DHCP, DNS and ARP only: what Slippi Online,
 * Slippi Nintendont's console mirroring and its LAN broadcast use. */
#ifndef RTLNET_LWIPOPTS_H
#define RTLNET_LWIPOPTS_H



#define NO_SYS                      1
#define SYS_LIGHTWEIGHT_PROT        0
#define LWIP_SOCKET                 0
#define LWIP_NETCONN                0
#define LWIP_ALTCP                  0

#define LWIP_IPV4                   1
#define LWIP_IPV6                   0
#define LWIP_ARP                    1
#define LWIP_ETHERNET               1
#define LWIP_ICMP                   1
#define LWIP_RAW                    0
#define LWIP_UDP                    1
#define LWIP_TCP                    1
#define LWIP_DHCP                   1
#define LWIP_DNS                    1
#define LWIP_IGMP                   0
#define LWIP_AUTOIP                 0
#define LWIP_ACD                    0
#define LWIP_DHCP_DOES_ACD_CHECK    0
#define IP_REASSEMBLY               0
#define IP_FRAG                     0
#define LWIP_NETIF_HOSTNAME         1
#define LWIP_NETIF_STATUS_CALLBACK  0
#define LWIP_NETIF_LINK_CALLBACK    0
#define LWIP_STATS                  0
#ifndef RTLK_LWIP_ASSERTS	/* (the host tests turn lwIP's asserts on) */
#define LWIP_NOASSERT               1
#endif
#define LWIP_DEBUG                  0
#define DNS_MAX_SERVERS             2

/* Keep USB reads within the 16 KiB IOS transfer limit. */
#define RTLK_RX_XFER_MAX            0x4000
#define MEM_ALIGNMENT               4
/* Private PPC heap, never alias Nintendont's reserved ARM addresses. */
#define MEM_SIZE (256u * 1024u)
#define MEMP_MEM_MALLOC             1
#define MEMP_NUM_PBUF               32
#define PBUF_POOL_SIZE              48
#define MEMP_NUM_UDP_PCB            8
#define MEMP_NUM_TCP_PCB            8
#define MEMP_NUM_TCP_PCB_LISTEN     2
#define MEMP_NUM_TCP_SEG            64
#define MEMP_NUM_SYS_TIMEOUT        10

#define TCP_MSS                     1460
#define TCP_WND                     (8 * TCP_MSS)
#define TCP_SND_BUF                 (8 * TCP_MSS)
#define TCP_SND_QUEUELEN            32

/* The ARM926 can't load a word from an unaligned address: two bytes of
 * padding in front of each frame put the IP header on a 4-byte boundary,
 * and packed structures read field by field wherever that isn't enough. */
#define ETH_PAD_SIZE                2
#define LWIP_CHKSUM_ALGORITHM       2

#define LWIP_RAND()                 ((u32_t)rtlk_random())
unsigned int rtlk_random(void);

#endif
