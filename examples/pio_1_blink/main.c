/**
 * @file main.c
 * @brief PIO lesson 1: blink the LED with a PIO state machine
 * @author STM32World <lth@stm32world.com>
 * @date 2026
 *
 * Copyright (c) 2026 STM32World <lth@stm32world.com>
 *
 * The CPU loads a tiny program (blink.pio) into a PIO block, starts a state machine and is then
 * free. The LED blinks without any help from the CPU, while the main loop just counts how many
 * times it gets round between ticks, to show that the CPU is doing something else.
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

#include "blink4.pio.h" // Generated from blink.pio by pioasm

#ifndef BLINK_HZ
#define BLINK_HZ 2.0f // Full blinks (on + off) per second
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

    // Find a PIO block with room for the program and a free state machine that can reach the LED.
    // Each PIO block sees 32 GPIOs at a time; the LED is on GPIO 37, so the block's GPIO base must
    // be 16 (GPIO 16..47). The last argument lets the SDK set that up for us.
    bool ok = pio_claim_free_sm_and_add_program_for_gpio_range(&blink_program, &pio, &sm, &offset, PICO_DEFAULT_LED_PIN, 1, true);
    hard_assert(ok);

    float div = blink_program_init(pio, sm, offset, PICO_DEFAULT_LED_PIN, BLINK_HZ);

    printf("PIO%u, state machine %u, program at offset %u (%u instructions)\n", PIO_NUM(pio), sm, offset, blink_program.length);
    printf("GPIO base: %u, LED on GPIO %u\n", pio_get_gpio_base(pio), PICO_DEFAULT_LED_PIN);
    // printf("Clock divider: %.2f -> PIO clock %.1f Hz -> blink %.2f Hz\n", div, clock_get_hz(clk_sys) / div, clock_get_hz(clk_sys) / div / blink_CYCLES_PER_BLINK);

    uint32_t now, loop_cnt = 0, next_tick = TICK_DELAY;

    // Main loop for Core 0: the LED is not touched here, PIO does all the blinking
    while (true) {

        now = systick;

        if (now >= next_tick) {
            printf("Core 0 tick %lu (loop = %lu)\n", now / 1000, loop_cnt);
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
