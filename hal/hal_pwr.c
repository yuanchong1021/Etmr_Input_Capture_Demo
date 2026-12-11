/**
 * @file    hal_pwr.c
 * @brief   HAL 层：MCU 低功耗实现
 *
 * @details 唤醒源只有 IGN（SR-PWR-104：按键不唤醒）。
 *          BOARD_SLEEP_DEEP = 0：普通 Sleep（WFI），可靠；= 1：DeepSleep，需台架验证 GPIO 唤醒。
 *          唤醒后不做"恢复现场"，直接 SystemSoftwareReset()，由正常上电流程读取 NVM 恢复，
 *          避免外设重新初始化遗漏。
 */

/* ========================================================================== */
/* 头文件                                                                      */
/* ========================================================================== */
#include "hal_pwr.h"
#include "hal_gpio.h"
#include "hal_tick.h"
#include "cfg_board.h"
#include "pins_driver.h"
#include "interrupt_manager.h"

/* ========================================================================== */
/* 模块内变量                                                                  */
/* ========================================================================== */
/** IGN 有效沿中断已发生（中断写，休眠循环清除；仅作标记，主判据为电平确认） */
static volatile bool s_ign_edge;

/* ========================================================================== */
/* 内部函数                                                                    */
/* ========================================================================== */

/**
 * @brief   IGN 引脚中断服务函数（休眠唤醒用）。
 * @details 清端口中断标志并置唤醒标记；真正的唤醒判定在 WFI 之后的主流程完成。
 * @note    中断上下文。
 */
static void HAL_PWR_IgnIsr(void)
{
    PINS_DRV_ClearPortIntFlagCmd(BOARD_IGN_PORT);
    s_ign_edge = true;
}

/**
 * @brief   读 IGN 当前是否处于有效（IGN-ON）电平。
 * @details 按 BOARD_IGN_ACTIVE_LEVEL 做有效电平归一化。
 * @return  true = IGN-ON，false = IGN-OFF
 */
static bool ign_active(void)
{
    bool lvl = HAL_GPIO_Read(HPIN_IGN);     /* 引脚原始电平 */
#if (BOARD_IGN_ACTIVE_LEVEL == 0U)
    return !lvl;                            /* 低有效：取反 */
#else
    return lvl;                             /* 高有效：直接返回 */
#endif
}

/**
 * @brief   IGN 有效电平确认（软件滤波）。
 * @details 每 1 ms 采样一次，连续 20 次均有效才认为是真正的 IGN-ON，
 *          用于滤除线束干扰造成的瞬时唤醒。由于 LPTMR 时基已停，延时使用空循环。
 * @return  true = 确认有效；false = 期间出现无效电平（视为抖动）
 */
static bool ign_confirm(void)
{
    u8 i;   /* 采样次数 */
    for (i = 0U; i < 20U; i++)
    {
        HAL_TICK_DelayUs(1000U);
        if (!ign_active())
        {
            return false;
        }
    }
    return true;
}

/* ========================================================================== */
/* 对外接口                                                                    */
/* ========================================================================== */

/**
 * @brief   进入休眠，IGN 有效并确认后软复位（不返回）。
 */
void HAL_PWR_EnterSleep(void)
{
    /* 配置期间关全局中断，避免配置到一半被打断 */
    INT_SYS_DisableIRQGlobal();

    /* 1) 停系统时基 */
    HAL_TICK_Stop();

    /* 2) IGN 引脚配置为有效沿中断，作为唯一唤醒源 */
#if (BOARD_IGN_ACTIVE_LEVEL == 0U)
    PINS_DRV_SetPinIntSel(BOARD_IGN_PORT, BOARD_IGN_PIN, PCTRL_INT_FALLING_EDGE);
#else
    PINS_DRV_SetPinIntSel(BOARD_IGN_PORT, BOARD_IGN_PIN, PCTRL_INT_RISING_EDGE);
#endif
    /* 清历史标志 / 挂起，安装中断处理函数并使能 */
    PINS_DRV_ClearPortIntFlagCmd(BOARD_IGN_PORT);
    INT_SYS_InstallHandler(BOARD_IGN_IRQ, HAL_PWR_IgnIsr, (isr_t *)0);
    INT_SYS_ClearPending(BOARD_IGN_IRQ);
    INT_SYS_EnableIRQ(BOARD_IGN_IRQ);
    s_ign_edge = false;

    /* 按配置选择 DeepSleep 或普通 Sleep（SCB->SCR.SLEEPDEEP） */
#if (BOARD_SLEEP_DEEP != 0U)
    SCB->SCR |= SCB_SCR_SLEEPDEEP_Msk;
#else
    SCB->SCR &= ~SCB_SCR_SLEEPDEEP_Msk;
#endif

    /* 重新打开全局中断，否则 IGN 中断无法唤醒内核 */
    INT_SYS_EnableIRQGlobal();

    for (;;)
    {
        /* 进入前若 IGN 已经有效（竞争窗口），直接走唤醒 */
        if (!ign_active())
        {
            __DSB();    /* 确保之前的存储器访问完成再休眠 */
            __WFI();    /* 等待中断：内核停钟，直到 IGN 中断唤醒 */
        }
        /* 被唤醒（或 IGN 已有效）：确认电平，抖动则继续睡 */
        if (ign_active() && ign_confirm())
        {
            break;
        }
        s_ign_edge = false;
    }

    /* 恢复：清 SLEEPDEEP，关闭 IGN 唤醒中断 */
    SCB->SCR &= ~SCB_SCR_SLEEPDEEP_Msk;
    INT_SYS_DisableIRQ(BOARD_IGN_IRQ);
    PINS_DRV_SetPinIntSel(BOARD_IGN_PORT, BOARD_IGN_PIN, PCTRL_DMA_INT_DISABLED);

    /* 3) 软复位：完整重新初始化 */
    SystemSoftwareReset();
    for (;;) { }    /* 等待复位生效，不会执行到此之后 */
}
