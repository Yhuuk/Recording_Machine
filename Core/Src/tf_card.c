#include "tf_card.h"

#include "tf_spi.h"

#include <stdbool.h>
#include <stddef.h>

/* 命令号与 SD 协议一致。ACMD 是应用命令，每次发送前都要先发 CMD55。 */
#define CMD0_GO_IDLE_STATE       0U
#define CMD8_SEND_IF_COND        8U
#define CMD9_SEND_CSD            9U
#define CMD16_SET_BLOCKLEN      16U
#define CMD17_READ_SINGLE_BLOCK 17U
#define ACMD41_SD_SEND_OP_COND  41U
#define CMD55_APP_CMD           55U
#define CMD58_READ_OCR          58U

#define R1_READY           0x00U
#define R1_IDLE            0x01U
#define R1_ILLEGAL_COMMAND 0x04U
#define ACMD41_HCS         (1UL << 30)
#define OCR_POWER_UP_DONE  (1UL << 31)
#define OCR_CCS            (1UL << 30)
#define OCR_3V3_RANGE      ((1UL << 20) | (1UL << 21))

#define RESET_TIMEOUT_MS   100U
#define INIT_TIMEOUT_MS    1500U
#define DATA_TIMEOUT_MS    200U

static TF_CardInfo card = {TF_CARD_UNKNOWN, 0U, 0xFFU};

const TF_CardInfo *TF_Card_GetInfo(void)
{
  return &card;
}

/* 开始一条命令，只读到 R1。此时 CS 仍为低，调用方读完后续内容后必须调用
 * EndCommand()，即使中途出错也要释放卡。 */
static TF_CardResult BeginCommand(uint8_t command, uint32_t argument)
{
  card.last_command = command;
  card.r1 = 0xFFU;

  /* 一条命令共 6 字节。首字节为 01 加 6 位命令号，中间 4 字节先发参数高位。
   * 最后一个字节是 CRC7 和结束位。CMD0(0) 和 CMD8(0x1AA) 的校验值固定，
   * 其余命令在 SPI 默认关闭 CRC 检查时只需保证最低位为 1。 */
  uint8_t frame[6] = {
    (uint8_t)(0x40U | command), (uint8_t)(argument >> 24), (uint8_t)(argument >> 16),
    (uint8_t)(argument >> 8), (uint8_t)argument, 0x01U
  };
  if (command == CMD0_GO_IDLE_STATE)
  {
    frame[5] = 0x95U;
  }
  else if (command == CMD8_SEND_IF_COND)
  {
    frame[5] = 0x87U;
  }

  TF_SPI_Select();
  if (TF_SPI_Transmit(frame, sizeof(frame)) != HAL_OK)
  {
    return TF_CARD_SPI_ERROR;
  }

  /* 卡可能先回几个 0xFF。R1 的最高位一定为 0，最多等 8 个空字节加响应本身。
   * 得到 R1 只代表卡有应答，具体数值还要按命令判断。 */
  for (uint8_t i = 0U; i < 9U; ++i)
  {
    uint8_t response;
    if (TF_SPI_Receive(&response, 1U) != HAL_OK)
    {
      return TF_CARD_SPI_ERROR;
    }
    if ((response & 0x80U) == 0U)
    {
      card.r1 = response;
      return TF_CARD_OK;
    }
  }
  return TF_CARD_NO_RESPONSE;
}

static TF_CardResult EndCommand(TF_CardResult result)
{
  return TF_SPI_Deselect() == HAL_OK ? result : TF_CARD_SPI_ERROR;
}

/* 普通命令只要 R1，extra 传 NULL。CMD8 的 R7 和 CMD58 的 R3 在 R1 后还有
 * 4 字节，把它们按高位在前拼成一个 32 位数，从 extra 带回。 */
