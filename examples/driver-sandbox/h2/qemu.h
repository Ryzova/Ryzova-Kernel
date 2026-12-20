/* SPDX-License-Identifier: GPL-3.0-only */
/* Shared by the two dedicated guest brokers. Include after usb.h and h2.h. */
int h2dedicated(void);
int h2usbport(Dev*, H2Port*);
int h2getprotocol(Dev*);
int h2setprotocol(Dev*, int);
int h2readusb(int, unsigned char*, int);
