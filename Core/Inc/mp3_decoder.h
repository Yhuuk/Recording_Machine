#ifndef MP3_DECODER_H
#define MP3_DECODER_H

#include "ff.h"
#include <stdint.h>

typedef struct
{
  /* 有符号 16 位，双声道按左右交错。只在下次解码或 End 之前有效。 */
  const int16_t *pcm;
  uint16_t samples_per_channel;
  uint16_t channels;
  uint32_t sample_rate_hz;
  uint16_t bitrate_kbps;
  uint32_t decode_ms;
} MP3Frame;

typedef enum
{
  MP3_FRAME_READY,
  MP3_END,
  MP3_INVALID,
  MP3_IO_ERROR,
  MP3_BUSY
} MP3Status;

/* 借用刚刚只读打开的文件，在主循环逐帧读取。Begin 成功后须先 End 再关闭文件。 */
FRESULT MP3Decoder_Begin(FIL *file);
MP3Status MP3Decoder_Next(MP3Frame *frame, FRESULT *io_result);
void MP3Decoder_End(void);

#endif
