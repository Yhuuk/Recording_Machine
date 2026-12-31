#ifndef TF_CARD_H
#define TF_CARD_H

#include <stdint.h>

#define TF_SECTOR_SIZE 512U

/* SDSC 的读写地址以字节为单位，SDHC 和 SDXC 直接使用 512 字节扇区号。 */
typedef enum
{
  TF_CARD_UNKNOWN = 0,
  TF_CARD_SDSC_V1,
  TF_CARD_SDSC_V2,
  TF_CARD_SDHC,
  TF_CARD_SDXC
} TF_CardType;

typedef enum
{
  TF_CARD_OK = 0,
  TF_CARD_SPI_ERROR,      /* SPI 切速或收发失败 */
  TF_CARD_NO_RESPONSE,    /* 发送命令后没有收到有效的 R1 响应 */
  TF_CARD_BAD_RESPONSE,   /* 卡有应答，但状态或回送的检查值不对 */
  TF_CARD_VOLTAGE_ERROR,  /* 卡不支持本板的工作电压 */
  TF_CARD_INIT_TIMEOUT,   /* ACMD41 一直报告卡还在初始化 */
  TF_CARD_DATA_TIMEOUT,   /* 已收到 R1，但一直等不到数据块 */
  TF_CARD_BAD_DATA,       /* 数据起始标志或卡寄存器内容异常 */
  TF_CARD_NOT_READY,      /* 尚未识别卡 */
  TF_CARD_BAD_ARGUMENT    /* 缓冲区、扇区号或数量不合法 */
} TF_CardResult;

typedef struct
{
  TF_CardType type;       /* 只有初始化和高速切换都成功后，类型才有效 */
  uint8_t last_command;   /* 最近发送的命令号，41 表示 ACMD41 */
  uint8_t r1;             /* 最近一条命令的首个响应字节，0xFF 表示没有有效响应 */
} TF_CardInfo;

/* 在 GPIO 和 SPI1 初始化后从主循环调用。每次重新识别都会先清除旧卡信息。
 * 仅当返回 TF_CARD_OK 时才能开始读扇区，此时 CS 已释放，SPI1 已切回高速。 */
TF_CardResult TF_Card_Init(void);

/* 从 sector（从 0 开始的扇区号）连续读 count 个扇区。
 * data 至少要有 count × 512 字节。只有返回 TF_CARD_OK 才能使用整段数据。 */
TF_CardResult TF_Card_ReadSectors(uint32_t sector, uint32_t count, uint8_t *data);

/* 返回驱动内部的只读信息。下一次初始化会更新它，不能用它判断卡是否刚被拔出。 */
const TF_CardInfo *TF_Card_GetInfo(void);

#endif /* TF_CARD_H */
