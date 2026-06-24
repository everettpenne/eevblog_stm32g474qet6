/*
 * commands.c
 *
 *  Created on: May 22, 2026
 *      Author: everettpenne
 *
 * Command handler implementations.
 *
 * Response conventions
 * ─────────────────────
 *   OK\r\n              — accepted, no data
 *   OK <value>\r\n      — accepted, with return value
 *   ERR <n> <msg>\r\n   — rejected; error codes are stable across versions
 *
 * Error codes
 * ────────────
 *   1   Unknown command
 *   2   Pulse active or in lockout
 *   3   Ramp arrays not loaded
 *   4   Not in a runnable mode
 *   5   Missing or invalid argument
 *   6   Mode transition rejected
 *   7   Frequency out of range
 *   8   Duty cycle out of range
 *   9   Pulse length out of range
 *  10   Array receive timeout or hardware error
 *  11   Array size mismatch
 */

#include "commands.h"
#include "uart.h"
#include "adc_reader.h"
#include "hrtim_ramp.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

void cmd_idn(uart_instance_t *inst, char *args)
{
    (void)args;
    uart_send(inst, "OK HVPS G474QET6 v0.4, HRTIM_ramp TEST\r\n");
}

void cmd_rst(uart_instance_t *inst, char *args)
{
	/* Add reset logic */
    uart_send(inst, "OK No reset.\r\n");
}

/*
 * ADC READ <1|2|3>
 * Returns the voltage on the requested channel in millivolts.
 * Usage:  ADC READ 1   →  OK 1547
 */
void cmd_adc_read(uart_instance_t *inst, char *args)
{
    if (args == NULL) {
        uart_send(inst, "ERR 5 Missing channel argument\r\n");
        return;
    }

    int ch = atoi(args);  /* "1", "2", or "3" */
    if (ch < 1 || ch > 3) {
        uart_send(inst, "ERR 5 Channel must be 1, 2, or 3\r\n");
        return;
    }

    uint32_t mv = 0;
    /* Library uses 0-based index; user-facing command uses 1-based */
    ADC_Reader_Status s = ADC_Reader_ReadMillivolts((uint8_t)(ch - 1), &mv);

    char buf[32];
    if (s == ADC_READER_OK) {
        snprintf(buf, sizeof(buf), "OK %lu\r\n", mv);
    } else {
        snprintf(buf, sizeof(buf), "ERR 10 ADC error %d\r\n", (int)s);
    }
    uart_send(inst, buf);
}

/*
 * ADC READALL
 * Returns all three channel voltages in millivolts, space-separated.
 * Usage:  ADC READALL   →  OK 1547 892 3012
 */
void cmd_adc_readall(uart_instance_t *inst, char *args)
{
    (void)args;

    uint16_t raw[ADC_READER_NUM_CHANNELS] = {0};
    ADC_Reader_Status s = ADC_Reader_ReadAllRaw(raw);

    if (s != ADC_READER_OK) {
        char buf[32];
        snprintf(buf, sizeof(buf), "ERR 10 ADC error %d\r\n", (int)s);
        uart_send(inst, buf);
        return;
    }

    /* Convert all three to mV */
    uint32_t mv0 = ((uint32_t)raw[0] * ADC_VREF_MV) / ADC_FULL_SCALE;
    uint32_t mv1 = ((uint32_t)raw[1] * ADC_VREF_MV) / ADC_FULL_SCALE;
    uint32_t mv2 = ((uint32_t)raw[2] * ADC_VREF_MV) / ADC_FULL_SCALE;

    char buf[48];
    snprintf(buf, sizeof(buf), "OK %lu %lu %lu\r\n", mv0, mv1, mv2);
    uart_send(inst, buf);
}

