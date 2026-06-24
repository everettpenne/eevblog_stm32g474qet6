/*
 * hrtim_ramp.h — STM32G474 HRTIM 3-phase complementary ramp library (Option A)
 *
 * Architecture:
 *   Timer A (TA) = Phase 1 : TA1 high-side / TA2 low-side complementary pair
 *   Timer B (TB) = Phase 2 : reset by TA CMP2  (120 deg lag, PER * 1/3)
 *   Timer C (TC) = Phase 3 : reset by TA CMP4  (240 deg lag, PER * 2/3)
 *
 * Phase offsets are maintained by inter-timer cross-reset triggers, so they
 * self-correct as PER changes during a ramp. A single FreqRampArray[] (PER)
 * and DutyRampArray[] (CMP1) drive all three phases.
 *
 * Per-step updates are applied from the repetition-event ISR (REP=0 -> every
 * period). The library owns only the ramp register writes; HRTIM peripheral
 * init (clocks, output config, dead-time) is assumed done in MX_HRTIM1_Init().
 */

#ifndef HRTIM_RAMP_H
#define HRTIM_RAMP_H

#include "main.h"
#include <stdint.h>

#ifndef MAX_RAMP_ARRAY_SIZE
#define MAX_RAMP_ARRAY_SIZE  4000
#endif

/* Minimum tick separation enforced on phase-reset compares */
#define HRTIM_PHASE_MIN_SEP  3U

/* Shared ramp arrays (one pair for all three phases) */
extern uint16_t HRTIM_FreqRampArray[MAX_RAMP_ARRAY_SIZE];  /* PER  per step */
extern uint16_t HRTIM_DutyRampArray[MAX_RAMP_ARRAY_SIZE];  /* CMP1 per step */
extern uint16_t HRTIM_DutyRampArray_CH1[MAX_RAMP_ARRAY_SIZE];
extern uint16_t HRTIM_DutyRampArray_CH2[MAX_RAMP_ARRAY_SIZE];
extern uint16_t HRTIM_DutyRampArray_CH3[MAX_RAMP_ARRAY_SIZE];

extern volatile int HRTIM_RampPointer;   /* current ramp index */
extern int          HRTIM_NumRampVals;   /* number of valid steps */

/* Lifecycle */
void HRTIM_Ramp_Init(void);          /* program cross-reset triggers (once) */
void HRTIM_Ramp_Load(int numVals);   /* load step 0 + set numRampVals */
void HRTIM_Ramp_Start(void);         /* enable outputs + all 3 counters */
void HRTIM_Ramp_Stop(void);          /* disable outputs + counters, reset ptr */

/* ISR hook — call from HRTIM TIMA repetition IRQ handler */
void HRTIM_Ramp_IRQHandler(void);

#endif /* HRTIM_RAMP_H */
