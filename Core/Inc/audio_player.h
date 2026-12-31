#ifndef AUDIO_PLAYER_H
#define AUDIO_PLAYER_H

#include "ff.h"
#include <stdbool.h>
#include <stdint.h>

#define AUDIO_PLAYER_MAX_LEVEL 10U

typedef enum
{
  PLAYER_RUNNING,
  PLAYER_DONE,
  PLAYER_FILE_ERROR,
  PLAYER_MP3_ERROR,
  PLAYER_I2S_ERROR
} PlayerState;

/* 文件由调用者打开和关闭。返回 PLAYER_RUNNING 后必须持续 Poll 到停止或报错。 */
PlayerState AudioPlayer_Start(FIL *file);
PlayerState AudioPlayer_Poll(void);
void AudioPlayer_RequestStop(void);
void AudioPlayer_TogglePause(void);
bool AudioPlayer_IsPaused(void);
void AudioPlayer_SetLevel(uint8_t value);
uint8_t AudioPlayer_GetLevel(void);
uint32_t AudioPlayer_Seconds(void);
uint32_t AudioPlayer_Rate(void);
uint32_t AudioPlayer_Underruns(void);

#endif
