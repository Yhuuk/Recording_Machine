#ifndef BUTTONS_H
#define BUTTONS_H

typedef enum
{
  BUTTON_NONE = 0,
  BUTTON_UP,
  BUTTON_DOWN,
  BUTTON_CONFIRM,
  BUTTON_CONFIRM_DOUBLE,
  BUTTON_CONFIRM_LONG
} Button;

/* 进入界面时调用一次，忽略进入前已经按住的键。 */
void Buttons_Init(void);

/* 在主循环持续调用。方向键支持连选，Confirm 单击、双击和长按互斥。 */
Button Buttons_Poll(void);

#endif /* BUTTONS_H */
