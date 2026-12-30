#ifndef TF_SPI_H
#define TF_SPI_H

#include "stm32f4xx_hal.h"

/* 在 MX_GPIO_Init() 和 MX_SPI1_Init() 完成后，由主循环在 TF_CS 为高时调用。
 * HAL_OK 表示已到目标速度。HAL_BUSY 表示卡仍被选中或总线忙，释放后再试。
 * HAL_ERROR 表示 SPI1 未初始化或状态异常。切速失败时不要继续发送命令。 */

/* 每次初始化或重新识别 TF 卡时，在发送第一组空时钟之前调用。 */
HAL_StatusTypeDef TF_SPI_SetLowSpeed(void);

/* 卡初始化成功并释放片选后调用，后续读写沿用高速。 */
HAL_StatusTypeDef TF_SPI_SetHighSpeed(void);

/* 选中卡后保持 CS 为低，直到命令、响应及可选的数据块全部传完。
 * 释放卡时还会补发 8 个时钟，所以也需要检查返回值。 */
void TF_SPI_Select(void);
HAL_StatusTypeDef TF_SPI_Deselect(void);

/* length 的单位是字节。收发函数均不改变 CS，只有 HAL_OK 才表示整段传输完成。 */
HAL_StatusTypeDef TF_SPI_Transmit(const uint8_t *data, uint16_t length);
HAL_StatusTypeDef TF_SPI_Receive(uint8_t *data, uint16_t length);

#endif /* TF_SPI_H */
