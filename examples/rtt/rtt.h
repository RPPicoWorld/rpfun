/**
 * @file rtt.h
 * @brief Minimal RTT (Real Time Transfer) channel for debug probes
 * @author STM32World <lth@stm32world.com>
 * @date 2026
 *
 * Copyright (c) 2026 STM32World <lth@stm32world.com>
 *
 * A small, independent implementation of the publicly documented RTT memory
 * layout: a control block in RAM, starting with the ID string "SEGGER RTT",
 * followed by ring buffer descriptors. A debug probe or host tool (OpenOCD,
 * pyOCD, probe-rs, ...) finds the block over SWD and moves data in and out of
 * the ring buffers while the target keeps running.
 */

#ifndef RTT_H_
#define RTT_H_

#include <stddef.h>
#include <stdint.h>

#define RTT_UP_BUFFERS 1
#define RTT_DOWN_BUFFERS 1

#ifndef RTT_UP_SIZE
#define RTT_UP_SIZE 2048
#endif

#ifndef RTT_DOWN_SIZE
#define RTT_DOWN_SIZE 64
#endif

typedef struct {
    const char *name;
    char *buffer;
    uint32_t size;
    volatile uint32_t wr_off; // written by the producer
    volatile uint32_t rd_off; // written by the consumer
    uint32_t flags;           // 0 = drop data that does not fit
} rtt_buffer_t;

typedef struct {
    char id[16];
    int32_t max_up_buffers;
    int32_t max_down_buffers;
    rtt_buffer_t up[RTT_UP_BUFFERS];     // target -> host
    rtt_buffer_t down[RTT_DOWN_BUFFERS]; // host -> target
} rtt_control_block_t;

extern rtt_control_block_t rtt_cb;

void rtt_init(void);
size_t rtt_write(const char *data, size_t len); // returns bytes accepted
size_t rtt_read(char *data, size_t len);        // returns bytes read
uint32_t rtt_dropped(void);

// Route printf() through RTT as well (pico_stdio driver)
void rtt_stdio_init(void);

#endif /* RTT_H_ */

// vim: ts=4 et nowrap
