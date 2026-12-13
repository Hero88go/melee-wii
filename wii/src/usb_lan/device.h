#pragma once
#define RTLNET_DRIVER_RTL815X	1	/* Realtek (FreeBSD's if_ure) */
#define RTLNET_DRIVER_AX88179	2	/* ASIX gigabit (FreeBSD's if_axge) */
#define RTLNET_DRIVER_RTL8156	3	/* Realtek 2.5G: RTL815X's framing, its own link */
#define RTLNET_DRIVER_AX88179A	4	/* ASIX AX88179A family, native mode (AX88772D/E) */
#define RTLNET_DRIVER_LAST	RTLNET_DRIVER_AX88179A

/* The chip, as the loader identified it (for the log) */
#define RTLNET_CHIP_8152	1
#define RTLNET_CHIP_8153	2
#define RTLNET_CHIP_8153B	3
#define RTLNET_CHIP_8156	4
#define RTLNET_CHIP_8156B	5
#define RTLNET_CHIP_AX88178A	0x21
#define RTLNET_CHIP_AX88179	0x22
#define RTLNET_CHIP_AX88179A	0x23
#define RTLNET_CHIP_AX88772D	0x24

typedef struct {
	unsigned int magic;		/* RTLNET_HANDOFF_MAGIC: an adapter is ready */
	unsigned int version;		/* RTLNET_HANDOFF_VERSION */
	int device_id;			/* IOS's /dev/usb/ven id of the adapter */
	unsigned short vid, pid;
	unsigned char ep_in, ep_out;	/* bulk endpoints */
	unsigned short ep_out_mps;	/* bulk OUT max packet size */
	unsigned int chip;		/* RTLNET_CHIP_* */
	unsigned short chip_version;	/* Realtek: PLA_TCR1's version bits; ASIX: bcdDevice */
	unsigned short rx_bufsz;	/* bytes per bulk IN read (the chip's aggregate) */
	unsigned char mac[6];
	unsigned char full_speed;	/* 1: USB 1.1 */
	unsigned char driver;		/* RTLNET_DRIVER_* */
	unsigned int code_size;		/* bytes copied to RTLNET_CODE_PPC */
	unsigned int code_sum;		/* their sum of words, checked by the kernel */
	char note[64];			/* what the loader saw (for the kernel's log) */
} __attribute__((aligned(32))) RtlNetHandoff;


int mu_detect(RtlNetHandoff *);
void mu_close_adapter(unsigned driver);
