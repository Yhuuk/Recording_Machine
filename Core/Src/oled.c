#include "oled.h"
#include "main.h"
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-braces"
#endif
#include "OLED_Font.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#define OLED_I2C_WRITE_ADDRESS 0x78U

#define OLED_SCL_WRITE(level) \
  HAL_GPIO_WritePin(OLED_SCL_GPIO_Port, OLED_SCL_Pin, \
                    (level) ? GPIO_PIN_SET : GPIO_PIN_RESET)
#define OLED_SDA_WRITE(level) \
  HAL_GPIO_WritePin(OLED_SDA_GPIO_Port, OLED_SDA_Pin, \
                    (level) ? GPIO_PIN_SET : GPIO_PIN_RESET)

static void OLED_I2C_Delay(void)
{
  for (volatile uint32_t count = 0U; count < 30U; ++count)
  {
    __NOP();
  }
}

static void OLED_I2C_Start(void)
{
  OLED_SDA_WRITE(1U);
  OLED_SCL_WRITE(1U);
  OLED_I2C_Delay();
  OLED_SDA_WRITE(0U);
  OLED_I2C_Delay();
  OLED_SCL_WRITE(0U);
}

static void OLED_I2C_Stop(void)
{
  OLED_SDA_WRITE(0U);
  OLED_I2C_Delay();
  OLED_SCL_WRITE(1U);
  OLED_I2C_Delay();
  OLED_SDA_WRITE(1U);
  OLED_I2C_Delay();
}

static void OLED_I2C_SendByte(uint8_t byte)
{
  for (uint8_t bit = 0U; bit < 8U; ++bit)
  {
    OLED_SCL_WRITE(0U);
    OLED_SDA_WRITE((byte & 0x80U) != 0U);
    OLED_I2C_Delay();
    OLED_SCL_WRITE(1U);
    OLED_I2C_Delay();
    byte <<= 1;
  }

  /* Release SDA during the ninth clock so the OLED can acknowledge. */
  OLED_SCL_WRITE(0U);
  OLED_SDA_WRITE(1U);
  OLED_I2C_Delay();
  OLED_SCL_WRITE(1U);
  OLED_I2C_Delay();
  OLED_SCL_WRITE(0U);
}

static void OLED_WriteCommand(uint8_t command)
{
  OLED_I2C_Start();
  OLED_I2C_SendByte(OLED_I2C_WRITE_ADDRESS);
  OLED_I2C_SendByte(0x00U);
  OLED_I2C_SendByte(command);
  OLED_I2C_Stop();
}

static void OLED_WriteDataBuffer(const uint8_t *data, uint16_t length)
{
  OLED_I2C_Start();
  OLED_I2C_SendByte(OLED_I2C_WRITE_ADDRESS);
  OLED_I2C_SendByte(0x40U);
  for (uint16_t index = 0U; index < length; ++index)
  {
    OLED_I2C_SendByte(data[index]);
  }
  OLED_I2C_Stop();
}

static void OLED_SetCursor(uint8_t page, uint8_t column)
{
  OLED_WriteCommand((uint8_t)(0xB0U | page));
  OLED_WriteCommand((uint8_t)(0x10U | ((column & 0xF0U) >> 4)));
  OLED_WriteCommand((uint8_t)(column & 0x0FU));
}

void OLED_Clear(void)
{
  static const uint8_t blank_line[128] = {0};

  for (uint8_t page = 0U; page < 8U; ++page)
  {
    OLED_SetCursor(page, 0U);
    OLED_WriteDataBuffer(blank_line, (uint16_t)sizeof(blank_line));
  }
}

void OLED_ShowChar(uint8_t line, uint8_t column, char character)
{
  uint8_t glyph;

  if ((line < 1U) || (line > 4U) || (column < 1U) || (column > 16U) ||
      (character < ' ') || (character > '~'))
  {
    return;
  }

  glyph = (uint8_t)(character - ' ');
  OLED_SetCursor((uint8_t)((line - 1U) * 2U),
                 (uint8_t)((column - 1U) * 8U));
  OLED_WriteDataBuffer(&OLED_F8x16[glyph][0], 8U);
  OLED_SetCursor((uint8_t)(((line - 1U) * 2U) + 1U),
                 (uint8_t)((column - 1U) * 8U));
  OLED_WriteDataBuffer(&OLED_F8x16[glyph][8], 8U);
}

