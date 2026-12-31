#include "audio_test.h"
#include "i2s.h"

#include <string.h>

/* 一帧含左、右两个 16 位样本。每半缓冲 128 帧，约 8 ms，恰好四个正弦周期。 */
#define HALF_FRAMES 128U
#define HALF_WORDS (HALF_FRAMES * 2U)
#define TONE_BLOCKS (3U * 16000U / HALF_FRAMES)
#define WARMUP_BLOCKS 5U
#define DMA_TIMEOUT_MS 100U

/* 16 kHz 下每周期 32 帧，约 500 Hz。表中存放一个周期，实际输出先做衰减。 */
static const int16_t sine[] = {
       0,  6393, 12539, 18204, 23170, 27245, 30273, 32137,
   32767, 32137, 30273, 27245, 23170, 18204, 12539,  6393,
       0, -6393,-12539,-18204,-23170,-27245,-30273,-32137,
  -32767,-32137,-30273,-27245,-23170,-18204,-12539, -6393
};
#define PERIOD_FRAMES (sizeof(sine) / sizeof(sine[0]))
_Static_assert(HALF_FRAMES % PERIOD_FRAMES == 0U, "A DMA half must contain complete cycles");

/* 数字峰值相对满幅 32767。默认 64（约 -54 dBFS），最大 256（约 -42 dBFS）。 */
static const uint16_t peaks[AUDIO_TEST_MAX_LEVEL + 1U] = {0U, 32U, 64U, 128U, 256U};
_Alignas(uint32_t) static uint16_t pcm[2U * HALF_WORDS];
static volatile uint8_t level;
static volatile bool stop_requested;
static volatile bool finished;
static volatile bool failed;
static volatile bool active;
static volatile uint32_t last_dma_tick;
static uint32_t blocks;
static uint32_t drain_blocks;
static int32_t previous_peak;

static void Amplifier(bool enable)
{
  /* PA8 低电平关闭 MAX98357A。两路发送相同数据，选择任意声道都能听到测试音。 */
  HAL_GPIO_WritePin(SD_Mode_GPIO_Port, SD_Mode_Pin, enable ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

void AudioTest_SetLevel(uint8_t value)
{
  level = value > AUDIO_TEST_MAX_LEVEL ? AUDIO_TEST_MAX_LEVEL : value;
}

uint8_t AudioTest_GetLevel(void)
{
  return level;
}

bool AudioTest_Start(void)
{
  if (active || hi2s2.State != HAL_I2S_STATE_READY)
  {
    return false;
  }
  Amplifier(false);
  if (hi2s2.hdmatx == NULL || hi2s2.hdmatx->Init.Mode != DMA_CIRCULAR ||
      hi2s2.Init.DataFormat != I2S_DATAFORMAT_16B || hi2s2.Init.AudioFreq != I2S_AUDIOFREQ_16K)
  {
    return false;
  }

  memset(pcm, 0, sizeof(pcm));
  level = 2U;
  blocks = 0U;
  drain_blocks = 0U;
  previous_peak = 0;
  stop_requested = false;
  finished = false;
  failed = false;
  last_dma_tick = HAL_GetTick();
  active = true;
  /* 16 位模式下 Size 是半字数，不能传字节数。先送静音，收到 DMA 回调后才开功放。 */
  if (HAL_I2S_Transmit_DMA(&hi2s2, pcm, 2U * HALF_WORDS) != HAL_OK)
  {
    active = false;
    Amplifier(false);
    return false;
  }
  return true;
}

void AudioTest_RequestStop(void)
{
  stop_requested = true;
}

static void FillHalf(uint16_t *dst, int32_t target)
{
  /* 每次调整在 128 帧内平滑过渡，起音和结束也走同一条斜坡，减少突变产生的咔哒声。 */
  int32_t gain = previous_peak * (int32_t)HALF_FRAMES;
  const int32_t step = target - previous_peak;
  for (uint32_t i = 0U; i < HALF_FRAMES; ++i)
  {
    gain += step;
    const int32_t sample = (sine[i % PERIOD_FRAMES] * gain) / (32768 * (int32_t)HALF_FRAMES);
    dst[2U * i] = (uint16_t)sample;
    dst[2U * i + 1U] = (uint16_t)sample;
  }
  previous_peak = target;
}

static void OnHalfSent(I2S_HandleTypeDef *hi2s, uint16_t *free_half)
{
  if (hi2s != &hi2s2 || !active || finished || failed)
  {
    return;
  }
  last_dma_tick = HAL_GetTick();
  ++blocks;
  if (blocks == 1U && !stop_requested)
  {
    Amplifier(true);
  }
  if (stop_requested || blocks >= WARMUP_BLOCKS + TONE_BLOCKS)
  {
    /* 第一次写入淡出，接下来将两半都填成静音。再等一个静音块送完后关闭功放。 */
    FillHalf(free_half, 0);
    if (++drain_blocks >= 4U)
    {
      Amplifier(false);
      finished = true;
    }
  }
  else if (blocks > WARMUP_BLOCKS)
  {
    FillHalf(free_half, peaks[level]);
  }
}

void HAL_I2S_TxHalfCpltCallback(I2S_HandleTypeDef *hi2s)
{
  OnHalfSent(hi2s, pcm);
}

void HAL_I2S_TxCpltCallback(I2S_HandleTypeDef *hi2s)
{
  OnHalfSent(hi2s, &pcm[HALF_WORDS]);
}

void HAL_I2S_ErrorCallback(I2S_HandleTypeDef *hi2s)
{
  if (hi2s == &hi2s2 && active)
  {
    failed = true;
    Amplifier(false);
  }
}

AudioTest_State AudioTest_Poll(void)
{
  if (!active)
  {
    return AUDIO_TEST_IDLE;
  }
  /* 先取上次回调时间，防止中断更新时基后用较早的 now 相减造成误超时。 */
  const uint32_t last = last_dma_tick;
  if (!finished && !failed && HAL_GetTick() - last < DMA_TIMEOUT_MS)
  {
    return AUDIO_TEST_RUNNING;
  }

  /* HAL 停止 DMA 可能等待标志位，放在主循环执行。超时和出错都先关闭功放。 */
  active = false;
  Amplifier(false);
  const HAL_StatusTypeDef result = HAL_I2S_DMAStop(&hi2s2);
  return finished && !failed && result == HAL_OK ? AUDIO_TEST_IDLE : AUDIO_TEST_ERROR;
}
