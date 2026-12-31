#include "audio_output.h"
#include "i2s.h"

#include <stdatomic.h>
#include <string.h>

/* 试音和播放独占同一条 DMA 通道。缓冲常驻，不引用可能被下次解码覆盖的 PCM。 */
_Alignas(uint32_t) static uint16_t tx[2U * AUDIO_OUTPUT_MAX_HALF_FRAMES * 2U];
static uint16_t half_words;
static _Atomic(AudioFillHalf) refill;
static atomic_bool finished;
static atomic_bool failed;
static atomic_uint last_tick;

void AudioOutput_Amplifier(bool enabled)
{
  HAL_GPIO_WritePin(SD_Mode_GPIO_Port, SD_Mode_Pin, enabled ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

bool AudioOutput_Start(uint32_t rate, uint16_t half_frames, AudioFillHalf fill)
{
  if (refill != NULL || hi2s2.State != HAL_I2S_STATE_READY || fill == NULL ||
      half_frames == 0U || half_frames > AUDIO_OUTPUT_MAX_HALF_FRAMES)
  {
    return false;
  }
  AudioOutput_Amplifier(false);
  if (hi2s2.hdmatx == NULL || hi2s2.hdmatx->Init.Mode != DMA_CIRCULAR ||
      hi2s2.Init.DataFormat != I2S_DATAFORMAT_16B || rate < 8000U || rate > 48000U)
  {
    return false;
  }

  /* 只在停止状态更新 I2S 分频。52.2 MHz / (32 × 37) 约为 44088 Hz，
   * 换成 34 分频约为 47978 Hz。HAL 在 READY 状态不会重复初始化引脚和 DMA。 */
  hi2s2.Init.AudioFreq = rate;
  if (HAL_I2S_Init(&hi2s2) != HAL_OK)
  {
    return false;
  }
  half_words = half_frames * 2U;
  memset(tx, 0, sizeof(tx));
  finished = false;
  failed = false;
  last_tick = HAL_GetTick();
  refill = fill;
  /* 16 位模式的 Size 单位是半字。先发送两个静音半区，时钟稳定后再开 PA8。 */
  if (HAL_I2S_Transmit_DMA(&hi2s2, tx, 2U * half_words) != HAL_OK)
  {
    refill = NULL;
    AudioOutput_Amplifier(false);
    return false;
  }
  return true;
}

static void OnSent(I2S_HandleTypeDef *hi2s, unsigned half)
{
  AudioFillHalf fill = refill;
  if (hi2s != &hi2s2 || fill == NULL || finished || failed)
  {
    return;
  }
  last_tick = HAL_GetTick();
  if (fill(&tx[half * half_words]))
  {
    AudioOutput_Amplifier(false);
    finished = true;
  }
}

void HAL_I2S_TxHalfCpltCallback(I2S_HandleTypeDef *hi2s)
{
  OnSent(hi2s, 0U);
}

void HAL_I2S_TxCpltCallback(I2S_HandleTypeDef *hi2s)
{
  OnSent(hi2s, 1U);
}

void HAL_I2S_ErrorCallback(I2S_HandleTypeDef *hi2s)
{
  if (hi2s == &hi2s2 && refill != NULL)
  {
    failed = true;
    AudioOutput_Amplifier(false);
  }
}

AudioOutputState AudioOutput_Poll(void)
{
  if (refill == NULL)
  {
    return AUDIO_OUTPUT_IDLE;
  }
  const uint32_t last = last_tick;
  if (!finished && !failed && HAL_GetTick() - last < 100U)
  {
    return AUDIO_OUTPUT_RUNNING;
  }
  /* 先切断回调对播放队列的访问。HAL 停 DMA 可能等待时基，只在主循环执行。 */
  refill = NULL;
  AudioOutput_Amplifier(false);
  HAL_StatusTypeDef result = HAL_I2S_DMAStop(&hi2s2);
  return finished && !failed && result == HAL_OK ? AUDIO_OUTPUT_IDLE : AUDIO_OUTPUT_ERROR;
}
