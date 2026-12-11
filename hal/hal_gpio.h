/**
 * @file    hal_gpio.h
 * @brief   HAL 层：GPIO 统一接口（逻辑引脚抽象，可替换）
 *
 * @details 上层只认逻辑引脚 hal_pin_t，不碰 SDK 的端口/引脚号。物理映射在
 *          cfg_board.h 的 BOARD_GPIO_PIN_TABLE 里，顺序必须与本枚举一致。
 *          改板或换 MCU 时只需修改引脚表和本模块实现，上层代码不受影响。
 *
 * @note    读接口返回的是引脚原始电平，有效电平（高有效 / 低有效）的归一化
 *          由使用者（hw_input、motor_drv、hal_pwr）按 cfg_board.h 中的配置处理。
 */
#ifndef HAL_GPIO_H
#define HAL_GPIO_H

#include "types.h"

/** 逻辑引脚（顺序必须与 cfg_board.h 的 BOARD_GPIO_PIN_TABLE 对应） */
typedef enum {
    HPIN_DRV_NSLEEP = 0,  /**< 输出: MPQ6528 nSLEEP          */
    HPIN_DRV_ENA,         /**< 输出: MPQ6528 ENA             */
    HPIN_DRV_ENB,         /**< 输出: MPQ6528 ENB             */
    HPIN_DRV_NFAULT,      /**< 输入: MPQ6528 nFAULT（低=故障） */
    HPIN_SW_OPEN,         /**< 输入: 按键 A（开启）          */
    HPIN_SW_CLOSE,        /**< 输入: 按键 B（关闭）          */
    HPIN_IGN,             /**< 输入: IGN                     */
    HPIN_HALL_1,          /**< 输入: HALL_01（eTMR0_CH0 复用）*/
    HPIN_HALL_2,          /**< 输入: HALL_02（eTMR0_CH1 复用）*/
    HPIN_COUNT            /**< 逻辑引脚总数（非引脚，用于数组长度与越界检查） */
} hal_pin_t;

/**
 * @brief   按引脚表写输出初值、打开输入通路（PINS_DRV_Init 之后调用）。
 * @details 遍历引脚表：
 *          - 输出脚：写入表中规定的上电初值（保证功率级处于安全态）；
 *          - 输入脚：清除端口"输入关闭"位，打开输入通路（YTM32B1LE1 特有寄存器 PIER）。
 * @note    引脚方向、复用、上下拉由 pin_mux.c 中的 PINS_DRV_Init 完成，本函数不再配置。
 */
void HAL_GPIO_Init(void);

/**
 * @brief      写输出引脚。
 * @param[in]  pin   逻辑引脚，应为输出脚；越界时忽略
 * @param[in]  high  true = 输出高电平，false = 输出低电平
 */
void HAL_GPIO_Write(hal_pin_t pin, bool high);

/**
 * @brief      读引脚原始电平（未做有效电平归一化）。
 * @param[in]  pin  逻辑引脚；越界时返回 false
 * @return     true = 高电平，false = 低电平
 */
bool HAL_GPIO_Read(hal_pin_t pin);

#endif /* HAL_GPIO_H */
