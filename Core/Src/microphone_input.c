#include "microphone_input.h"

#include "adc.h"
#include "tim.h"

#include <stddef.h>
#include <string.h>

#define DMA_BLOCK_SAMPLES 500U
#define CAPTURE_TIMEOUT_MS (MICROPHONE_INPUT_DURATION_SECONDS * 1000U + 100U)

_Static_assert(MICROPHONE_INPUT_SAMPLE_COUNT % DMA_BLOCK_SAMPLES == 0U,
               "The capture must end on a DMA block boundary");

_Alignas(uint32_t) static uint16_t dma_samples[2U * DMA_BLOCK_SAMPLES];
static uint16_t capture_samples[MICROPHONE_INPUT_SAMPLE_COUNT];
static volatile uint32_t captured_sample_count;
static volatile MicrophoneInput_State capture_state = MICROPHONE_INPUT_IDLE;
static volatile bool capture_failed;
static uint32_t capture_start_tick;

bool MicrophoneInput_Start(void)
{
  if (capture_state == MICROPHONE_INPUT_RECORDING || capture_state == MICROPHONE_INPUT_STOPPING)
  {
    return false;
  }

  captured_sample_count = 0U;
  capture_failed = false;
  __HAL_TIM_SET_COUNTER(&htim2, 0U);

  if (HAL_ADC_Start_DMA(&hadc1, (uint32_t *)dma_samples, 2U * DMA_BLOCK_SAMPLES) != HAL_OK)
  {
    (void)HAL_ADC_Stop_DMA(&hadc1);
    capture_state = MICROPHONE_INPUT_ERROR;
    return false;
  }

  capture_start_tick = HAL_GetTick();
  capture_state = MICROPHONE_INPUT_RECORDING;
  if (HAL_TIM_Base_Start(&htim2) != HAL_OK)
  {
    (void)HAL_TIM_Base_Stop(&htim2);
    (void)HAL_ADC_Stop_DMA(&hadc1);
    capture_state = MICROPHONE_INPUT_ERROR;
    return false;
  }

  return true;
}

MicrophoneInput_State MicrophoneInput_Poll(void)
{
  if (capture_state == MICROPHONE_INPUT_RECORDING &&
      HAL_GetTick() - capture_start_tick >= CAPTURE_TIMEOUT_MS)
  {
    (void)HAL_TIM_Base_Stop(&htim2);
    capture_state = MICROPHONE_INPUT_STOPPING;
  }

  if (capture_state == MICROPHONE_INPUT_STOPPING)
  {
    /* DMA shutdown can wait on the HAL tick, so finish it outside the IRQ. */
    HAL_StatusTypeDef status = HAL_ADC_Stop_DMA(&hadc1);
    capture_state = (status == HAL_OK && !capture_failed &&
                     captured_sample_count == MICROPHONE_INPUT_SAMPLE_COUNT)
                    ? MICROPHONE_INPUT_COMPLETE : MICROPHONE_INPUT_ERROR;
  }

  return capture_state;
}

const uint16_t *MicrophoneInput_GetSamples(void)
{
  return capture_state == MICROPHONE_INPUT_COMPLETE ? capture_samples : NULL;
}

static void CopyDmaBlock(const uint16_t *samples)
{
  if (capture_state != MICROPHONE_INPUT_RECORDING)
  {
    return;
  }

  uint32_t offset = captured_sample_count;
  uint32_t next_count = offset + DMA_BLOCK_SAMPLES;
  if (next_count == MICROPHONE_INPUT_SAMPLE_COUNT)
  {
    (void)HAL_TIM_Base_Stop(&htim2);
  }

  memcpy(&capture_samples[offset], samples, DMA_BLOCK_SAMPLES * sizeof(*samples));
  captured_sample_count = next_count;
  if (next_count == MICROPHONE_INPUT_SAMPLE_COUNT)
  {
    capture_state = MICROPHONE_INPUT_STOPPING;
  }
}

void HAL_ADC_ConvHalfCpltCallback(ADC_HandleTypeDef *hadc)
{
  if (hadc == &hadc1)
  {
    CopyDmaBlock(dma_samples);
  }
}

void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc)
{
  if (hadc == &hadc1)
  {
    CopyDmaBlock(&dma_samples[DMA_BLOCK_SAMPLES]);
  }
}

void HAL_ADC_ErrorCallback(ADC_HandleTypeDef *hadc)
{
  if (hadc == &hadc1 && (capture_state == MICROPHONE_INPUT_RECORDING ||
                         capture_state == MICROPHONE_INPUT_STOPPING))
  {
    (void)HAL_TIM_Base_Stop(&htim2);
    capture_failed = true;
    capture_state = MICROPHONE_INPUT_STOPPING;
  }
}
