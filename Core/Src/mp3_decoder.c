#include "mp3_decoder.h"
#include "main.h"

/* minimp3 是单头文件库，只在此处生成实现。F411 使用标量单精度浮点运算。 */
#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
#define MINIMP3_IMPLEMENTATION
#include "minimp3.h"
#include "audio_workspace.h"

#include <stdbool.h>
#include <string.h>

static MP3Workspace *work;
static FIL *source;
static UINT offset;
static UINT available;

/* 长度字段每字节只用低 7 位，长度本身不含头部和可选的 v2.4 尾部。 */
static FSIZE_t TagLength(const uint8_t *header)
{
  if (memcmp(header, "ID3", 3U) != 0 || header[3] < 2U || header[3] > 4U)
  {
    return 0U;
  }
  FSIZE_t length = 0U;
  for (unsigned i = 6U; i < 10U; ++i)
  {
    if (header[i] & 0x80U)
    {
      return 0U;
    }
    length = (length << 7) | header[i];
  }
  const bool footer = header[3] == 4U && (header[5] & 0x10U);
  return length + 10U + (footer ? 10U : 0U);
}

/* ID3v2 可能包含很大的封面。先算出标签末尾，避免把整张封面读进解码缓冲。 */
static FRESULT SkipTag(FIL *file)
{
  uint8_t header[10];
  UINT count;
  /* f_read 请求 10 字节，实际长度由 count 返回。短文件不够构成完整标签。 */
  FRESULT result = f_read(file, header, sizeof(header), &count);
  if (result != FR_OK)
  {
    return result;
  }
  FSIZE_t start = count == sizeof(header) ? TagLength(header) : 0U;
  if (start > f_size(file))
  {
    start = 0U;  /* 不信任越界的标签长度，改由解码器在文件开头有限搜索。 */
  }
  /* f_lseek 的位置单位是字节，从文件开头算起。无标签时回到 0，保留第一帧。 */
  result = f_lseek(file, start);
  return result == FR_OK && f_tell(file) != start ? FR_INT_ERR : result;
}

FRESULT MP3Decoder_Begin(FIL *file)
{
  MP3Workspace *buffer = AudioWorkspace_AcquireMP3();
  if (buffer == NULL)
  {
    return FR_LOCKED;
  }
  work = buffer;
  FRESULT result = SkipTag(file);
  if (result != FR_OK)
  {
    MP3Decoder_End();
    return result;
  }
  source = file;
  offset = available = 0U;
  /* 共享区上一次可能装着 ADC 样本。只在切歌时初始化，帧之间要保留解码历史。 */
  memset(&work->decoder, 0, sizeof(work->decoder));
  mp3dec_init(&work->decoder);
  return FR_OK;
}

static FRESULT Refill(void)
{
  /* 把未消费的压缩数据移到开头，保留跨两次读卡的帧。 */
  memmove(work->input, work->input + offset, available);
  offset = 0U;
  const UINT room = sizeof(work->input) - available;
  UINT count;
  FRESULT result = f_read(source, work->input + available, room, &count);
  if (result != FR_OK)
  {
    return result;
  }
  available += count;
  return count < room && !f_eof(source) ? FR_INT_ERR : FR_OK;
}

MP3Status MP3Decoder_Next(MP3Frame *frame, FRESULT *io_result)
{
  *io_result = FR_OK;
  *frame = (MP3Frame){0};
  if (work == NULL)
  {
    return MP3_BUSY;
  }
  /* 限制无效数据的搜索量，防止错误扩展名或损坏文件让界面长时间失去响应。 */
  UINT skipped = 0U;
  while (skipped < 64U * 1024U)
  {
    if (available < 4096U && !f_eof(source))
    {
      *io_result = Refill();
      if (*io_result != FR_OK)
      {
        return MP3_IO_ERROR;
      }
    }
    if (available == 0U)
    {
      return MP3_END;
    }
    mp3dec_frame_info_t info = {0};
    const uint32_t start = HAL_GetTick();
    int samples = mp3dec_decode_frame(&work->decoder, work->input + offset,
                                      (int)available, work->pcm, &info);
    frame->decode_ms = HAL_GetTick() - start;
    if (info.frame_bytes <= 0 || (UINT)info.frame_bytes > available)
    {
      return MP3_INVALID;
    }
    /* frame_bytes 包含跳过的字节。某些帧只补充历史数据，没有 PCM 也要前进。 */
    UINT consumed = (UINT)info.frame_bytes;
    if (samples == 0 && consumed == available && consumed > 3072U && !f_eof(source))
    {
      /* 同步头可能落在缓冲末尾，保留尾部供下一轮拼接和同步。 */
      consumed -= 3072U;
    }
    offset += consumed;
    available -= consumed;
    if (samples == 0)
    {
      skipped += consumed;
      continue;
    }
    frame->pcm = work->pcm;
    frame->samples_per_channel = (uint16_t)samples;
    frame->channels = (uint16_t)info.channels;
    frame->sample_rate_hz = (uint32_t)info.hz;
    frame->bitrate_kbps = (uint16_t)info.bitrate_kbps;
    return MP3_FRAME_READY;
  }
  return MP3_INVALID;
}

void MP3Decoder_End(void)
{
  source = NULL;
  work = NULL;
  AudioWorkspace_ReleaseMP3();
}
