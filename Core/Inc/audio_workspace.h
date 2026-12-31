#ifndef AUDIO_WORKSPACE_H
#define AUDIO_WORKSPACE_H

#include "minimp3.h"

#define AUDIO_QUEUE_SLOTS 12U
typedef int16_t AudioBlock[MINIMP3_MAX_SAMPLES_PER_FRAME / 2U];

typedef struct
{
  mp3dec_t decoder;
  uint8_t input[16U * 1024U];
  int16_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
  AudioBlock queue[AUDIO_QUEUE_SLOTS];
} MP3Workspace;

/* 仅在主循环申请和归还。另一方占用时返回 NULL，归还后旧指针立即失效。 */
uint16_t *AudioWorkspace_AcquireCapture(void);
void AudioWorkspace_ReleaseCapture(void);
MP3Workspace *AudioWorkspace_AcquireMP3(void);
/* 解码器成功申请后，播放器才可以使用同一块内存里的单声道队列。 */
AudioBlock *AudioWorkspace_PlaybackQueue(void);
void AudioWorkspace_ReleaseMP3(void);

#endif