void cmd_adc(uart_instance_t *inst, char *args)
{
    if (args == NULL) {
        uart_send(inst, "ERR 5 Missing subcommand\r\n");
        return;
    }

    /* Split args into subcommand + remainder */
    char *sub  = strtok(args, " \r\n");
    char *rest = strtok(NULL, "\r\n");

    if (sub == NULL) {
        uart_send(inst, "ERR 5 Missing subcommand\r\n");
        return;
    }

    if (strcmp(sub, "READ") == 0) {
        cmd_adc_read(inst, rest);
    } else if (strcmp(sub, "READALL") == 0) {
        cmd_adc_readall(inst, NULL);
    } else {
        uart_send(inst, "ERR 1 Unknown ADC subcommand\r\n");
    }
}

void cmd_helloworld(uart_instance_t *inst, char *args)
{
    (void)args;
    uart_send(inst, "Hello, world!\r\n");
}

/*
 * HRTIM TEST <freq_hz> <duty_pct>
 * Stage-1 bring-up: emits a CONSTANT 3-phase output (no ramp, no IRQ).
 * Fills the ramp arrays with a single operating point and starts the timers.
 *
 *   Period = 832_000_000 / freq_hz          (832 MHz effective tick rate)
 *   CMP1   = Period * duty_pct / 100
 *
 * Usage:  HRTIM TEST 20000 50   ->  OK PER 41600 CMP1 20800
 *
 * SAFETY: scope only. No gate-driver supply, no DC bus.
 */
void cmd_hrtim_test(uart_instance_t *inst, char *args)
{
    if (args == NULL) {
        uart_send(inst, "ERR 5 Usage: HRTIM TEST <freq_hz> <duty_pct>\r\n");
        return;
    }

    char *a_freq = strtok(args, " \r\n");
    char *a_duty = strtok(NULL, " \r\n");
    if (a_freq == NULL || a_duty == NULL) {
        uart_send(inst, "ERR 5 Usage: HRTIM TEST <freq_hz> <duty_pct>\r\n");
        return;
    }

    long freq = atol(a_freq);
    long duty = atol(a_duty);

    /* Match the L4 safety envelope */
    if (freq < 15000 || freq > 110000) {
        uart_send(inst, "ERR 7 Frequency out of range (15000-110000)\r\n");
        return;
    }
    if (duty < 5 || duty > 95) {
        uart_send(inst, "ERR 8 Duty out of range (5-95)\r\n");
        return;
    }

    uint32_t per  = 832000000UL / (uint32_t)freq;
    uint32_t cmp1 = (per * (uint32_t)duty) / 100U;

    if (per > 0xFFFFU) {            /* must fit the 16-bit PER register */
        uart_send(inst, "ERR 7 Period exceeds 16-bit range\r\n");
        return;
    }

    /* Fill both arrays with the single operating point so the "ramp"
     * holds constant. A short length is enough for a constant output. */
    for (int i = 0; i < MAX_RAMP_ARRAY_SIZE; i++) {
        HRTIM_FreqRampArray[i] = (uint16_t)per;
        HRTIM_DutyRampArray[i] = (uint16_t)cmp1;
    }

    HRTIM_Ramp_Load(MAX_RAMP_ARRAY_SIZE);
    HRTIM_Ramp_Start();

    char buf[48];
    snprintf(buf, sizeof(buf), "OK PER %lu CMP1 %lu\r\n",
             (unsigned long)per, (unsigned long)cmp1);
    uart_send(inst, buf);
}

/*
 * HRTIM STOP — stop all three timers, disable outputs.
 */
void cmd_hrtim_stop(uart_instance_t *inst, char *args)
{
    (void)args;
    HRTIM_Ramp_Stop();
    uart_send(inst, "OK stopped\r\n");
}

