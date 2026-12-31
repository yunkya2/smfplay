/*
 * SMFPLAY.X - Standard MIDI File player for the X68000 MIDI board
 * (CZ-6BM1 / PilederX / X68000 Z MIDI board emulation).
 *
 * Plays SMF format 0/1 directly to the MIDI OUT port; no conversion
 * to RCP and no resident driver (RCD etc.) required.
 *
 * Timing: MFP Timer-D interrupt at 1 kHz via IOCS _TIMERDST when
 * available; falls back to IOCS _ONTIME (10 ms) when Timer-D is in
 * use (e.g. CONFIG.SYS PROCESS=).
 *
 * Keys during playback: ESC or Q stops.
 */

#include <stdio.h>
#include <stdlib.h>
#include <x68k/dos.h>
#include <x68k/iocs.h>

#include "smf.h"
#include "panel.h"
#include "ym3802.h"

/* ---- 1 kHz tick from Timer-D interrupt --------------------------- */

volatile unsigned long ms_counter;

/* Interrupt handler: must preserve all registers and return with RTE.
 * addq to memory touches no registers. */
asm(".text\n"
    ".globl timerd_handler\n"
    "timerd_handler:\n"
    "       addq.l  #1,ms_counter\n"
    "       rte\n");
extern void timerd_handler(void);

static int timerd_active;

/* IOCS _TIMERDST via libiocs: handler (NULL to disable), unit, count.
 * Unit 4 = 12.5 us, count 80 -> 1.000 ms.  Returns 0 on success. */
static int timerd_set(void *handler, int unit, int count)
{
    return _iocs_timerdst(handler, unit, count);
}

/* IOCS _ONTIME via libiocs: .sec is centiseconds since boot
 * (despite the name), .day is days.  _ONTIME may return with
 * interrupts masked, so re-enable them (we run in supervisor mode). */
static unsigned long ontime_10ms(void)
{
    struct iocs_time t = _iocs_ontime();
    __asm__ __volatile__("andi.w #0xF8FF,%%sr" ::: "cc", "memory");
    return (unsigned long)t.sec;
}

static unsigned long now_ms(void)
{
    if (timerd_active)
        return ms_counter;
    return ontime_10ms() * 10UL;
}

static void wait_ms(unsigned long ms)
{
    unsigned long start = now_ms();
    while (now_ms() - start < ms)
        ;
}

/* ---- helpers ------------------------------------------------------ */

static unsigned char *load_file(const char *path, unsigned long *out_size)
{
    int fd = _dos_open(path, 0);
    long size;
    unsigned char *buf = NULL;
    if (fd < 0)
        return NULL;
    size = _dos_seek(fd, 0, SEEK_END);
    if (size > 0 && _dos_seek(fd, 0, SEEK_SET) == 0) {
        buf = malloc(size);
        if (buf && _dos_read(fd, (char *)buf, size) != size) {
            free(buf);
            buf = NULL;
        }
    }
    _dos_close(fd);
    if (buf)
        *out_size = (unsigned long)size;
    return buf;
}

static void all_notes_off(int port)
{
    int ch;
    unsigned char msg[3];
    for (ch = 0; ch < 16; ch++) {
        msg[0] = (unsigned char)(0xB0 | ch);
        msg[1] = 123;                   /* All Notes Off */
        msg[2] = 0;
        ym3802_send_buf(port, msg, 3);
        msg[1] = 120;                   /* All Sound Off */
        ym3802_send_buf(port, msg, 3);
        msg[1] = 121;                   /* Reset All Controllers */
        ym3802_send_buf(port, msg, 3);
    }
    ym3802_flush(port);
}

static const unsigned char gs_reset[] = {
    0xF0, 0x41, 0x10, 0x42, 0x12, 0x40, 0x00, 0x7F, 0x00, 0x41, 0xF7
};
static const unsigned char gm_reset[] = {
    0xF0, 0x7E, 0x7F, 0x09, 0x01, 0xF7
};

