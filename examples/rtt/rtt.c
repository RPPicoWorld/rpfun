/**
 * @file rtt.c
 * @brief Minimal RTT (Real Time Transfer) channel for debug probes
 * @author STM32World <lth@stm32world.com>
 * @date 2026
 *
 * Copyright (c) 2026 STM32World <lth@stm32world.com>
 */

#include <string.h>

#include "hardware/sync.h"
#include "pico/stdio.h"
#include "pico/stdio/driver.h"

#include "rtt.h"

// Aligned so a probe scanning RAM in words finds the ID quickly
rtt_control_block_t rtt_cb __attribute__((aligned(16)));

static char up_buffer[RTT_UP_SIZE];
static char down_buffer[RTT_DOWN_SIZE];
static uint32_t dropped;

void rtt_init(void) {
    rtt_cb.max_up_buffers = RTT_UP_BUFFERS;
    rtt_cb.max_down_buffers = RTT_DOWN_BUFFERS;

    rtt_cb.up[0] = (rtt_buffer_t){"Terminal", up_buffer, sizeof(up_buffer), 0, 0, 0};
    rtt_cb.down[0] = (rtt_buffer_t){"Terminal", down_buffer, sizeof(down_buffer), 0, 0, 0};

    // Write the ID last, back to front, so a scanner never finds a half
    // initialised block, and so the complete string does not sit in flash
    // (where a careless scanner might find it instead of the RAM copy).
    static const char id_reversed[] = "TTR REGGES";
    __dmb();
    for (int i = sizeof(id_reversed) - 2, j = 0; i >= 0; --i, ++j) {
        rtt_cb.id[j] = id_reversed[i];
    }
    __dmb();
}

size_t rtt_write(const char *data, size_t len) {
    rtt_buffer_t *b = &rtt_cb.up[0];
    uint32_t wr = b->wr_off;
    uint32_t rd = b->rd_off;
    uint32_t space = (rd > wr) ? rd - wr - 1 : b->size - wr + rd - 1;
    size_t n = len < space ? len : space;

    dropped += len - n;

    size_t first = b->size - wr;
    if (first > n)
        first = n;
    memcpy(b->buffer + wr, data, first);
    memcpy(b->buffer, data + first, n - first);

    wr += n;
    if (wr >= b->size)
        wr -= b->size;
    __dmb(); // data visible before the new write offset
    b->wr_off = wr;
    return n;
}

size_t rtt_read(char *data, size_t len) {
    rtt_buffer_t *b = &rtt_cb.down[0];
    uint32_t rd = b->rd_off;
    uint32_t wr = b->wr_off;
    size_t n = 0;

    __dmb();
    while (rd != wr && n < len) {
        data[n++] = b->buffer[rd];
        if (++rd >= b->size)
            rd = 0;
    }
    __dmb();
    b->rd_off = rd;
    return n;
}

uint32_t rtt_dropped(void) {
    return dropped;
}

// ---- pico_stdio driver ------------------------------------------------------

static void rtt_out_chars(const char *buf, int len) {
    rtt_write(buf, (size_t)len);
}

static int rtt_in_chars(char *buf, int len) {
    size_t n = rtt_read(buf, (size_t)len);
    return n ? (int)n : PICO_ERROR_NO_DATA;
}

static stdio_driver_t rtt_stdio = {
    .out_chars = rtt_out_chars,
    .in_chars = rtt_in_chars,
#if PICO_STDIO_ENABLE_CRLF_SUPPORT
    .crlf_enabled = PICO_STDIO_DEFAULT_CRLF,
#endif
};

void rtt_stdio_init(void) {
    rtt_init();
    stdio_set_driver_enabled(&rtt_stdio, true);
}

// vim: ts=4 et nowrap
