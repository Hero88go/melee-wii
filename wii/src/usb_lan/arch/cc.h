#pragma once
#include <stdint.h>
#include <sys/types.h>
#include <string.h>
#ifndef BYTE_ORDER
#define BYTE_ORDER BIG_ENDIAN
#endif
#define LWIP_PLATFORM_DIAG(x) ((void)0)
#define LWIP_PLATFORM_ASSERT(x) ((void)0)
#define PACK_STRUCT_STRUCT __attribute__((packed))
