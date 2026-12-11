/**
 * @file    hal_tick.c
 * @brief   HAL 层：系统时基实现
 *
 * @details 所有时间比较都用"当前值 − 起点"的差值，32 位回绕安全。
 */

/* ========================================================================== */
/* 头文件                                                                      */
/* ========================================================================== */
#include "hal_tick.h"
#include "cfg_board.h"
#include "lptmr_config.h"
#include "interrupt_manager.h"

/* ========================================================================== */
/* 模块内变量                                                                  */
/* ========================================================================== */
static volatile u32 s_ms;      /* 自上电以来的毫秒数（中断写，任务读，32 位读写原子） */

/* ========================================================================== */
/* 内部函数                                                                    */
/* ========================================================================== */

/**
 * @brief   LPTMR0 比较中断服务函数（1 ms 时基）。
 * @details 清比较标志并累加毫秒计数。
 * @note    中断上下文。
 */
static void HAL_TICK_LptmrIsr(void)
{
    lpTMR_DRV_ClearCompareFlag(BOARD_LPTMR_INSTANCE);
    s_ms++;
}

/* ========================================================================== */
/* 对外接口                                                                    */
/* ========================================================================== */

/**
 * @brief   初始化并启动 1 ms 时基。
 * @details 清零计数 → 按 LPTMR_Config 初始化（暂不启动）→ 安装并使能中断 → 启动计数。
 */
void HAL_TICK_Init(void)
{
    s_ms = 0U;
    lpTMR_DRV_Init(BOARD_LPTMR_INSTANCE, &LPTMR_Config, false);
    INT_SYS_InstallHandler(lpTMR0_IRQn, HAL_TICK_LptmrIsr, (isr_t *)0);
    INT_SYS_EnableIRQ(lpTMR0_IRQn);
    lpTMR_DRV_StartCounter(BOARD_LPTMR_INSTANCE);
}

/**
 * @brief   停止时基（休眠前调用）。
 * @details 关中断 → 停计数 → 清残留比较标志，防止唤醒后立即进入一次中断。
 */
void HAL_TICK_Stop(void)
{
    INT_SYS_DisableIRQ(lpTMR0_IRQn);
    lpTMR_DRV_StopCounter(BOARD_LPTMR_INSTANCE);
    lpTMR_DRV_ClearCompareFlag(BOARD_LPTMR_INSTANCE);
}

/**
 * @brief   获取当前毫秒计数。
 * @return  自上电以来的毫秒数
 */
u32 HAL_TICK_GetMs(void)
{
    return s_ms;
}

/**
 * @brief      计算自 start 起经过的毫秒数。
 * @param[in]  start  起点时刻
 * @return     经过的毫秒数（无符号减法，回绕安全）
 */
u32 HAL_TICK_ElapsedMs(u32 start)
{
    return (u32)(s_ms - start);
}

/**
 * @brief      阻塞毫秒延时（依赖时基中断）。
 * @param[in]  ms  延时毫秒数
 */
void HAL_TICK_DelayMs(u32 ms)
{
    u32 start = s_ms;   /* 延时起点 */
    while (HAL_TICK_ElapsedMs(start) < ms)
    {
        /* 忙等，依赖 LPTMR 中断推进 */
    }
}

/**
 * @brief      阻塞微秒延时（空循环，不依赖中断）。
 * @param[in]  us  延时微秒数
 */
void HAL_TICK_DelayUs(u32 us)
{
    /* 每次循环约 4 个时钟周期，延时只会偏长；每微秒循环数下限 1 */
    u32 per_us = SystemCoreClock / 4000000U;    /* 每微秒需要的循环次数 */
    volatile u32 loops;                         /* volatile 防止编译器优化掉空循环 */

    if (per_us == 0U)
    {
        per_us = 1U;
    }
    loops = us * per_us;
    while (loops > 0U)
    {
        loops--;
    }
}