static TF_CardResult ControlCommand(uint8_t command, uint32_t argument, uint32_t *extra)
{
  TF_CardResult result = BeginCommand(command, argument);
  if (result == TF_CARD_OK && extra != NULL && card.r1 <= R1_IDLE)
  {
    uint8_t bytes[4];
    if (TF_SPI_Receive(bytes, sizeof(bytes)) != HAL_OK)
    {
      result = TF_CARD_SPI_ERROR;
    }
    else
    {
      *extra = ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) |
               ((uint32_t)bytes[2] << 8) | bytes[3];
    }
  }
  return EndCommand(result);
}

static TF_CardResult EnterIdle(void)
{
  /* 供电稳定后至少等 1 ms。此时 CS 为高，发 10 个 0xFF 提供 80 个时钟，
   * 满足上电至少 74 个时钟的要求。随后在 CS 为低时发送 CMD0 进入 SPI 模式。 */
  uint8_t dummy[10];
  HAL_Delay(2U);
  if (TF_SPI_Receive(dummy, sizeof(dummy)) != HAL_OK)
  {
    return TF_CARD_SPI_ERROR;
  }

  const uint32_t start = HAL_GetTick();
  TF_CardResult result;
  do
  {
    result = ControlCommand(CMD0_GO_IDLE_STATE, 0U, NULL);
    if (result == TF_CARD_SPI_ERROR)
    {
      return result;
    }
    if (result == TF_CARD_OK && card.r1 == R1_IDLE)
    {
      return TF_CARD_OK;
    }
    HAL_Delay(2U);
  } while (HAL_GetTick() - start < RESET_TIMEOUT_MS);

  return result == TF_CARD_OK ? TF_CARD_BAD_RESPONSE : result;
}

static TF_CardResult CheckInterface(bool *version2)
{
  /* CMD8 的参数 0x1AA 中，1 表示主机提供 2.7～3.6 V，AA 是让卡原样回送的
   * 检查值。只有明确返回“空闲 + 不支持此命令”(0x05) 才按旧版 SD 卡处理。 */
  uint32_t r7 = 0U;
  TF_CardResult result = ControlCommand(CMD8_SEND_IF_COND, 0x1AAU, &r7);
  if (result != TF_CARD_OK)
  {
    return result;
  }
  if (card.r1 == (R1_IDLE | R1_ILLEGAL_COMMAND))
  {
    *version2 = false;
    return TF_CARD_OK;
  }
  if (card.r1 != R1_IDLE || (r7 & 0xFFU) != 0xAAU)
  {
    return TF_CARD_BAD_RESPONSE;
  }
  if ((r7 & 0xF00U) != 0x100U)
  {
    return TF_CARD_VOLTAGE_ERROR;
  }
  *version2 = true;
  return TF_CARD_OK;
}

static TF_CardResult WaitUntilReady(bool version2)
{
  /* ACMD41 的 HCS 位告诉新版卡主机支持块寻址。它不能用来判断卡的实际类型。
   * 卡内部上电需要时间，R1 从 0x01 变为 0x00 才表示完成。 */
  const uint32_t argument = version2 ? ACMD41_HCS : 0U;
  const uint32_t start = HAL_GetTick();
  do
  {
    TF_CardResult result = ControlCommand(CMD55_APP_CMD, 0U, NULL);
    if (result != TF_CARD_OK)
    {
      return result;
    }
    if (card.r1 != R1_IDLE && card.r1 != R1_READY)
    {
      return TF_CARD_BAD_RESPONSE;
    }

    result = ControlCommand(ACMD41_SD_SEND_OP_COND, argument, NULL);
    if (result != TF_CARD_OK)
    {
      return result;
    }
    if (card.r1 == R1_READY)
    {
      return TF_CARD_OK;
    }
    if (card.r1 != R1_IDLE)
    {
      return TF_CARD_BAD_RESPONSE;
    }
    HAL_Delay(5U);
  } while (HAL_GetTick() - start < INIT_TIMEOUT_MS);

  return TF_CARD_INIT_TIMEOUT;
}

