/*
 * ym3802.c - transmit-only driver for the X68000 MIDI board
 * (CZ-6BM1 and compatibles such as PilederX / X68000 Z MIDI board
 * emulation), based on the Yamaha YM3802 MCS.
 *
 * Register map (base = $EAFA00 for board 1, $EAFA10 for board 2):
 *   base+$01  R00  interrupt vector (read)
 *   base+$03  R01  group select (bits 3-0) / initial clear (bit 7)
 *   base+$05  R02  interrupt status (read)
 *   base+$07  R03  interrupt clear (write)
 *   base+$09  R?4  banked register, low digit 4
 *   base+$0B  R?5  banked register, low digit 5
 *   base+$0D  R?6  banked register, low digit 6
 *   base+$0F  R?7  banked register, low digit 7
 * where ? is the group number written to R01.
 *
 * Registers used here:
 *   R06  interrupt enable (group 0)
 *   R14  MIDI real-time message control (group 1)
 *   R44  transmitter rate / output connection (group 4)
 *   R45  transmitter mode (group 4)
 *   R54  FIFO-Tx status (group 5): bit7 empty, bit6 ready, bit0 busy
 *   R55  FIFO-Tx control (group 5): bit0 transmitter enable
 *   R56  FIFO-Tx data (group 5)
 *
 * Board clocks (CZ-6BM1): CLKM = 1 MHz, so the transmitter rate
 * selection "01xxx" (CLKM/32) gives the MIDI rate of 31250 bps.
 * R45 = $00 selects 8 data bits, no parity, 1 stop bit.
 *
 * References: Outside X68000 (1993), MIDI board chapter;
 * MAME ym3802 device; px68k midi.c (R54 status bits).
 */

#include "ym3802.h"

#define REG(port, off) \
    (*(volatile unsigned char *)(0x00EAFA00UL + ((port) - 1) * 0x10 + (off)))

#define R01(port) REG(port, 0x03)
#define R03(port) REG(port, 0x07)
#define RX4(port) REG(port, 0x09)
#define RX5(port) REG(port, 0x0B)
#define RX6(port) REG(port, 0x0D)

static void set_group(int port, int group)
{
    R01(port) = (unsigned char)group;
}

int ym3802_probe(int port)
{
    unsigned char scratch;
    set_group(port, 5);
    scratch = RX4(port);                /* R54 */
    if (scratch == 0xFF || !(scratch & 0x40))
        return -1;
    return 0;
}

int ym3802_init(int port)
{
    static const struct { int off; unsigned char val; } seq[] = {
        /* Disable interrupt sources (R06) and clear pending flags (R03). */
        { 0x03, 0x00 }, { 0x0D, 0x00 }, { 0x07, 0xFF },
        { 0x03, 0x04 }, { 0x09, 0x08 }, { 0x0B, 0x00 },
        { 0x03, 0x05 }, { 0x0B, 0x01 }
    };
    unsigned i;
    for (i = 0; i < sizeof(seq) / sizeof(seq[0]); i++) {
        REG(port, seq[i].off) = seq[i].val;
    }
    return 0;
}

int ym3802_send(int port, unsigned char byte)
{
    long timeout = 2000000L;
    set_group(port, 5);
    while (!(RX4(port) & 0x40)) {
        if (--timeout == 0)
            return -1;
    }
    RX6(port) = byte;
    return 0;
}

int ym3802_send_buf(int port, const unsigned char *data, unsigned long len)
{
    unsigned long i;
    for (i = 0; i < len; i++) {
        if (ym3802_send(port, data[i]) != 0)
            return -1;
    }
    return 0;
}

void ym3802_flush(int port)
{
    long timeout = 2000000L;
    set_group(port, 5);
    /* Wait for FIFO empty (bit7) and transmitter not busy (bit0). */
    while ((RX4(port) & 0x81) != 0x80) {
        if (--timeout == 0)
            break;
    }
}
