/* ym3802.h - CZ-6BM1 / compatible MIDI board (YM3802) transmit layer */
#ifndef YM3802_H
#define YM3802_H

/* port: 1 = $EAFA00 (first board), 2 = $EAFA10 (second board).
 * Returns 0 if a board responds at the address, -1 otherwise.
 * Must be called in supervisor mode. */
int ym3802_probe(int port);

/* Initialise the YM3802 for MIDI transmission (31250 bps, 8N1,
 * polling, no interrupts).  Supervisor mode required. */
int ym3802_init(int port);

/* Send one byte, waiting for FIFO space.  Returns 0 on success,
 * -1 on timeout.  Supervisor mode required. */
int ym3802_send(int port, unsigned char byte);

/* Send a buffer.  Returns 0 on success, -1 on timeout. */
int ym3802_send_buf(int port, const unsigned char *data, unsigned long len);

/* Wait until the transmit FIFO is empty and the transmitter is idle
 * (bounded wait). */
void ym3802_flush(int port);

#endif
