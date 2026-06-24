/*
 * @file    adc_reader.h
 * @brief   Simple blocking ADC library for STM32G474
 *
 *  Created on: Jun 11, 2026
 *      Author: everettpenne
 *
 *
 * Measures three voltage inputs:
 *   AnalogIn_01  PA0  → ADC1 channel 1
 *   AnalogIn_02  PA1  → ADC1 channel 2
 *   AnalogIn_03  PC0  → ADC1 channel 6
 *
 * Reference voltage : VDDA = 3.3 V
 * Resolution        : 12-bit (0 – 4095 counts)
 * Conversion mode   : software-triggered, blocking (polling)
 *
 * CubeMX prerequisites — see adc_reader.c header block for step-by-step.
 */

#ifndef ADC_READER_H
#define ADC_READER_H

#include "stm32g4xx_hal.h"
#include <stdint.h>

/* ------------------------------------------------------------------ */
/*  Public constants                                                    */
/* ------------------------------------------------------------------ */

/** Number of channels managed by this library. */
#define ADC_READER_NUM_CHANNELS   3U

/**
 * Channel index aliases.
 * Use these names instead of raw numbers so the call-site is readable.
 */
#define ADC_CH_ANALOG_IN_01   0U   /**< PA0, ADC1 IN1 */
#define ADC_CH_ANALOG_IN_02   1U   /**< PA1, ADC1 IN2 */
#define ADC_CH_ANALOG_IN_03   2U   /**< PC0, ADC1 IN6 */

/** Full-scale voltage in millivolts (VDDA = 3.3 V). */
#define ADC_VREF_MV           3300U

/** 12-bit ADC full-scale count. */
#define ADC_FULL_SCALE        4095U

/* ------------------------------------------------------------------ */
/*  Return type                                                         */
/* ------------------------------------------------------------------ */

typedef enum {
    ADC_READER_OK    = 0,
    ADC_READER_ERROR = 1,
    ADC_READER_TIMEOUT
} ADC_Reader_Status;

/* ------------------------------------------------------------------ */
/*  Public API                                                          */
/* ------------------------------------------------------------------ */

/**
 * @brief  Initialise the library.
 *
 *         Call once after MX_ADC1_Init() has run (i.e. from main(),
 *         after all HAL_Init / CubeMX generated init calls).
 *
 *         Runs the ADC self-calibration routine and verifies that the
 *         peripheral is ready. You must call this before any read.
 *
 * @param  hadc  Pointer to the HAL ADC handle — pass &hadc1.
 * @return ADC_READER_OK on success, ADC_READER_ERROR otherwise.
 */
ADC_Reader_Status ADC_Reader_Init(ADC_HandleTypeDef *hadc);

/**
 * @brief  Read a single channel and return the raw 12-bit count.
 *
 *         The function selects the requested channel, triggers a single
 *         conversion, waits for it to complete (blocking), then returns
 *         the raw result. Typical conversion time at the default sample
 *         time (47.5 ADC clock cycles) is well under 1 µs at 42.5 MHz
 *         ADC clock, so blocking is fine for polling use.
 *
 * @param  channel_index  One of ADC_CH_ANALOG_IN_01/02/03.
 * @param  raw_out        Pointer to a uint16_t that receives the result.
 * @return ADC_READER_OK, ADC_READER_ERROR, or ADC_READER_TIMEOUT.
 */
ADC_Reader_Status ADC_Reader_ReadRaw(uint8_t channel_index,
                                     uint16_t *raw_out);

/**
 * @brief  Read a channel and convert the result to millivolts.
 *
 *         Conversion formula (linear, no divider):
 *           V_mV = (raw × VREF_MV) / ADC_FULL_SCALE
 *
 *         If your signal has an external voltage divider, multiply
 *         V_mV by the inverse divider ratio in your application layer
 *         rather than here — keeps the library generic.
 *
 * @param  channel_index  One of ADC_CH_ANALOG_IN_01/02/03.
 * @param  voltage_mv     Pointer to a uint32_t that receives mV result.
 * @return ADC_READER_OK, ADC_READER_ERROR, or ADC_READER_TIMEOUT.
 */
ADC_Reader_Status ADC_Reader_ReadMillivolts(uint8_t channel_index,
                                            uint32_t *voltage_mv);

/**
 * @brief  Read all three channels in sequence.
 *
 *         Fills raw_out[0..2] with the raw counts for
 *         AnalogIn_01, AnalogIn_02, AnalogIn_03 in that order.
 *         Stops and returns on the first error.
 *
 * @param  raw_out  Array of at least ADC_READER_NUM_CHANNELS uint16_t.
 * @return ADC_READER_OK if all three succeed, error code otherwise.
 */
ADC_Reader_Status ADC_Reader_ReadAllRaw(uint16_t raw_out[ADC_READER_NUM_CHANNELS]);

#endif /* ADC_READER_H */
