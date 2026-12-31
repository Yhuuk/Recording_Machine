#include "audio_test.h"
#include "audio_output.h"

/* 一帧含左、右两个 16 位样本。每半缓冲 128 帧，约 8 ms，恰好四个正弦周期。 */
#define HALF_FRAMES 128U
#define TONE_BLOCKS (3U * 16000U / HALF_FRAMES)
#define WARMUP_BLOCKS 5U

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
static volatile uint8_t level;
static volatile bool stop_requested;
static bool active;
static uint32_t blocks;
static uint32_t drain_blocks;
static int32_t previous_peak;

static bool OnHalfSent(uint16_t *free_half);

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
  if (active)
  {
    return false;
  }
  level = 2U;
  blocks = 0U;
  drain_blocks = 0U;
  previous_peak = 0;
  stop_requested = false;
  active = AudioOutput_Start(16000U, HALF_FRAMES, OnHalfSent);
  return active;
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

static bool OnHalfSent(uint16_t *free_half)
{
  ++blocks;
  if (blocks == 1U && !stop_requested)
  {
    AudioOutput_Amplifier(true);
  }
  if (stop_requested || blocks >= WARMUP_BLOCKS + TONE_BLOCKS)
  {
    /* 第一次写入淡出，接下来将两半都填成静音。再等一个静音块送完后关闭功放。 */
    FillHalf(free_half, 0);
    if (++drain_blocks >= 4U)
    {
      return true;
    }
  }
  else if (blocks > WARMUP_BLOCKS)
  {
    FillHalf(free_half, peaks[level]);
  }
  return false;
}

AudioTest_State AudioTest_Poll(void)
{
  if (!active)
  {
    return AUDIO_TEST_IDLE;
  }
  AudioOutputState state = AudioOutput_Poll();
  if (state == AUDIO_OUTPUT_RUNNING)
  {
    return AUDIO_TEST_RUNNING;
  }
  active = false;
  return state == AUDIO_OUTPUT_IDLE ? AUDIO_TEST_IDLE : AUDIO_TEST_ERROR;
}
