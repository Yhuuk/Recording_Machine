#ifndef AUDIO_TEST_H
#define AUDIO_TEST_H

#include <stdbool.h>
#include <stdint.h>

#define AUDIO_TEST_MAX_LEVEL 4U

typedef enum
{
  AUDIO_TEST_IDLE,
  AUDIO_TEST_RUNNING,
  AUDIO_TEST_ERROR
} AudioTest_State;

/* 在主循环启动一次约 3 秒的试音。每次从低音量开始，失败时功放保持关闭。 */
bool AudioTest_Start(void);
void AudioTest_SetLevel(uint8_t level);
uint8_t AudioTest_GetLevel(void);
/* 请求淡出后仍需调用 Poll，直到它在主循环中完成 DMA 停止。 */
void AudioTest_RequestStop(void);
AudioTest_State AudioTest_Poll(void);

#endif /* AUDIO_TEST_H */
