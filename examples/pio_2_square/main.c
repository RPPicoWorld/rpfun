/**
 * @file main.c
 * @brief PIO lesson 2: a square wave with side-set
 * @author STM32World <lth@stm32world.com>
 * @date 2026
 *
 * Copyright (c) 2026 STM32World <lth@stm32world.com>
 *
 * The CPU loads a two-instruction program (square.pio) into a PIO block and starts a state
 * machine, which then outputs a square wave on SQUARE_PIN using side-set. The clock divider is
 * worked out from the requested frequency, and the divider and frequency actually achieved are
 * printed at boot, ready to be checked on a scope.
 *
 */

// Include necessary headers from the Pico SDK

#include "hardware/clocks.h" // For clock frequency information
#include "hardware/pio.h"    // For PIO access
#include "hardware/timer.h"  // Required for hardware timer access
#include "pico/stdlib.h"     // For sleep and stdio initialization

// Include standard I/O for printf
#include <stdint.h>
#include <stdio.h>

#include "square.pio.h" // Generated from square2.pio by pioasm (or square.pio.h, both have square_program_init())

#ifndef SQUARE_PIN
#define SQUARE_PIN 38 // PE4 on the Streamline header (position A16), next to the LED
#endif

#ifndef SQUARE_HZ
#define SQUARE_HZ 1500000.0f // Requested output frequency
#endif

#ifndef TICK_DELAY
#define TICK_DELAY 1000 // 1000ms = 1 second
#endif

// Volatile variable to mimic STM32's uwTick
static volatile uint32_t systick = 0;

// Function prototypes (the functions are at the end of the file, after main)
bool on_timer_tick(struct repeating_timer *t);
void universal_tick_init(void);

/**
 * @brief Main entry point for Core 0.
 */
int main() {

    stdio_init_all(); // Initialize all standard I/O (UART, USB, etc.)

    // Explicitly override the baud rate for UART0 to 921600 for better performance with the SDK's printf implementation
    uart_set_baudrate(uart0, 921600);

    // Give UART a moment to stabilize
    sleep_ms(50);

    printf("\n\n\nCore 0: Booting...\n");
    printf("Running on %s at %d MHz\n",
#ifdef __riscv
           "RISC-V",
#else
           "Arm Cortex-M33",
#endif
           frequency_count_khz(CLOCKS_FC0_SRC_VALUE_CLK_SYS) / 1000);

    // Start the heartbeat (Cross-Platform)
    universal_tick_init();

    PIO pio;
    uint sm;
    uint offset;

    // Find a PIO block with room for the program and a free state machine that can reach the
    // output pin. GPIO 38 is above 31, so the block's GPIO base must be 16 (GPIO 16..47); the
    // last argument lets the SDK set that up for us.
    bool ok = pio_claim_free_sm_and_add_program_for_gpio_range(&square_program, &pio, &sm, &offset, SQUARE_PIN, 1, true);
    hard_assert(ok);

    float div = square_program_init(pio, sm, offset, SQUARE_PIN, SQUARE_HZ);

    uint32_t sys_hz = clock_get_hz(clk_sys);

    printf("PIO%u, state machine %u, program at offset %u (%u instructions)\n", PIO_NUM(pio), sm, offset, square_program.length);
    printf("GPIO base: %u, square wave on GPIO %u\n", pio_get_gpio_base(pio), SQUARE_PIN);
    printf("%u PIO cycles per period: %.1f Hz (divider 1) down to %.1f Hz (divider 65535 + 255/256)\n", square_CYCLES_PER_PERIOD, (double)sys_hz / square_CYCLES_PER_PERIOD, (double)sys_hz / (65535.0 + 255.0 / 256.0) / square_CYCLES_PER_PERIOD);
    printf("Requested %.1f Hz -> clock divider %.8f (%lu + %lu/256)\n", (double)SQUARE_HZ, (double)div, (uint32_t)div, (uint32_t)((div - (uint32_t)div) * 256.0f));
    printf("PIO clock %.3f Hz -> square wave %.5f Hz\n", sys_hz / (double)div, sys_hz / (double)div / square_CYCLES_PER_PERIOD);

    uint32_t now, loop_cnt = 0, next_tick = TICK_DELAY;

    // Main loop for Core 0: the pin is not touched here, PIO does all the work
    while (true) {

        now = systick;

        if (now >= next_tick) {
            printf("Core 0 tick %5lu (loop = %lu)\n", now / 1000, loop_cnt);
            loop_cnt = 0;
            next_tick = now + TICK_DELAY;
        }

        ++loop_cnt;

        tight_loop_contents(); // Allow other tasks to run and prevent CPU hogging
    }
}

/**
 * @brief Callback for the repeating timer.
 * Works on both ARM and RISC-V.
 */
bool on_timer_tick(struct repeating_timer *t) {
    systick++;
    return true; // Keep the timer running
}

/**
 * @brief Universal tick initialization using the SDK timer pool.
 */
void universal_tick_init(void) {
    static struct repeating_timer timer;
    // Negative delay means "measure from the start of the last callback"
    // to avoid jitter. -1ms = 1000us frequency.
    add_repeating_timer_ms(-1, on_timer_tick, NULL, &timer);
}

// vim: ts=4 et nowrap
