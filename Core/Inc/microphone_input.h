#ifndef MICROPHONE_INPUT_H
#define MICROPHONE_INPUT_H

#include <stdbool.h>
#include <stdint.h>

#define MICROPHONE_INPUT_SAMPLE_RATE_HZ 16000U
#define MICROPHONE_INPUT_DURATION_SECONDS 2U
#define MICROPHONE_INPUT_SAMPLE_COUNT (MICROPHONE_INPUT_SAMPLE_RATE_HZ * MICROPHONE_INPUT_DURATION_SECONDS)

typedef enum
{
  MICROPHONE_INPUT_IDLE,
  MICROPHONE_INPUT_RECORDING,
  MICROPHONE_INPUT_STOPPING,
  MICROPHONE_INPUT_COMPLETE,
  MICROPHONE_INPUT_ERROR
} MicrophoneInput_State;

/* Call from the main loop after CubeMX has initialized DMA, ADC1 and TIM2. */
bool MicrophoneInput_Start(void);
MicrophoneInput_State MicrophoneInput_Poll(void);

/* Returns SAMPLE_COUNT raw ADC samples after completion, valid until the next start. */
const uint16_t *MicrophoneInput_GetSamples(void);

#endif