/* R1 之后继续给时钟，直到收到数据起始标志 0xFE。length 只包含有效数据，
 * 读 CSD 时为 16 字节，读单个扇区时为 512 字节。 */
static TF_CardResult ReadDataBlock(uint8_t *data, uint16_t length)
{
  const uint32_t start = HAL_GetTick();
  do
  {
    uint8_t token;
    if (TF_SPI_Receive(&token, 1U) != HAL_OK)
    {
      return TF_CARD_SPI_ERROR;
    }
    if (token == 0xFEU)
    {
      /* 即使未启用 CRC 校验，也要把末尾两个校验字节读走，不能混入有效数据。 */
      uint8_t crc[2];
      if (TF_SPI_Receive(data, length) != HAL_OK || TF_SPI_Receive(crc, sizeof(crc)) != HAL_OK)
      {
        return TF_CARD_SPI_ERROR;
      }
      return TF_CARD_OK;
    }
    if (token != 0xFFU)
    {
      return TF_CARD_BAD_DATA;
    }
  } while (HAL_GetTick() - start < DATA_TIMEOUT_MS);

  return TF_CARD_DATA_TIMEOUT;
}

/* CMD9 和 CMD17 都要在同一次片选内接收 R1 和数据块。 */
static TF_CardResult ReadBlock(uint8_t command, uint32_t address, uint8_t *data, uint16_t length)
{
  TF_CardResult result = BeginCommand(command, address);
  if (result == TF_CARD_OK)
  {
    result = card.r1 == R1_READY ? ReadDataBlock(data, length) : TF_CARD_BAD_RESPONSE;
  }
  return EndCommand(result);
}

TF_CardResult TF_Card_ReadSectors(uint32_t sector, uint32_t count, uint8_t *data)
{
  if (card.type == TF_CARD_UNKNOWN)
  {
    return TF_CARD_NOT_READY;
  }

  /* FatFs 始终传扇区号。SDSC 的 CMD17 参数是字节地址，SDHC/SDXC 直接用扇区号。
   * 先检查整段地址，防止乘 512 或递增扇区号时溢出并绕回卡头。 */
  const bool byte_addressed = card.type == TF_CARD_SDSC_V1 || card.type == TF_CARD_SDSC_V2;
  const uint32_t last = byte_addressed ? UINT32_MAX / TF_SECTOR_SIZE : UINT32_MAX;
  if (data == NULL || count == 0U || count > UINT32_MAX / TF_SECTOR_SIZE ||
      sector > last || count - 1U > last - sector)
  {
    return TF_CARD_BAD_ARGUMENT;
  }

  /* 每次 CMD17 只读一块。遇到错误立即返回，不能把部分数据当作完整结果交给 FatFs。 */
  for (uint32_t i = 0U; i < count; ++i)
  {
    const uint32_t address = byte_addressed ? (sector + i) * TF_SECTOR_SIZE : sector + i;
    TF_CardResult result = ReadBlock(CMD17_READ_SINGLE_BLOCK, address,
                                     data + i * TF_SECTOR_SIZE, TF_SECTOR_SIZE);
    if (result != TF_CARD_OK)
    {
      return result;
    }
  }
  return TF_CARD_OK;
}

