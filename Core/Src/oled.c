#include "oled.h"
#include "main.h"
#include <string.h>
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-braces"
#endif
#include "OLED_Font.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#define OLED_I2C_WRITE_ADDRESS 0x78U

/* 紧凑排版使用 tools/make_oled_font.py 生成的 12 像素字模。 */
extern const uint8_t oled_font12[];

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

/* 字库前 95 个半角字符各占 9 字节，之后的全角字符各占 18 字节。 */
static const uint8_t *FindGlyph(uint8_t high, uint8_t low)
{
  /* A1～A9 为符号区，B0～F7 为汉字区。未收录的字符用方框（A1 F5）代替。 */
  uint16_t index = 0xF5U - 0xA1U;
  if (low >= 0xA1U && low <= 0xFEU)
  {
    if (high >= 0xA1U && high <= 0xA9U)
    {
      index = (high - 0xA1U) * 94U + low - 0xA1U;
    }
    else if (high >= 0xB0U && high <= 0xF7U)
    {
      index = (high - 0xB0U + 9U) * 94U + low - 0xA1U;
    }
  }
  return oled_font12 + 95U * 9U + index * 18U;
}

/* OLED 以 8 个像素为一页，连续两行 12 像素文字共用中间一页。
 * 先在 RAM 里拼好整屏，避免后一行覆盖前一行的下半部分。 */
static uint8_t frame[8][128];

void OLED_BeginFrame(void)
{
  memset(frame, 0, sizeof(frame));
}

static void DrawColumn(uint8_t line, uint8_t x, uint16_t bits)
{
  if (line == 0U)
  {
    /* 目录名可能有中文，单独用黄色区的完整高度，上下各留两个像素。 */
    frame[0][x] = (uint8_t)(bits << 2);
    frame[1][x] = (uint8_t)(bits >> 6);
    return;
  }
  if (line == 1U)
  {
    /* 标题使用大写字母和数字，取中间 8 个像素。 */
    frame[0][x] = (uint8_t)(bits >> 2);
    return;
  }
  if (line == 2U)
  {
    /* 两行状态之间留出 1 个像素。 */
    const uint8_t strokes = (uint8_t)(bits >> 2);
    frame[1][x] = (uint8_t)(((strokes & 0x0FU) << 1) | (strokes & 0xF0U));
    return;
  }

  /* 蓝色区从 y=16 开始，四行字分别从 16、28、40、52 起笔，避开分色间隙。 */
  const uint8_t y = 16U + (line - OLED_BODY_FIRST_LINE) * 12U;
  const uint8_t page = y / 8U;
  const uint16_t column = bits << (y % 8U);
  frame[page][x] |= (uint8_t)column;
  frame[page + 1U][x] |= (uint8_t)(column >> 8);
}

static const char *DrawText(uint8_t line, uint8_t x, uint8_t end, const char *text)
{
  if (line >= OLED_BODY_FIRST_LINE + OLED_BODY_ROWS || text == NULL)
  {
    return text;
  }

  while (*text != '\0' && x < end)
  {
    const uint8_t first = (uint8_t)text[0];
    const uint8_t second = (uint8_t)text[1];
    const uint8_t *glyph;
    uint8_t width;
    if (first >= 0x81U && first <= 0xFEU && second >= 0x40U &&
        second <= 0xFEU && second != 0x7FU)
    {
      width = 12U;
      glyph = FindGlyph(first, second);
    }
    else
    {
      width = 6U;
      glyph = oled_font12 + ((first >= ' ' && first <= '~' ? first : '?') - ' ') * 9U;
    }
    if (x + width > end)
    {
      break;  /* 整个字放不下就留给下一行，不把双字节汉字拆开。 */
    }

    /* 每 3 字节打包左右两列，每列 12 位。逐字节读取，不要求字模地址对齐。 */
    for (uint8_t i = 0U; i < width; i += 2U, glyph += 3)
    {
      DrawColumn(line, x++, glyph[0] | ((glyph[1] & 0x0FU) << 8));
      DrawColumn(line, x++, (glyph[1] >> 4) | (glyph[2] << 4));
    }
    text += width == 12U ? 2U : 1U;
  }
  return text;
}

const char *OLED_DrawCompactLine(uint8_t line, uint8_t x, const char *text)
{
  return line == 0U ? text : DrawText(line, x, 128U, text);
}

void OLED_DrawHeader(const char *label, const char *top, const char *bottom)
{
  /* 左侧 60 像素反白，右侧留出 2 像素间隔再画序号和类型。 */
  DrawText(0U, 0U, 60U, label);
  for (uint8_t x = 0U; x < 60U; ++x)
  {
    frame[0][x] = (uint8_t)~frame[0][x];
    frame[1][x] = (uint8_t)~frame[1][x];
  }
  OLED_DrawCompactLine(1U, 62U, top);
  OLED_DrawCompactLine(2U, 62U, bottom);
}

void OLED_UpdateHeader(const char *label, const char *top, const char *bottom)
{
  memset(frame, 0, 2U * sizeof(frame[0]));
  OLED_DrawHeader(label, top, bottom);
  for (uint8_t page = 0U; page < 2U; ++page)
  {
    OLED_SetCursor(page, 0U);
    OLED_WriteDataBuffer(frame[page], sizeof(frame[page]));
  }
}

void OLED_DrawFolder(uint8_t line, uint8_t x)
{
  /* 每一列低位在上，图标右侧留一列空白。 */
  static const uint16_t folder[] = {
    0x7FEU, 0x412U, 0x412U, 0x412U, 0x414U, 0x418U,
    0x418U, 0x418U, 0x418U, 0x418U, 0x7F8U, 0x000U
  };
  if (line < OLED_BODY_FIRST_LINE || line >= OLED_BODY_FIRST_LINE + OLED_BODY_ROWS ||
      x + 12U > 128U)
  {
    return;
  }
  for (uint8_t i = 0U; i < 12U; ++i)
  {
    DrawColumn(line, x + i, folder[i]);
  }
}

void OLED_EndFrame(void)
{
  for (uint8_t page = 0U; page < 8U; ++page)
  {
    OLED_SetCursor(page, 0U);
    OLED_WriteDataBuffer(frame[page], 128U);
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
