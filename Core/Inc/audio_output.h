#ifndef AUDIO_OUTPUT_H
#define AUDIO_OUTPUT_H

#include <stdbool.h>
#include <stdint.h>

#define AUDIO_OUTPUT_MAX_HALF_FRAMES 192U

typedef enum
{
  AUDIO_OUTPUT_IDLE,
  AUDIO_OUTPUT_RUNNING,
  AUDIO_OUTPUT_ERROR
} AudioOutputState;

/* 回调只写刚发送完的半区，每帧左右各一个半字。尾音和静音送完后返回 true。 */
typedef bool (*AudioFillHalf)(uint16_t *dst);

bool AudioOutput_Start(uint32_t rate, uint16_t half_frames, AudioFillHalf fill);
void AudioOutput_Amplifier(bool enabled);
AudioOutputState AudioOutput_Poll(void);

#endif
