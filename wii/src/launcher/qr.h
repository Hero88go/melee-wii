/* A QR code of a short text (qr.c): byte mode, level L, versions 1 to 5 */
#ifndef LAUNCHER_QR_H
#define LAUNCHER_QR_H

#define QR_MAX_SIZE 37

typedef struct QrCode {
    int size;                                  /* modules a side */
    unsigned char m[QR_MAX_SIZE][QR_MAX_SIZE]; /* 1 dark */
} QrCode;

/* 0, or -1 when the text is too long (over 106 bytes) */
int qr_encode(QrCode* q, const char* text);

#endif
