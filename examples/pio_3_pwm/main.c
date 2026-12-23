/**
 * @file main.c
 * @brief PIO lesson 3: PWM by hand, with the CPU feeding the state machine through the TX FIFO
 * @author STM32World <lth@stm32world.com>
 * @date 2026
 *
 * Copyright (c) 2026 STM32World <lth@stm32world.com>
 *
 * Two state machines in the same PIO block run the same PWM program (pwm.pio) from the same
 * place in program memory: one on the LED, one on SCOPE_PIN. The CPU sends each of them a new
 * high time through its TX FIFO whenever it likes. The LED fades up and down, and the scope pin
 * sweeps from 1 % to 99 % duty cycle in 1 % steps, one step every SWEEP_DELAY ms. Once a second
 * the current duty cycle is printed on the UART.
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

#include "pwm.pio.h" // Generated from pwm.pio by pioasm

#ifndef SCOPE_PIN
#define SCOPE_PIN 38 // PE4 on the Streamline header (position A16), next to the LED
#endif

#ifndef PWM_HZ
#define PWM_HZ 10000.0f // PWM frequency on both pins
#endif

#ifndef FADE_DELAY
#define FADE_DELAY 10 // ms between LED brightness steps
#endif

#ifndef FADE_STEPS
#define FADE_STEPS 100 // steps from off to full brightness: 100 x 10 ms = 1 s up, 1 s down
#endif

#ifndef SWEEP_DELAY
#define SWEEP_DELAY 20 // ms between scope duty steps: 99 x 20 ms = about 2 s per sweep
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
    uint led_sm, scope_sm;
    uint offset;

    // Find a PIO block with room for the program and a free state machine that can reach both
    // pins (GPIO 37 and 38, so the GPIO base must be 16), and load the program
    bool ok = pio_claim_free_sm_and_add_program_for_gpio_range(&pwm_program, &pio, &led_sm, &offset, PICO_DEFAULT_LED_PIN, 2, true);
    hard_assert(ok);

    // A second state machine in the same block runs the same program, from the same offset
    scope_sm = pio_claim_unused_sm(pio, true);

    uint32_t led_period = pwm_program_init(pio, led_sm, offset, PICO_DEFAULT_LED_PIN, PWM_HZ);
    uint32_t scope_period = pwm_program_init(pio, scope_sm, offset, SCOPE_PIN, PWM_HZ);

    uint32_t sys_hz = clock_get_hz(clk_sys);
    uint32_t div = pio->sm[scope_sm].clkdiv >> PIO_SM0_CLKDIV_INT_LSB; // Whole-number divider, no fraction

    printf("PIO%u, program at offset %u (%u instructions)\n", PIO_NUM(pio), offset, pwm_program.length);
    printf("GPIO base: %u, state machine %u on GPIO %u (LED), state machine %u on GPIO %u (scope)\n", pio_get_gpio_base(pio), led_sm, PICO_DEFAULT_LED_PIN, scope_sm, SCOPE_PIN);
    printf("Requested %.1f Hz -> clock divider %lu, PIO clock %lu Hz, %lu PIO cycles per period\n", (double)PWM_HZ, div, sys_hz / div, scope_period);
    printf("PWM %.3f Hz, duty cycle %.3f %% to %.3f %% in steps of %.4f %%\n", (double)sys_hz / div / scope_period, 100.0 * pwm_MIN_HIGH_CYCLES / scope_period, 100.0 * (scope_period - pwm_MIN_LOW_CYCLES) / scope_period, 100.0 / scope_period);

    // The TX FIFO holds 4 words. The state machine takes one word per PWM period (1 ms), so if
    // the CPU sends faster than that, pio_sm_put_blocking() has to wait. Send 8 words in a row
    // (all 50 %, so the output doesn't change) and time each one. The times are printed
    // afterwards: a printf at 921600 baud takes longer than a word, and would hide the effect.
    uint32_t put_us[8];
    uint put_level[8];
    uint32_t start = time_us_32();
    for (int i = 0; i < 8; ++i) {
        pwm_program_set_high(pio, scope_sm, scope_period, scope_period / 2);
        put_us[i] = time_us_32() - start;
        put_level[i] = pio_sm_get_tx_fifo_level(pio, scope_sm);
    }
    printf("Sent 8 words to state machine %u as fast as possible:\n", scope_sm);
    for (int i = 0; i < 8; ++i) {
        printf("  word %d in after %4lu us, TX FIFO level %u\n", i + 1, put_us[i], put_level[i]);
    }

    uint32_t now, loop_cnt = 0, next_tick = TICK_DELAY, next_fade = FADE_DELAY, next_sweep = SWEEP_DELAY;
    uint32_t fade_step = 0;  // 0 .. 2 x FADE_STEPS: up, then down
    uint32_t scope_duty = 0; // in %, stepped 1 .. 99
    uint32_t scope_high = 0; // high time actually sent, in PIO cycles

    // Main loop for Core 0: the pins are not touched here. The CPU only sends a new high time
    // now and then, the state machines do the PWM.
    while (true) {

        now = systick;

        if (now >= next_fade) {
            // Triangle 0 .. FADE_STEPS .. 0, squared, because the eye sees brightness roughly as
            // the square root of the duty cycle: a linear fade would look like it is mostly on
            uint32_t b = fade_step <= FADE_STEPS ? fade_step : 2 * FADE_STEPS - fade_step;
            pwm_program_set_high(pio, led_sm, led_period, (uint32_t)((uint64_t)led_period * b * b / (FADE_STEPS * FADE_STEPS)));

            if (++fade_step >= 2 * FADE_STEPS) {
                fade_step = 0;
            }
            next_fade = now + FADE_DELAY;
        }

        if (now >= next_sweep) {
            scope_duty = scope_duty >= 99 ? 1 : scope_duty + 1;
            scope_high = pwm_program_set_percent(pio, scope_sm, scope_period, scope_duty);
            next_sweep = now + SWEEP_DELAY;
        }

        if (now >= next_tick) {
            printf("Core 0 tick %5lu (loop = %lu) scope duty %2lu %% (%lu of %lu cycles high)\n", now / 1000, loop_cnt, scope_duty, scope_high, scope_period);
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