static TF_CardResult IdentifyBlockCard(TF_CardType *type)
{
  /* CMD58 对 SDHC 和 SDXC 返回相同的寻址标志。用 CMD9 读取卡的 CSD 寄存器，
   * 根据容量区分两者。这里读取的是卡自身的信息，不访问 FAT32 文件内容。 */
  uint8_t csd[16];
  TF_CardResult result = ReadBlock(CMD9_SEND_CSD, 0U, csd, sizeof(csd));
  if (result != TF_CARD_OK)
  {
    return result;
  }

  /* 仅按 CSD 2.0 解析，最高两位应为 01。C_SIZE 占第 69～48 位，
   * 容量为 (C_SIZE + 1) × 512 KiB，SDXC 的最小 C_SIZE 为 0xFFFF。 */
  if ((csd[0] >> 6) != 1U)
  {
    return TF_CARD_BAD_DATA;
  }
  const uint32_t c_size = ((uint32_t)(csd[7] & 0x3FU) << 16) |
                          ((uint32_t)csd[8] << 8) | csd[9];
  /* SDHC 的 C_SIZE 范围是 0x1010～0xFF5F。拒绝超出两种卡合法范围的值，
   * 避免把损坏的容量字段（例如全零）当成有效的 SDHC。 */
  if (c_size < 0x1010U || (c_size > 0xFF5FU && c_size < 0xFFFFU))
  {
    return TF_CARD_BAD_DATA;
  }
  *type = c_size >= 0xFFFFU ? TF_CARD_SDXC : TF_CARD_SDHC;
  return TF_CARD_OK;
}

static TF_CardResult IdentifyCard(bool version2, TF_CardType *type)
{
  /* CMD58 读取工作条件寄存器 OCR。位 31 表示上电完成，位 20、21 对应
   * 3.2～3.3 V 和 3.3～3.4 V，至少应支持本板 3.3 V 附近的一个区间。 */
  uint32_t ocr = 0U;
  TF_CardResult result = ControlCommand(CMD58_READ_OCR, 0U, &ocr);
  if (result != TF_CARD_OK)
  {
    return result;
  }
  if (card.r1 != R1_READY || (ocr & OCR_POWER_UP_DONE) == 0U)
  {
    return TF_CARD_BAD_RESPONSE;
  }
  if ((ocr & OCR_3V3_RANGE) == 0U)
  {
    return TF_CARD_VOLTAGE_ERROR;
  }

  /* 只有支持 CMD8 的卡才能用 CCS 位判断块寻址。SDHC/SDXC 固定为 512 字节。 */
  if (version2 && (ocr & OCR_CCS) != 0U)
  {
    return IdentifyBlockCard(type);
  }

  /* SDSC 使用字节地址。用 CMD16 把每次读写的块长度统一设为 512 字节。 */
  result = ControlCommand(CMD16_SET_BLOCKLEN, TF_SECTOR_SIZE, NULL);
  if (result != TF_CARD_OK)
  {
    return result;
  }
  if (card.r1 != R1_READY)
  {
    return TF_CARD_BAD_RESPONSE;
  }
  *type = version2 ? TF_CARD_SDSC_V2 : TF_CARD_SDSC_V1;
  return TF_CARD_OK;
}

/* 初始化顺序：CMD0 进入 SPI 模式 → CMD8 检查接口 → CMD55 + ACMD41 等待就绪
 * → CMD58 判断寻址方式 → CMD16 设置块长或 CMD9 区分 SDHC 和 SDXC。 */
TF_CardResult TF_Card_Init(void)
{
  /* 初始化期间一直使用 390.625 kHz。失败时保留最后的命令号和 R1，方便定位。 */
  card = (TF_CardInfo){TF_CARD_UNKNOWN, 0U, 0xFFU};
  if (TF_SPI_SetLowSpeed() != HAL_OK)
  {
    return TF_CARD_SPI_ERROR;
  }

  bool version2 = false;
  TF_CardType type = TF_CARD_UNKNOWN;
  TF_CardResult result = EnterIdle();
  if (result == TF_CARD_OK)
  {
    result = CheckInterface(&version2);
  }
  if (result == TF_CARD_OK)
  {
    result = WaitUntilReady(version2);
  }
  if (result == TF_CARD_OK)
  {
    result = IdentifyCard(version2, &type);
  }
  if (result != TF_CARD_OK)
  {
    return result;
  }

  /* 前面的命令均已释放 CS。切回 12.5 MHz 成功后才允许后续按卡类型读扇区。 */
  if (TF_SPI_SetHighSpeed() != HAL_OK)
  {
    return TF_CARD_SPI_ERROR;
  }
  card.type = type;
  return TF_CARD_OK;
}
