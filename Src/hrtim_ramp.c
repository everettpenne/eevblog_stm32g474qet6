/*
 * hrtim_ramp.c — STM32G474 HRTIM 3-phase complementary ramp library (Option A)
 *
 * See hrtim_ramp.h for architecture. Register access is done directly through
 * the HRTIM1 instance for the hot path; HAL is used only for output enable.
 *
 * Phase reset wiring (configured in HRTIM_Ramp_Init):
 *   TB.RSTR <- TIMA CMP2   (PER/3,  120 deg)
 *   TC.RSTR <- TIMA CMP4   (2*PER/3, 240 deg)
 *
 * CMP1 is reserved for duty on every timer. CMP2/CMP4 on TIMA are the routable
 * inter-timer reset sources, so they carry the phase offsets. TB/TC track PER
 * automatically because their reset point is regenerated from PER each step.
 */

#include "hrtim_ramp.h"

extern HRTIM_HandleTypeDef hhrtim1;

uint16_t HRTIM_FreqRampArray[MAX_RAMP_ARRAY_SIZE];
uint16_t HRTIM_DutyRampArray[MAX_RAMP_ARRAY_SIZE];
uint16_t HRTIM_DutyRampArray_CH1[MAX_RAMP_ARRAY_SIZE];
uint16_t HRTIM_DutyRampArray_CH2[MAX_RAMP_ARRAY_SIZE];
uint16_t HRTIM_DutyRampArray_CH3[MAX_RAMP_ARRAY_SIZE];

volatile int HRTIM_RampPointer = 0;
int          HRTIM_NumRampVals = 0;

/* Convenience handles to the three slave-timer register blocks */
#define TA  (HRTIM1->sTimerxRegs[HRTIM_TIMERINDEX_TIMER_A])
#define TB  (HRTIM1->sTimerxRegs[HRTIM_TIMERINDEX_TIMER_B])
#define TC  (HRTIM1->sTimerxRegs[HRTIM_TIMERINDEX_TIMER_C])

#define HRTIM_RAMP_OUTPUTS \
    (HRTIM_OUTPUT_TA1 | HRTIM_OUTPUT_TA2 | \
     HRTIM_OUTPUT_TB1 | HRTIM_OUTPUT_TB2 | \
     HRTIM_OUTPUT_TC1 | HRTIM_OUTPUT_TC2)

/*
 * Recompute the 120/240 deg phase-reset compares on TIMA for a given period.
 * CMP2 = PER/3, CMP4 = 2*PER/3, with a floor to avoid spurious triggers.
 */
static inline void HRTIM_UpdatePhaseOffsets(uint32_t per)
{
    uint32_t cmp2 = per / 3U;
    uint32_t cmp4 = (per * 2U) / 3U;

    if (cmp2 < HRTIM_PHASE_MIN_SEP)            cmp2 = HRTIM_PHASE_MIN_SEP;
    if (cmp4 < cmp2 + HRTIM_PHASE_MIN_SEP)     cmp4 = cmp2 + HRTIM_PHASE_MIN_SEP;

    TA.CMP2xR = cmp2;
    TA.CMP4xR = cmp4;
}

/*
 * Configure the set/reset crossbar for Output 1 of one timer:
 *   SET   on Timer Period  (output goes high at start of period)
 *   RESET on Compare 1     (output goes low at the duty point)
 * Output 2 is the dead-time complement, derived automatically by the
 * dead-time unit configured in CubeMX — it is not configured here.
 *
 * Done in code (rather than the .ioc set/reset integer fields) so the
 * crossbar uses named, version-stable HAL constants.
 */
static void HRTIM_ConfigOutput1(uint32_t timerIdx, uint32_t output)
{
    HRTIM_OutputCfgTypeDef outCfg = {0};

    outCfg.Polarity   = HRTIM_OUTPUTPOLARITY_HIGH;
    outCfg.SetSource   = HRTIM_OUTPUTSET_TIMPER;    /* set at period   */
    outCfg.ResetSource = HRTIM_OUTPUTRESET_TIMCMP1; /* reset at CMP1   */
    outCfg.IdleMode    = HRTIM_OUTPUTIDLEMODE_NONE;
    outCfg.IdleLevel   = HRTIM_OUTPUTIDLELEVEL_INACTIVE;
    outCfg.FaultLevel  = HRTIM_OUTPUTFAULTLEVEL_NONE;
    outCfg.ChopperModeEnable = HRTIM_OUTPUTCHOPPERMODE_DISABLED;
    outCfg.BurstModeEntryDelayed = HRTIM_OUTPUTBURSTMODEENTRY_REGULAR;

    HAL_HRTIM_WaveformOutputConfig(&hhrtim1, timerIdx, output, &outCfg);
}

/*
 * Program output crossbars and inter-timer reset triggers.
 * Call once after MX_HRTIM1_Init(). Idempotent — safe to call again.
 */
