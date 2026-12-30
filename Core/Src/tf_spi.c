#include "tf_spi.h"

#include "spi.h"

#include <string.h>

/* 低速下传输 512 字节约需 10.5 ms。这里只限制一次 SPI 收发，卡内部的等待另计。 */
#define TF_SPI_TIMEOUT_MS 50U

static HAL_StatusTypeDef TF_SPI_SetPrescaler(uint32_t prescaler)
{
  if (hspi1.Instance != SPI1 || hspi1.State == HAL_SPI_STATE_RESET ||
      hspi1.State == HAL_SPI_STATE_ERROR)
  {
    return HAL_ERROR;
  }

  /* HAL 正在使用 SPI1 时，__HAL_LOCK 会直接返回 HAL_BUSY。 */
  __HAL_LOCK(&hspi1);

  /* TXE 只表示发送缓冲区已空，还要确认最后一位已发完（BSY 清零）。
   * 片选由上层控制，此处不主动拉高，以免截断尚未结束的命令。 */
  if (hspi1.State != HAL_SPI_STATE_READY ||
      HAL_GPIO_ReadPin(TF_CS_GPIO_Port, TF_CS_Pin) != GPIO_PIN_SET ||
      __HAL_SPI_GET_FLAG(&hspi1, SPI_FLAG_TXE) == RESET ||
      __HAL_SPI_GET_FLAG(&hspi1, SPI_FLAG_BSY) != RESET)
  {
    __HAL_UNLOCK(&hspi1);
    return HAL_BUSY;
  }

  const uint32_t cr1 = hspi1.Instance->CR1;
  if ((cr1 & SPI_CR1_BR) != prescaler)
  {
    /* 仅在 SPI 停用时修改分频位。首次传输前 HAL 可能还没有使能 SPI，
     * 因此切换后要保留原来的使能状态。 */
    __HAL_SPI_DISABLE(&hspi1);
    MODIFY_REG(hspi1.Instance->CR1, SPI_CR1_BR, prescaler);
    if ((cr1 & SPI_CR1_SPE) != 0U)
    {
      __HAL_SPI_ENABLE(&hspi1);
    }
  }

  /* 保持 HAL 句柄与硬件一致，后续重新初始化 SPI 时沿用当前分频。 */
  hspi1.Init.BaudRatePrescaler = prescaler;
  __HAL_UNLOCK(&hspi1);
  return HAL_OK;
}

HAL_StatusTypeDef TF_SPI_SetLowSpeed(void)
{
  /* SPI1 的 PCLK2 为 100 MHz，256 分频得到 390.625 kHz，低于初始化上限 400 kHz。 */
  return TF_SPI_SetPrescaler(SPI_BAUDRATEPRESCALER_256);
}

HAL_StatusTypeDef TF_SPI_SetHighSpeed(void)
{
  /* 恢复 CubeMX 配置的 8 分频，正常传输时 SCK 为 12.5 MHz。 */
  return TF_SPI_SetPrescaler(SPI_BAUDRATEPRESCALER_8);
}

void TF_SPI_Select(void)
{
  HAL_GPIO_WritePin(TF_CS_GPIO_Port, TF_CS_Pin, GPIO_PIN_RESET);
}

HAL_StatusTypeDef TF_SPI_Deselect(void)
{
  /* CS 拉高后再给卡 8 个时钟，让卡释放 MISO，并隔开相邻的两条命令。 */
  const uint8_t idle = 0xFFU;
  HAL_GPIO_WritePin(TF_CS_GPIO_Port, TF_CS_Pin, GPIO_PIN_SET);
  return TF_SPI_Transmit(&idle, 1U);
}

HAL_StatusTypeDef TF_SPI_Transmit(const uint8_t *data, uint16_t length)
{
  return HAL_SPI_Transmit(&hspi1, data, length, TF_SPI_TIMEOUT_MS);
}

HAL_StatusTypeDef TF_SPI_Receive(uint8_t *data, uint16_t length)
{
  if (data == NULL || length == 0U)
  {
    return HAL_ERROR;
  }

  /* SPI 主机必须发送数据才能产生时钟。读卡时 MOSI 要保持高电平，
   * 先填入 0xFF，HAL 每发出一个字节就用收到的字节覆盖原位置。 */
  memset(data, 0xFF, length);
  return HAL_SPI_TransmitReceive(&hspi1, data, data, length, TF_SPI_TIMEOUT_MS);
}
