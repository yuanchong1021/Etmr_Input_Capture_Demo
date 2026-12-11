/**
 * @file    hal_pwm.c
 * @brief   HAL 层：H 桥 PWM 输出实现
 *
 * @details MPWM 各通道为独立计数器，装载方式为软件触发（MPWM_RELOAD_ON_SW_TRIG），
 *          改占空比后需 SetLdok + SetSoftwareTrigger 才生效。
 */

/* ========================================================================== */
/* 头文件                                                                      */
/* ========================================================================== */
#include "hal_pwm.h"
#include "cfg_board.h"
#include "mpwm_config.h"

/* ========================================================================== */
/* 模块内变量                                                                  */
/* ========================================================================== */
/** 逻辑通道 → MPWM 硬件通道号映射表（下标为 hal_pwm_ch_t） */
static const u8 s_hw_ch[HAL_PWM_COUNT] = { BOARD_PWM_CH_A, BOARD_PWM_CH_B };

/* ========================================================================== */
/* 内部函数                                                                    */
/* ========================================================================== */

/**
 * @brief      千分比占空比 → SDK 占空比码值。
 * @details    SDK 以 BOARD_PWM_DUTY_FULL_CODE（0x8000）表示 100%，线性换算；
 *             ≥1000‰ 直接返回满码值，避免舍入误差导致达不到恒高。
 * @param[in]  duty_pm  占空比（千分比）
 * @return     SDK 占空比码值（0 ~ BOARD_PWM_DUTY_FULL_CODE）
 */
static u16 pm_to_code(u16 duty_pm)
{
    if (duty_pm >= 1000U)
    {
        return (u16)BOARD_PWM_DUTY_FULL_CODE;
    }
    /* 先转 u32 再乘，防止 16 位溢出 */
    return (u16)(((u32)duty_pm * BOARD_PWM_DUTY_FULL_CODE) / 1000U);
}

/* ========================================================================== */
/* 对外接口                                                                    */
/* ========================================================================== */

/**
 * @brief      设置某通道占空比并立即生效。
 * @details    更新占空比寄存器 → 置该通道 LDOK → 软件触发装载。
 * @param[in]  ch       逻辑通道（越界忽略）
 * @param[in]  duty_pm  占空比（千分比）
 */
void HAL_PWM_SetDuty(hal_pwm_ch_t ch, u16 duty_pm)
{
    u8 hw;  /* 硬件通道号 */

    if (ch >= HAL_PWM_COUNT)
    {
        return;
    }
    hw = s_hw_ch[ch];
    /* 写新占空比（缓冲寄存器） */
    (void)MPWM_DRV_UpdateChannelDutyCycle(BOARD_MPWM_INSTANCE, hw, pm_to_code(duty_pm));
    /* 置装载使能 */
    MPWM_DRV_SetLdok(BOARD_MPWM_INSTANCE, (u16)(1U << hw));
    /* 软件触发，缓冲值装入工作寄存器 */
    (void)MPWM_DRV_SetSoftwareTrigger(BOARD_MPWM_INSTANCE, (u16)(1U << hw));
}

/**
 * @brief   启动两路 PWM 计数器，并把占空比清零（两相输出低）。
 */
void HAL_PWM_Init(void)
{
    u16 mask = (u16)((1U << BOARD_PWM_CH_A) | (1U << BOARD_PWM_CH_B));    /* 两路通道掩码 */

    (void)MPWM_DRV_EnableCounter(BOARD_MPWM_INSTANCE, mask);
    HAL_PWM_SetDuty(HAL_PWM_A, 0U);
    HAL_PWM_SetDuty(HAL_PWM_B, 0U);
}

/**
 * @brief   占空比清零后停止两路计数器（休眠前调用）。
 * @note    先清零再停计数，保证计数器停止时输出处于低电平。
 */
void HAL_PWM_Stop(void)
{
    u16 mask = (u16)((1U << BOARD_PWM_CH_A) | (1U << BOARD_PWM_CH_B));    /* 两路通道掩码 */

    HAL_PWM_SetDuty(HAL_PWM_A, 0U);
    HAL_PWM_SetDuty(HAL_PWM_B, 0U);
    (void)MPWM_DRV_DisableCounter(BOARD_MPWM_INSTANCE, mask);
}
