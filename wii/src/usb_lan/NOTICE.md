# Experimental USB LAN for Melee Unlocked on Wii

Ported from [dsoublet/SlippWii realtek-lan](https://github.com/dsoublet/SlippWii/tree/ced53dd1ad11cfe98537d89370b3aeeab8714075) at ced53dd1ad11cfe98537d89370b3aeeab8714075. Credit to dsoublet and SlippWii contributors. The original project uses GPL-2.0. Preserve the original driver notices and lwIP COPYING.

The loader chip setup, kernel frame parsers, link handling, Ethernet and socket code run on PowerPC with libogc. No Nintendont kernel image, shared ARM memory or IOS patch is used. The optional build uses a private lwIP heap. No physical adapter compatibility is verified for MU.