void HRTIM_Ramp_Init(void)
{
    /* Output 1 of each timer: SET on period, RESET on CMP1.
     * (Output 2 / the complement is handled by the dead-time unit.) */
    HRTIM_ConfigOutput1(HRTIM_TIMERINDEX_TIMER_A, HRTIM_OUTPUT_TA1);
    HRTIM_ConfigOutput1(HRTIM_TIMERINDEX_TIMER_B, HRTIM_OUTPUT_TB1);
    HRTIM_ConfigOutput1(HRTIM_TIMERINDEX_TIMER_C, HRTIM_OUTPUT_TC1);

    /* Timer B resets on Timer A CMP2 (120 deg) */
    TB.RSTxR = HRTIM_TIMRESETTRIGGER_OTHER1_CMP2;
    /* Timer C resets on Timer A CMP4 (240 deg) */
    TC.RSTxR = HRTIM_TIMRESETTRIGGER_OTHER1_CMP4;

    /* Preload enable on all three so mid-period PER/CMP writes take effect
     * cleanly at the next update rather than glitching immediately. */
    TA.TIMxCR |= HRTIM_TIMCR_PREEN | HRTIM_TIMCR_TREPU;
    TB.TIMxCR |= HRTIM_TIMCR_PREEN | HRTIM_TIMCR_TREPU;
    TC.TIMxCR |= HRTIM_TIMCR_PREEN | HRTIM_TIMCR_TREPU;
}

/*
 * Load step 0 into all three timers and arm the ramp.
 * numVals = number of valid entries in the arrays.
 */
void HRTIM_Ramp_Load(int numVals)
{
    uint32_t per  = HRTIM_FreqRampArray[0];
    uint32_t cmp1 = HRTIM_DutyRampArray[0];

    HRTIM_NumRampVals = numVals;
    HRTIM_RampPointer = 0;

    TA.PERxR = per;  TA.CMP1xR = cmp1;
    TB.PERxR = per;  TB.CMP1xR = cmp1;
    TC.PERxR = per;  TC.CMP1xR = cmp1;

    HRTIM_UpdatePhaseOffsets(per);

    /* Seed counters at their phase offset so the very first period is already
     * phase-correct; subsequent periods are kept aligned by the cross-resets. */
    TA.CNTxR = 0;
    TB.CNTxR = per / 3U;
    TC.CNTxR = (per * 2U) / 3U;
}

/*
 * Enable outputs and start all three timers with zero startup skew.
 */
void HRTIM_Ramp_Start(void)
{
    /* Software-update all three so preloaded values transfer to active regs */
    HRTIM1->sCommonRegs.CR2 = HRTIM_CR2_TASWU | HRTIM_CR2_TBSWU | HRTIM_CR2_TCSWU;

    /* Repetition-event interrupt on TIMA -> per-period ramp ISR (REP=0) */
    TA.TIMxDIER |= HRTIM_TIMDIER_REPIE;

    HAL_HRTIM_WaveformOutputStart(&hhrtim1, HRTIM_RAMP_OUTPUTS);

    /* Single MCR write -> simultaneous, skew-free enable of TA/TB/TC */
    HRTIM1->sMasterRegs.MCR |=
        (HRTIM_MCR_TACEN | HRTIM_MCR_TBCEN | HRTIM_MCR_TCCEN);
}

/*
 * Stop everything and reset the ramp pointer for the next shot.
 */
void HRTIM_Ramp_Stop(void)
{
    HAL_HRTIM_WaveformOutputStop(&hhrtim1, HRTIM_RAMP_OUTPUTS);

    HRTIM1->sMasterRegs.MCR &=
        ~(HRTIM_MCR_TACEN | HRTIM_MCR_TBCEN | HRTIM_MCR_TCCEN);

    TA.TIMxDIER &= ~HRTIM_TIMDIER_REPIE;
    TA.TIMxICR   = HRTIM_TIMICR_REPC;   /* clear pending repetition flag */

    HRTIM_RampPointer = 0;
}

/*
 * Per-period update. Call from the TIMA repetition IRQ handler.
 * Advances PER + CMP1 on all phases and keeps the phase offsets tracking PER.
 */
void HRTIM_Ramp_IRQHandler(void)
{
    /* Acknowledge the repetition event */
    TA.TIMxICR = HRTIM_TIMICR_REPC;

    if (HRTIM_RampPointer >= HRTIM_NumRampVals) {
        HRTIM_Ramp_Stop();
        return;
    }

    uint32_t per  = HRTIM_FreqRampArray[HRTIM_RampPointer];
    uint32_t cmp1 = HRTIM_DutyRampArray[HRTIM_RampPointer];

    TA.PERxR = per;  TA.CMP1xR = cmp1;
    TB.PERxR = per;  TB.CMP1xR = cmp1;
    TC.PERxR = per;  TC.CMP1xR = cmp1;

    HRTIM_UpdatePhaseOffsets(per);

    HRTIM_RampPointer++;
}
