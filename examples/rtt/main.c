/**
 * @file main.c
 * @brief RTT console and a profiling workload
 * @author STM32World <lth@stm32world.com>
 * @date 2026
 *
 * Copyright (c) 2026 STM32World <lth@stm32world.com>
 *
 * Based on the sysinfo example. printf() goes to UART0 and to an RTT channel, so the
 * output can be read by a debug probe over SWD without a UART. Both cores run a
 * small workload with functions of known relative cost, which makes the result of
 * PC sampling (statistical profiling) easy to check:
 * - work_heavy() ~60 %, work_medium() ~30 %, work_light() ~10 % of core 0
 * - work_core1() on core 1
 * Characters received over RTT (or UART) are echoed back.
 *
 */

// Include necessary headers from the Pico SDK

#include "hardware/adc.h"    // For ADC access (if needed)
#include "hardware/clocks.h" // For clock frequency information
#include "hardware/dma.h"    // For DMA access (if needed)
#include "hardware/gpio.h"   // For GPIO control
#include "hardware/timer.h"  // Required for hardware timer access
#include "hardware/vreg.h"   // Needed for voltage scaling
#include "pico/bootrom.h"    // For flash command execution
#include "pico/multicore.h"  // For multicore support
#include "pico/stdlib.h"     // For sleep and stdio initialization

// Include standard I/O for printf
#include <stdint.h>
#include <stdio.h>

#include "rtt.h"     // RTT channel
#include "sysinfo.h" // For system information retrieval

#ifndef LED_DELAY
#define LED_DELAY 500 // 500ms
#endif

#ifndef TICK_DELAY
#define TICK_DELAY 1000
#endif

// Mutex for synchronizing access to printf
auto_init_mutex(printf_mutex);

// Volatile variable to mimic STM32's uwTick
static volatile uint32_t systick = 0;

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
void universal_tick_init() {
    static struct repeating_timer timer;
    // Negative delay means "measure from the start of the last callback"
    // to avoid jitter. -1ms = 1000us frequency.
    add_repeating_timer_ms(-1, on_timer_tick, NULL, &timer);
}

// Perform initialisation
int pico_led_init(void) {
    gpio_init(PICO_DEFAULT_LED_PIN);              // The LED pin is defined in the board header as PICO_DEFAULT_LED_PIN
    gpio_set_dir(PICO_DEFAULT_LED_PIN, GPIO_OUT); // Set the LED pin as an output
    return PICO_OK;
}

/**
 * @brief Toggles the state of the default LED.
 */
void pico_toggle_led() {
    gpio_xor_mask64(((uint64_t)1 << PICO_DEFAULT_LED_PIN));
}

// ---- workload with known relative cost ------------------------------------------

#define WORK_UNIT 200

static volatile uint32_t work_sink;

static uint32_t __attribute__((noinline)) work_unit(uint32_t x, uint32_t n) {
    for (uint32_t i = 0; i < n * WORK_UNIT; ++i) {
        x = x * 1664525u + 1013904223u;
        x ^= x >> 13;
    }
    return x;
}

void __attribute__((noinline)) work_heavy(void) {
    work_sink = work_unit(work_sink, 6);
}

void __attribute__((noinline)) work_medium(void) {
    work_sink = work_unit(work_sink + 1, 3);
}

void __attribute__((noinline)) work_light(void) {
    work_sink = work_unit(work_sink + 2, 1);
}

void __attribute__((noinline)) work_core1(void) {
    static volatile uint32_t sink1;
    uint32_t x = sink1;
    for (uint32_t i = 0; i < 4 * WORK_UNIT; ++i) {
        x = (x << 3) ^ (x >> 5) ^ i;
    }
    sink1 = x;
}

static void print_debug_info(void) {
#ifdef __riscv
    uint32_t misa, mhartid;
    asm volatile("csrr %0, misa" : "=r"(misa));
    asm volatile("csrr %0, mhartid" : "=r"(mhartid));
    printf("misa = 0x%08lx, mhartid = %lu\n", misa, mhartid);
#else
    volatile uint32_t *dwt_ctrl = (volatile uint32_t *)0xE0001000;
    printf("DWT_CTRL = 0x%08lx (NUMCOMP %lu)\n", *dwt_ctrl, *dwt_ctrl >> 28);
#endif
    printf("RTT control block at %p, up buffer %u bytes at %p\n", (void *)&rtt_cb,
           (unsigned)rtt_cb.up[0].size, rtt_cb.up[0].buffer);
    printf("work_heavy %p, work_medium %p, work_light %p, work_unit %p, work_core1 %p\n",
           (void *)work_heavy, (void *)work_medium, (void *)work_light, (void *)work_unit,
           (void *)work_core1);
}

