/**
 * @file    hal_gpio.c
 * @brief   HAL 层：GPIO 统一接口实现（沿用参考工程）
 *
 * @details 引脚方向、复用、上下拉由 pin_mux.c（PINS_DRV_Init）配置；本模块只负责
 *          按 cfg_board.h 的引脚表写输出初值、读写引脚。
 *
 *          YTM32B1LE1 的 GPIO 有独立的端口输入使能寄存器 PIER
 *          （FEATURE_PINS_HAS_INPUT_DISABLE），SDK 的 PINS_DRV_Init() 不配置它；
 *          输入通路关闭时 PDIR 恒读 0（nFAULT 会被误判为故障）。
 *          HAL_GPIO_Init 显式打开引脚表中所有输入脚的输入通路。
 */

/* ========================================================================== */
/* 头文件                                                                      */
/* ========================================================================== */
#include "hal_gpio.h"
#include "cfg_board.h"
#include "pins_driver.h"

/* ========================================================================== */
/* 类型定义                                                                    */
/* ========================================================================== */
/* 逻辑引脚 → 物理引脚 的映射项 */
typedef struct {
    GPIO_Type *port;        /* GPIO 端口基址 */
    u8         idx;         /* 端口内引脚号 */
    bool       is_output;   /* true = 输出 */
    bool       init_high;   /* 输出初值 */
} gpio_map_t;

/* ========================================================================== */
/* 模块内变量                                                                  */
/* ========================================================================== */
/* 映射表：顺序必须与 hal_pin_t 枚举一致（见 cfg_board.h） */
static const gpio_map_t s_map[HPIN_COUNT] = { BOARD_GPIO_PIN_TABLE };

/* ========================================================================== */
/* 对外接口                                                                    */
/* ========================================================================== */

/**
 * @brief   按引脚表写输出初值，打开输入脚的输入通路。
 * @details 对每个逻辑引脚：
 *          - 输出：写 init_high 指定的初值；
 *          - 输入（芯片支持输入关闭功能时）：读-改-写端口输入关闭寄存器，
 *            仅清除本引脚对应位，同端口其它引脚不受影响。
 * @note    必须在 PINS_DRV_Init 之后、任何读引脚操作之前调用。
 */
void HAL_GPIO_Init(void)
{
    u8 i;   /* 引脚表下标 */

    for (i = 0U; i < (u8)HPIN_COUNT; i++)
    {
        if (s_map[i].is_output)
        {
            /* 输出脚：写上电初值 */
            PINS_DRV_WritePin(s_map[i].port, s_map[i].idx, s_map[i].init_high ? 1U : 0U);
        }
#if defined(FEATURE_PINS_HAS_INPUT_DISABLE) && (FEATURE_PINS_HAS_INPUT_DISABLE != 0)
        else
        {
            /* 输入脚：清除"输入关闭"位，打开输入通路，其它引脚不受影响 */
            pins_channel_type_t dis = PINS_DRV_GetPortInputDisable(s_map[i].port);
            dis &= (pins_channel_type_t)~((pins_channel_type_t)1U << s_map[i].idx);
            PINS_DRV_SetPortInputDisable(s_map[i].port, dis);
        }
#endif
    }
}

/**
 * @brief      写输出引脚。
 * @param[in]  pin   逻辑引脚（越界忽略）
 * @param[in]  high  true = 高，false = 低
 */
void HAL_GPIO_Write(hal_pin_t pin, bool high)
{
    /* 越界保护：非法引脚直接忽略 */
    if (pin < HPIN_COUNT)
    {
        PINS_DRV_WritePin(s_map[pin].port, s_map[pin].idx, high ? 1U : 0U);
    }
}

/**
 * @brief      读引脚原始电平。
 * @param[in]  pin  逻辑引脚
 * @return     true = 高电平；false = 低电平或引脚越界
 */
bool HAL_GPIO_Read(hal_pin_t pin)
{
    /* 越界保护 */
    if (pin >= HPIN_COUNT)
    {
        return false;
    }
    /* 读整个端口输入寄存器，再取出本引脚对应位 */
    return ((PINS_DRV_ReadPins(s_map[pin].port) >> s_map[pin].idx) & 1U) != 0U;
}
