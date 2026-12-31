#include "buttons.h"
#include "main.h"

#define DEBOUNCE_MS 20U
#define DOUBLE_MS 300U
#define HOLD_MS 800U
#define REPEAT_MS 200U

static uint16_t candidate;
static uint16_t stable;
static uint32_t changed_at;
static uint32_t pressed_at;
static uint32_t released_at;
static bool blocked;
static bool held;
static bool pending;

bool Buttons_ConfirmPressed(void)
{
  return !blocked && stable == Confirm_Pin;
}

/* 三个按键均为低电平有效，用引脚掩码识别同时按下的情况。 */
static uint16_t ReadPressed(void)
{
  uint16_t pressed = 0U;
  if (HAL_GPIO_ReadPin(Up_GPIO_Port, Up_Pin) == GPIO_PIN_RESET)
  {
    pressed |= Up_Pin;
  }
  if (HAL_GPIO_ReadPin(Down_GPIO_Port, Down_Pin) == GPIO_PIN_RESET)
  {
    pressed |= Down_Pin;
  }
  if (HAL_GPIO_ReadPin(Confirm_GPIO_Port, Confirm_Pin) == GPIO_PIN_RESET)
  {
    pressed |= Confirm_Pin;
  }
  return pressed;
}

void Buttons_Init(void)
{
  stable = candidate = ReadPressed();
  changed_at = HAL_GetTick();
  blocked = stable != 0U;
  pending = false;
  held = false;
}

static Button OnChange(uint32_t now)
{
  const uint16_t previous = stable;
  stable = candidate;
  if (stable == 0U)
  {
    /* 长按返回后松手不能再发一次单击，否则会重新进入刚退出的目录。 */
    const bool click = !blocked && !held && previous == Confirm_Pin;
    blocked = false;
    if (click)
    {
      if (pending)
      {
        pending = false;
        return BUTTON_CONFIRM_DOUBLE;
      }
      pending = true;
      released_at = now;
    }
    return BUTTON_NONE;
  }

  if (blocked || previous != 0U ||
      (stable != Up_Pin && stable != Down_Pin && stable != Confirm_Pin))
  {
    blocked = true;
    pending = false;
    return BUTTON_NONE;
  }

  held = false;
  pressed_at = now;
  if (stable == Confirm_Pin)
  {
    return BUTTON_NONE;
  }
  /* 移动光标时取消尚未生效的单击，避免在新的选中项上误触确认。 */
  pending = false;
  return stable == Up_Pin ? BUTTON_UP : BUTTON_DOWN;
}

Button Buttons_Poll(void)
{
  const uint16_t pressed = ReadPressed();
  const uint32_t now = HAL_GetTick();
  if (pressed != candidate)
  {
    candidate = pressed;
    changed_at = now;
  }
  /* 仅在两次点击之间等待双击窗口。第二次已按下时，等松开再发双击。 */
  if (pending && stable == 0U && now - released_at >= DOUBLE_MS &&
      (candidate == 0U || changed_at - released_at >= DOUBLE_MS))
  {
    pending = false;
    return BUTTON_CONFIRM;
  }
  /* 按下和松开都要稳定 20 ms，不阻塞主循环。无符号相减允许时基回绕。 */
  if (now - changed_at < DEBOUNCE_MS)
  {
    return BUTTON_NONE;
  }
  if (candidate != stable)
  {
    return OnChange(now);
  }
  if (blocked || stable == 0U || now - pressed_at < (held ? REPEAT_MS : HOLD_MS))
  {
    return BUTTON_NONE;
  }
  if (stable == Confirm_Pin)
  {
    if (held)
    {
      return BUTTON_NONE;
    }
    held = true;
    pending = false;
    return BUTTON_CONFIRM_LONG;
  }
  held = true;
  pressed_at = now;
  return stable == Up_Pin ? BUTTON_UP : BUTTON_DOWN;
}