void cmd_hrtim(uart_instance_t *inst, char *args)
{
    if (args == NULL) { uart_send(inst, "ERR 5 Missing subcommand\r\n"); return; }

    char *sub  = strtok(args, " \r\n");
    char *rest = strtok(NULL, "\r\n");
    if (sub == NULL) { uart_send(inst, "ERR 5 Missing subcommand\r\n"); return; }

    if      (strcmp(sub, "TEST") == 0) cmd_hrtim_test(inst, rest);
    else if (strcmp(sub, "SWEEP") == 0) cmd_hrtim_sweep(inst, rest);
    else if (strcmp(sub, "STOP") == 0) cmd_hrtim_stop(inst, NULL);
    else uart_send(inst, "ERR 1 Unknown HRTIM subcommand\r\n");
}

/*
 * HRTIM SWEEP <f_start> <f_end> <duty_pct> <steps> <dwell>
 * Builds a linear frequency ramp and runs it once through the ramp ISR.
 *
 *   steps  = number of distinct frequency points (>=2)
 *   dwell  = HRTIM periods to hold each frequency (>=1) — stretches the sweep
 *            so it's observable on a scope. Total array entries = steps*dwell,
 *            which must be <= MAX_RAMP_ARRAY_SIZE.
 *
 * Usage:  HRTIM SWEEP 20000 110000 50 100 5
 *
 * SAFETY: scope only. No gate-driver supply, no DC bus.
 */
void cmd_hrtim_sweep(uart_instance_t *inst, char *args)
{
    if (args == NULL) {
        uart_send(inst, "ERR 5 Usage: HRTIM SWEEP <f_start> <f_end> <duty> <steps> <dwell>\r\n");
        return;
    }

    char *a_fs    = strtok(args, " \r\n");
    char *a_fe    = strtok(NULL, " \r\n");
    char *a_duty  = strtok(NULL, " \r\n");
    char *a_steps = strtok(NULL, " \r\n");
    char *a_dwell = strtok(NULL, " \r\n");
    if (!a_fs || !a_fe || !a_duty || !a_steps || !a_dwell) {
        uart_send(inst, "ERR 5 Usage: HRTIM SWEEP <f_start> <f_end> <duty> <steps> <dwell>\r\n");
        return;
    }

    long f_start = atol(a_fs);
    long f_end   = atol(a_fe);
    long duty    = atol(a_duty);
    long steps   = atol(a_steps);
    long dwell   = atol(a_dwell);

    if (f_start < 15000 || f_start > 110000 ||
        f_end   < 15000 || f_end   > 110000) {
        uart_send(inst, "ERR 7 Frequency out of range (15000-110000)\r\n");
        return;
    }
    if (duty < 5 || duty > 95) {
        uart_send(inst, "ERR 8 Duty out of range (5-95)\r\n");
        return;
    }
    if (steps < 2 || dwell < 1) {
        uart_send(inst, "ERR 5 steps>=2, dwell>=1\r\n");
        return;
    }
    if (steps * dwell > MAX_RAMP_ARRAY_SIZE) {
        uart_send(inst, "ERR 11 steps*dwell exceeds array size\r\n");
        return;
    }

    int idx = 0;
    for (long s = 0; s < steps; s++) {
        /* Linear interpolation of frequency across the step count */
        long f = f_start + ((f_end - f_start) * s) / (steps - 1);
        uint32_t per  = 832000000UL / (uint32_t)f;
        uint32_t cmp1 = (per * (uint32_t)duty) / 100U;

        if (per > 0xFFFFU) {
            uart_send(inst, "ERR 7 Period exceeds 16-bit range\r\n");
            return;
        }

        for (long d = 0; d < dwell; d++) {
            HRTIM_FreqRampArray[idx] = (uint16_t)per;
            HRTIM_DutyRampArray[idx] = (uint16_t)cmp1;
            idx++;
        }
    }

    HRTIM_Ramp_Load(idx);
    HRTIM_Ramp_Start();

    char buf[64];
    snprintf(buf, sizeof(buf), "OK SWEEP %ld->%ld Hz, %d entries\r\n",
             f_start, f_end, idx);
    uart_send(inst, buf);
}