/**
 * @brief Entry point for Core 1.
 */
void core1_entry() {

    mutex_enter_blocking(&printf_mutex); // Synchronize with Core 0 for printing
    printf("Core 1: Booting...\n");
    mutex_exit(&printf_mutex);

    uint32_t now, loop_cnt = 0, next_tick = TICK_DELAY + (TICK_DELAY / 2); // Start Core 1's ticks offset from Core 0

    while (1) {

        now = systick;

        if (now >= next_tick) {
            mutex_enter_blocking(&printf_mutex);
            printf("Core 1 tick %lu (loop = %lu)\n", now, loop_cnt);
            mutex_exit(&printf_mutex);
            loop_cnt = 0;
            next_tick = now + TICK_DELAY;
        }

        work_core1();
        ++loop_cnt;
    }
}

/**
 * @brief Main entry point for Core 0.
 */
int main() {

    // vreg_disable_voltage_limit(); // Disable voltage limit to allow higher voltages for overclocking

    // vreg_set_voltage(VREG_VOLTAGE_1_80); // Set voltage to 1.80V for stable overclocking

    // rom_flash_enter_cmd_xip(); // Enter XIP mode for flash access

    // set_sys_clock_khz(540000, true); // Set system clock to 540 MHz, true means to wait for the clock to stabilize

    int rc = pico_led_init(); // Initialize the LED GPIO

    hard_assert(rc == PICO_OK); // Ensure LED initialization was successful

    stdio_init_all(); // Initialize all standard I/O (UART, USB, etc.)
    rtt_stdio_init(); // printf() also goes to RTT

    // Explicitly override the baud rate for UART0 to 921600 for better performance with the SDK's printf implementation
    // uart_set_baudrate(uart0, 921600);
    uart_set_baudrate(uart0, 921600);

    // Give UART a moment to stabilize
    sleep_ms(50);

    mutex_enter_blocking(&printf_mutex); // Mutex is not strictly necessary here since Core 1 hasn't started yet, but it's good practice to be consistent
    printf("\n\n\nCore 0: Booting...\n");
    printf("Running on %s at %d MHz\n",
#ifdef __riscv
           "RISC-V",
#else
           "Arm Cortex-M33",
#endif
           frequency_count_khz(CLOCKS_FC0_SRC_VALUE_CLK_SYS) / 1000);
    mutex_exit(&printf_mutex);

    // Start the heartbeat (Cross-Platform)
    universal_tick_init();

    // Launch core1_entry function on Core 1
    multicore_launch_core1(core1_entry);

    // Retrieve and output hardware information
    sysinfo_t info;
    sysinfo_get(&info);
    sysinfo_print(&info);
    mutex_enter_blocking(&printf_mutex);
    print_debug_info();
    mutex_exit(&printf_mutex);

    uint32_t now, loop_cnt = 0, next_blink = LED_DELAY, next_tick = TICK_DELAY;

    while (true) {

        now = systick;

        if (now >= next_blink) {
            pico_toggle_led();
            next_blink = now + LED_DELAY;
        }

        if (now >= next_tick) {
            mutex_enter_blocking(&printf_mutex); // Ensure we've got exclusive access to printf
            printf("Core 0 tick %lu (loop = %lu, rtt dropped = %lu)\n", now, loop_cnt, rtt_dropped());
            mutex_exit(&printf_mutex);
            loop_cnt = 0;
            next_tick = now + TICK_DELAY;
        }

        // 6 : 3 : 1
        work_heavy();
        work_medium();
        work_light();

        int c = getchar_timeout_us(0);
        if (c >= 0) {
            mutex_enter_blocking(&printf_mutex);
            printf("Core 0 received '%c' (0x%02x)\n", c >= 0x20 && c < 0x7f ? c : '.', c);
            mutex_exit(&printf_mutex);
        }

        ++loop_cnt;
    }
}

// vim: ts=4 et nowrap