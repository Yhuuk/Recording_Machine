#include "audio_player.h"
#include "audio_output.h"
#include "audio_workspace.h"
#include "mp3_decoder.h"

#include <stdatomic.h>
#include <string.h>

/* 每个 MP3 帧有 576 或 1152 个单声道样本，都能整分为 192 样本的 DMA 半区。 */
#define HALF_FRAMES 192U
#define HALF_BYTES (HALF_FRAMES * 2U * sizeof(uint16_t))

/* Q15 数字增益。每首从 3 档开始，约 -48 dB，最高档约 -18 dB。 */
static const int32_t gains[AUDIO_PLAYER_MAX_LEVEL + 1U] =
  {0, 32, 64, 128, 256, 512, 768, 1024, 1536, 2560, 4096};

/* 只有主循环发布写位置，只有 DMA 中断发布读位置。留一个空槽区分队满和队空。 */
static AudioBlock *queue;
static atomic_uint read_pos, write_pos;
static atomic_bool ended, stopping, paused;
static atomic_uint level, seconds, underruns;
static uint32_t rate, block_samples;
static bool streaming;
static PlayerState outcome;

/* 启动前清零，运行时只在 DMA 回调中访问。 */
static uint32_t cursor, subsecond, silence_blocks, warmup;
static int32_t gain;
static bool enabled, starving;

static unsigned NextSlot(unsigned index)
{
  return (index + 1U) % AUDIO_QUEUE_SLOTS;
}

static bool Full(void)
{
  return NextSlot(write_pos) == read_pos;
}

static PlayerState QueueFrame(void)
{
  MP3Frame frame;
  FRESULT io;
  MP3Status status = MP3Decoder_Next(&frame, &io);
  if (status == MP3_END && rate != 0U)
  {
    ended = true;
    return PLAYER_RUNNING;
  }
  if (status == MP3_IO_ERROR)
  {
    return PLAYER_FILE_ERROR;
  }
  if (status != MP3_FRAME_READY || (frame.channels != 1U && frame.channels != 2U) ||
      (frame.samples_per_channel != 576U && frame.samples_per_channel != 1152U))
  {
    return PLAYER_MP3_ERROR;
  }
  if (rate == 0U)
  {
    rate = frame.sample_rate_hz;
    block_samples = frame.samples_per_channel;
  }
  if (rate != frame.sample_rate_hz || block_samples != frame.samples_per_channel)
  {
    return PLAYER_MP3_ERROR;  /* 不在 DMA 运行中切换时钟或改变已排队的帧长度。 */
  }

  const unsigned slot = write_pos;
  if (frame.channels == 1U)
  {
    memcpy(queue[slot], frame.pcm, block_samples * sizeof(int16_t));
  }
  else
  {
    /* 板上只有一只扬声器。左右相加先扩展到 32 位，再取平均避免削顶。 */
    for (unsigned i = 0U; i < block_samples; ++i)
    {
      queue[slot][i] = (int16_t)(((int32_t)frame.pcm[2U * i] + frame.pcm[2U * i + 1U]) / 2);
    }
  }
  write_pos = NextSlot(slot);  /* 原子发布后中断才能消费这帧。 */
  return PLAYER_RUNNING;
}

static void Render(uint16_t *dst, const int16_t *src, int32_t target)
{
  /* 在一个半区内平滑改变增益。两个 I2S 声道发送相同数据，兼容功放选声道接法。 */
  const int32_t step = target - gain;
  int32_t ramp = gain * (int32_t)HALF_FRAMES;
  for (unsigned i = 0U; i < HALF_FRAMES; ++i)
  {
    ramp += step;
    const int32_t scale = ramp / (int32_t)HALF_FRAMES;
    const int32_t sample = (src[i] * scale) / 32768;
    dst[2U * i] = dst[2U * i + 1U] = (uint16_t)sample;
  }
  gain = target;
}