void OLED_ShowString(uint8_t line, uint8_t column, const char *string)
{
  if (string == NULL)
  {
    return;
  }

  while ((*string != '\0') && (column <= 16U))
  {
    OLED_ShowChar(line, column, *string);
    ++column;
    ++string;
  }
}

static uint32_t OLED_Pow(uint32_t base, uint32_t exponent)
{
  uint32_t result = 1U;
  while (exponent-- != 0U)
  {
    result *= base;
  }
  return result;
}

void OLED_ShowNum(uint8_t line, uint8_t column, uint32_t number, uint8_t length)
{
  for (uint8_t index = 0U; index < length; ++index)
  {
    uint8_t digit = (uint8_t)(number /
      OLED_Pow(10U, (uint32_t)(length - index - 1U)) % 10U);
    OLED_ShowChar(line, (uint8_t)(column + index), (char)('0' + digit));
  }
}

void OLED_ShowSignedNum(uint8_t line, uint8_t column, int32_t number,
                        uint8_t length)
{
  uint32_t magnitude;

  if (number >= 0)
  {
    OLED_ShowChar(line, column, '+');
    magnitude = (uint32_t)number;
  }
  else
  {
    OLED_ShowChar(line, column, '-');
    magnitude = (uint32_t)(-(int64_t)number);
  }
  OLED_ShowNum(line, (uint8_t)(column + 1U), magnitude, length);
}

void OLED_ShowHexNum(uint8_t line, uint8_t column, uint32_t number,
                     uint8_t length)
{
  for (uint8_t index = 0U; index < length; ++index)
  {
    uint8_t digit = (uint8_t)(number /
      OLED_Pow(16U, (uint32_t)(length - index - 1U)) % 16U);
    char character = (digit < 10U) ? (char)('0' + digit)
                                   : (char)('A' + digit - 10U);
    OLED_ShowChar(line, (uint8_t)(column + index), character);
  }
}

void OLED_ShowBinNum(uint8_t line, uint8_t column, uint32_t number,
                     uint8_t length)
{
  for (uint8_t index = 0U; index < length; ++index)
  {
    uint8_t digit = (uint8_t)(number /
      OLED_Pow(2U, (uint32_t)(length - index - 1U)) % 2U);
    OLED_ShowChar(line, (uint8_t)(column + index), (char)('0' + digit));
  }
}

void OLED_Init(void)
{
  HAL_Delay(100U);
  OLED_SCL_WRITE(1U);
  OLED_SDA_WRITE(1U);

  OLED_WriteCommand(0xAEU);
  OLED_WriteCommand(0xD5U);
  OLED_WriteCommand(0x80U);
  OLED_WriteCommand(0xA8U);
  OLED_WriteCommand(0x3FU);
  OLED_WriteCommand(0xD3U);
  OLED_WriteCommand(0x00U);
  OLED_WriteCommand(0x40U);
  OLED_WriteCommand(0xA1U);
  OLED_WriteCommand(0xC8U);
  OLED_WriteCommand(0xDAU);
  OLED_WriteCommand(0x12U);
  OLED_WriteCommand(0x81U);
  OLED_WriteCommand(0xCFU);
  OLED_WriteCommand(0xD9U);
  OLED_WriteCommand(0xF1U);
  OLED_WriteCommand(0xDBU);
  OLED_WriteCommand(0x30U);
  OLED_WriteCommand(0xA4U);
  OLED_WriteCommand(0xA6U);
  OLED_WriteCommand(0x8DU);
  OLED_WriteCommand(0x14U);
  OLED_WriteCommand(0xAFU);

  OLED_Clear();
}