static void usage(void)
{
    puts("SMFPLAY.X - Standard MIDI File player for X68000 MIDI board\n"
           "usage: SMFPLAY [options] file.mid\n"
           "  -p1 / -p2   MIDI board 1 ($EAFA00, default) / 2 ($EAFA10)\n"
           "  -g          send GS Reset before playing\n"
           "  -m          send GM Reset before playing\n"
           "  -l          loop playback\n"
           "  -n          do not initialise the board (already set up\n"
           "              by a resident driver such as RCD)\n"
           "  -q          simple output without playback panel\n"
           "  -d          debug output and startup times\n"
           "  -P          with -d, profile playback without event logs\n"
           "  -t          do not use Timer-D (10 ms timing)\n"
           "ESC or Q stops playback.");
}

/* DOS _SUPER (_dos_super) cannot be nested, so enter supervisor mode once here
 * and run the whole program in it. */
/* Use one clock across Timer-D installation. Handle midnight. */
static unsigned long stage_ms(unsigned long from, unsigned long to)
{
    return (to >= from ? to - from : 8640000UL - from + to) * 10UL;
}

static int real_main(int argc, char **argv);
int main(int argc, char **argv)
{
    int ssp = _dos_super(0);
    int rc = real_main(argc, argv);
    _dos_super(ssp);
    return rc;
}
static int real_main(int argc, char **argv)
{
    const char *path = NULL;
    int port = 1, send_gs = 0, send_gm = 0, loop = 0, no_init = 0;
    int debug = 0, no_timerd = 0, panel = 1;
    unsigned long elapsed = 0, end_ms;
    int i, stopped = 0;
    unsigned char *buf;
    unsigned long size;
    smf_map map = {0};
    smf_event *events = NULL;
    size_t count = 0;
    smf_info info;
    int rc;

    int profile = 0, measured = 0;
    unsigned long stamp[9] = {0};
    setbuf(stdout, NULL);
    for (i = 1; i < argc; i++) {
        if (argv[i][0] == '-' || argv[i][0] == '/') {
            switch (argv[i][1]) {
            case 'p': port = (argv[i][2] == '2') ? 2 : 1; break;
            case 'g': send_gs = 1; break;
            case 'm': send_gm = 1; break;
            case 'l': loop = 1; break;
            case 'n': no_init = 1; break;
            case 'd': debug = 1; break;
            case 'P': profile = 1; break;
            case 'q': panel = 0; break;
            case 't': no_timerd = 1; break;
            default: usage(); return 1;
            }
        } else {
            path = argv[i];
        }
    }
    if (!path) {
        usage();
        return 1;
    }

    if (debug && !profile)
        panel = 0;
    if (debug) stamp[0] = ontime_10ms();
    buf = load_file(path, &size);
    if (debug) stamp[1] = ontime_10ms();
    if (!buf) {
        printf("SMFPLAY: cannot read %s\n", path);
        return 1;
    }
    rc = smf_parse_map(buf, size, &events, &count, &info, panel ? &map : NULL);
    free(buf);
    if (rc != 0) {
        printf("SMFPLAY: %s: not a playable SMF (error %d)\n", path, rc);
        return 1;
    }
    end_ms = (unsigned long)(info.duration_us / 1000UL);
    if (debug) stamp[2] = ontime_10ms();
    if (!panel) {
        printf("%s: format %d, %d track(s), %lu events, %lu.%01lu sec\n",
               path, info.format, info.ntracks, (unsigned long)count,
               (unsigned long)((info.duration_us + 50000UL) / 1000000UL),
               (unsigned long)(((info.duration_us + 50000UL) / 100000UL) % 10UL));
        if (info.title[0])
            printf("title: %s\n", info.title);
    }

    if (debug) stamp[3] = ontime_10ms();
    /* Start the 1 kHz tick if Timer-D is free. */
    ms_counter = 0;
    timerd_active = !no_timerd && (timerd_set((void *)timerd_handler, 4, 80) == 0);
    if (debug) stamp[4] = ontime_10ms();
    if (debug && !profile) printf("debug: timerd_active=%d\n", timerd_active);
    if (!timerd_active)
        printf("(Timer-D in use; using 10 ms timing)\n");

    if (debug) stamp[5] = ontime_10ms();
    {
        int probe_rc, init_step = 0;
        probe_rc = ym3802_probe(port);
        if (probe_rc == 0 && !no_init)
            init_step = ym3802_init(port);
        if (probe_rc != 0) {
            if (timerd_active)
                timerd_set(NULL, 0, 0);
            printf("SMFPLAY: no MIDI board at $EAFA%02X\n",
                   (port - 1) * 0x10);
            free(map.items);
            smf_free(events);
            return 1;
        }
        if (init_step != 0) {
            if (timerd_active)
                timerd_set(NULL, 0, 0);
            printf("SMFPLAY: MIDI board init failed at step %d\n",
                   init_step);
            free(map.items);
            smf_free(events);
            return 1;
        }
    }
    if (debug) stamp[6] = ontime_10ms();

    if (panel)
        panel_open(path, info.title, end_ms, size, info.ntracks, &map);
    if (debug) stamp[7] = ontime_10ms();

    do {
        unsigned long start_ms;
        size_t idx;

        if (send_gs || send_gm) {
            if (send_gs)
                ym3802_send_buf(port, gs_reset, sizeof(gs_reset));
            if (send_gm)
                ym3802_send_buf(port, gm_reset, sizeof(gm_reset));
            ym3802_flush(port);
            wait_ms(100);       /* module needs time after reset */
        }

        if (panel)
            panel_restart(send_gs || send_gm);
        if (debug && !measured) {
            stamp[8] = ontime_10ms();
            measured = 1;
        }
        start_ms = now_ms();
        for (idx = 0; idx <= count && !stopped; idx++) {
            /* Include the trailing silence through End of Track. */
            unsigned long target_ms = idx == count ? end_ms :
                (unsigned long)(events[idx].time_us / 1000UL);
            while ((elapsed = now_ms() - start_ms) < target_ms) {
                if (_iocs_b_keysns()) {
                    int key = _iocs_b_keyinp() & 0xFF;
                    if (key == 0x1B || key == 'q' || key == 'Q') {
                        stopped = 1;
                        break;
                    }
                }
                if (panel && target_ms - elapsed > (timerd_active ? 5UL : 10UL))
                    panel_update(elapsed);
            }
            if (stopped || idx == count)
                break;
            if (debug && !profile && (idx < 20 || idx % 100 == 0))
                printf("debug: event %lu t %lu len %lu\n",
                       (unsigned long)idx,
                       (unsigned long)(events[idx].time_us / 1000UL),
                       (unsigned long)events[idx].len);
            rc = ym3802_send_buf(port, events[idx].data, events[idx].len);
            if (rc != 0)
                stopped = 1;
            else if (panel)
                panel_event(events[idx].data, events[idx].len);
        }
    } while (loop && !stopped);

    all_notes_off(port);

    if (timerd_active)
        timerd_set(NULL, 0, 0);
    if (panel)
        panel_finish(stopped ? elapsed : end_ms);
    if (debug) {
        static const char *const stages[] = {
            "load", "parse", "info", "timer", "timer_log", "init", "panel_open", "reset"
        };
        printf("startup ms (Timer-D=%d):", timerd_active);
        for (i = 0; i < 8; ++i)
            printf(" %s=%lu", stages[i], stage_ms(stamp[i], stamp[i+1]));
        printf(" total=%lu\n", stage_ms(stamp[0], stamp[8]));
    }
    if (rc != 0)
        printf("SMFPLAY: MIDI transmit error %d\n", rc);
    free(map.items);
    smf_free(events);
    printf(stopped ? "stopped.\n" : "done.\n");
    return 0;
}