static bool FillPlayback(uint16_t *dst)
{
  const unsigned slot = read_pos;
  const unsigned next = NextSlot(slot);
  const bool empty = slot == write_pos;
  const bool stop = stopping || (ended && empty);
  const bool mute = stop || paused;

  if (empty || (mute && gain == 0))
  {
    memset(dst, 0, HALF_BYTES);
    gain = 0;
    if (empty && !mute)
    {
      /* 读卡偶尔变慢时送静音，绝不重放过期数据。一次连续缺数只统计一次。 */
      if (!starving)
      {
        ++underruns;
        starving = true;
      }
      return false;
    }
    /* 另一个半区可能还有尾音。等最后的音频及一个静音半区送出再关功放。 */
    if (++silence_blocks >= 3U)
    {
      if (enabled)
      {
        AudioOutput_Amplifier(false);
        enabled = false;
      }
      return stop;
    }
    return false;
  }

  silence_blocks = 0U;
  starving = false;
  if (!enabled)
  {
    AudioOutput_Amplifier(true);
    enabled = true;
    warmup = (rate + 50U * HALF_FRAMES - 1U) / (50U * HALF_FRAMES);
  }
  if (warmup != 0U)
  {
    /* 先给功放约 20 ms 静音，启动和暂停恢复都不丢失开头的样本。 */
    --warmup;
    memset(dst, 0, HALF_BYTES);
    return false;
  }

  const bool last = ended && next == write_pos && cursor + HALF_FRAMES == block_samples;
  Render(dst, &queue[slot][cursor], (mute || last) ? 0 : gains[level]);
  cursor += HALF_FRAMES;
  if (cursor == block_samples)
  {
    cursor = 0U;
    read_pos = next;
  }
  subsecond += HALF_FRAMES;
  if (subsecond >= rate)
  {
    subsecond -= rate;
    ++seconds;
  }
  return false;
}

static PlayerState Finish(PlayerState result)
{
  streaming = false;
  queue = NULL;
  MP3Decoder_End();
  return result;
}

PlayerState AudioPlayer_Start(FIL *file)
{
  if (MP3Decoder_Begin(file) != FR_OK)
  {
    return PLAYER_FILE_ERROR;
  }
  queue = AudioWorkspace_PlaybackQueue();
  rate = block_samples = 0U;
  read_pos = write_pos = seconds = underruns = 0U;
  ended = stopping = paused = false;
  level = 3U;
  cursor = subsecond = silence_blocks = warmup = 0U;
  gain = 0;
  enabled = starving = streaming = false;
  /* 先取第一帧确定采样率。其余预缓冲由主循环逐帧完成，期间仍响应按键。 */
  outcome = PLAYER_DONE;
  PlayerState result = QueueFrame();
  return result == PLAYER_RUNNING ? PLAYER_RUNNING : Finish(result);
}

PlayerState AudioPlayer_Poll(void)
{
  if (queue == NULL)
  {
    return PLAYER_DONE;
  }
  if (streaming)
  {
    AudioOutputState state = AudioOutput_Poll();
    if (state != AUDIO_OUTPUT_RUNNING)
    {
      return Finish(state == AUDIO_OUTPUT_IDLE ? outcome : PLAYER_I2S_ERROR);
    }
  }
  if (!stopping && !ended && !paused && !Full())
  {
    PlayerState result = QueueFrame();
    if (result != PLAYER_RUNNING)
    {
      outcome = result;
      stopping = true;
    }
  }
  if (!streaming)
  {
    if (stopping)
    {
      return Finish(outcome);
    }
    if (!paused && (Full() || ended))
    {
      /* 11 帧预缓冲在 48 kHz 下约 264 ms，短文件在到达结尾后直接开始。 */
      streaming = AudioOutput_Start(rate, HALF_FRAMES, FillPlayback);
      if (!streaming)
      {
        return Finish(PLAYER_I2S_ERROR);
      }
    }
  }
  return PLAYER_RUNNING;
}

void AudioPlayer_RequestStop(void)
{
  stopping = true;
}

void AudioPlayer_TogglePause(void)
{
  if (!stopping)
  {
    paused = !paused;
  }
}

bool AudioPlayer_IsPaused(void)
{
  return paused;
}

void AudioPlayer_SetLevel(uint8_t value)
{
  level = value > AUDIO_PLAYER_MAX_LEVEL ? AUDIO_PLAYER_MAX_LEVEL : value;
}

uint8_t AudioPlayer_GetLevel(void)
{
  return (uint8_t)level;
}

uint32_t AudioPlayer_Seconds(void)
{
  return seconds;
}

uint32_t AudioPlayer_Rate(void)
{
  return rate;
}

uint32_t AudioPlayer_Underruns(void)
{
  return underruns;
}
