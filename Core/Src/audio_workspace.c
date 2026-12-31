#include "audio_workspace.h"
#include "microphone_input.h"

#include <stddef.h>

/* 录音占用的 64000 字节在统计完成后交给解码器。ADC 的循环 DMA 缓冲仍独立。 */
static union
{
  uint16_t capture[MICROPHONE_INPUT_SAMPLE_COUNT];
  MP3Workspace mp3;
} workspace;

_Static_assert(sizeof(workspace.mp3) <= sizeof(workspace.capture),
               "Playback buffers exceed the shared capture area");

static enum { FREE, CAPTURE, DECODE } owner;

uint16_t *AudioWorkspace_AcquireCapture(void)
{
  if (owner != FREE)
  {
    return NULL;
  }
  owner = CAPTURE;
  return workspace.capture;
}

void AudioWorkspace_ReleaseCapture(void)
{
  if (owner == CAPTURE)
  {
    owner = FREE;
  }
}

MP3Workspace *AudioWorkspace_AcquireMP3(void)
{
  if (owner != FREE)
  {
    return NULL;
  }
  owner = DECODE;
  return &workspace.mp3;
}

AudioBlock *AudioWorkspace_PlaybackQueue(void)
{
  return owner == DECODE ? workspace.mp3.queue : NULL;
}

void AudioWorkspace_ReleaseMP3(void)
{
  if (owner == DECODE)
  {
    owner = FREE;
  }
}
