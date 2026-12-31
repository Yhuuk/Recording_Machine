#ifndef __OLED_H
#define __OLED_H

#include <stdint.h>

void OLED_Init(void);
void OLED_Clear(void);
void OLED_ShowChar(uint8_t line, uint8_t column, char character);
void OLED_ShowString(uint8_t line, uint8_t column, const char *string);
/* 黄蓝双色屏顶部 16 像素排两行状态，下面 48 像素排四行正文。行号从 1 开始。 */
#define OLED_BODY_FIRST_LINE 3U
#define OLED_BODY_ROWS       4U

/* 紧凑排版仅在主循环使用。BeginFrame 清空缓冲，EndFrame 将整屏送到 OLED。
 * 第 1、2 行显示 6×8 的英文状态，第 3～6 行显示 12×12 的 GBK 汉字和 6×12 的半角字符。
 * x 是从 0 开始的水平像素坐标，返回值指向第一个未显示的字符，供换行使用。 */
void OLED_BeginFrame(void);
/* 黄色区左侧放 12 像素目录名，右侧两行各显示最多 11 个半角字符。 */
void OLED_DrawHeader(const char *label, const char *top, const char *bottom);
/* 只重画并发送黄色区域，播放时更新计时和音量用。 */
void OLED_UpdateHeader(const char *label, const char *top, const char *bottom);
/* 在蓝色区指定行画一个 12×12 文件夹图标。 */
void OLED_DrawFolder(uint8_t line, uint8_t x);
const char *OLED_DrawCompactLine(uint8_t line, uint8_t x, const char *text);
void OLED_EndFrame(void);
void OLED_ShowNum(uint8_t line, uint8_t column, uint32_t number, uint8_t length);
void OLED_ShowSignedNum(uint8_t line, uint8_t column, int32_t number, uint8_t length);
void OLED_ShowHexNum(uint8_t line, uint8_t column, uint32_t number, uint8_t length);
void OLED_ShowBinNum(uint8_t line, uint8_t column, uint32_t number, uint8_t length);

#endif
