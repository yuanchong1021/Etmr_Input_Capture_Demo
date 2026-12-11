/**
 * @file    hal_hall.c
 * @brief   HAL 层：Hall 边沿捕获实现（eTMR0 寄存器级中断处理）
 *
 * @details SDK 的 eTMR0_CH_0_7_IRQHandler 只做"三沿测周期"的测量，不提供逐沿回调，
 *          这里用 INT_SYS_InstallHandler 安装自己的处理函数（向量表在 RAM，可安装）：
 *            1. 读 STS 取 CH0F/CH1F，写 1 清除
 *            2. 读 CH[n].CVAL 得到边沿时间戳（eTMR0 1MHz 计数，MOD = 65535）
 *            3. 读 IOSTS 得到两路通道当前输入电平
 *            4. 调用回调
 */

/* ========================================================================== */
/* 头文件                                                                      */
/* ========================================================================== */
#include "hal_hall.h"
#include "cfg_board.h"
#include "etmr_config.h"
#include "interrupt_manager.h"

/* ========================================================================== */
/* 模块内变量                                                                  */
/* ========================================================================== */
/** 上层注册的边沿回调（HAL_HALL_Init 写，中断读） */
static hal_hall_cb_t s_cb;

/* ========================================================================== */
/* 内部函数                                                                    */
/* ========================================================================== */

/**
 * @brief   读取两路 Hall 通道当前输入电平。
 * @details eTMR 的 IOSTS 寄存器每个通道占 1 bit（CHnIO），按通道号右移后
 *          与 CH0IO 掩码相与即可得到该通道电平。
 * @return  bit0 = HALL_01 电平，bit1 = HALL_02 电平
 */
static u8 read_levels(void)
{
    u32 io = eTMR0->IOSTS;  /* 各通道输入电平状态 */
    u8  lv = 0U;            /* 组合后的电平值 */

    if (((io >> BOARD_HALL_CH_1) & eTMR_IOSTS_CH0IO_MASK) != 0U) { lv |= 0x01U; }
    if (((io >> BOARD_HALL_CH_2) & eTMR_IOSTS_CH0IO_MASK) != 0U) { lv |= 0x02U; }
    return lv;
}

/**
 * @brief   eTMR0 通道中断服务函数（Hall 边沿）。
 * @details 同一次中断可能两个通道都置位（两路边沿相距很近），按 CH1 → CH2 顺序
 *          依次上报，两次上报使用同一份电平快照。
 * @note    中断上下文；通过 INT_SYS_InstallHandler 安装到 BOARD_HALL_IRQ。
 */
static void HAL_HALL_Isr(void)
{
    u32 sts  = eTMR0->STS;                                          /* 状态寄存器快照 */
    u32 m1   = (1UL << BOARD_HALL_CH_1) << eTMR_STS_CH0F_SHIFT;     /* HALL_01 通道标志掩码 */
    u32 m2   = (1UL << BOARD_HALL_CH_2) << eTMR_STS_CH0F_SHIFT;     /* HALL_02 通道标志掩码 */
    u8  lv;                                                         /* 两路电平 */

    /* 先清标志再读值，处理期间的新边沿会再次置位，不丢 */
    eTMR0->STS = sts & (m1 | m2);
    lv = read_levels();

    /* HALL_01 边沿：读该通道捕获值作为时间戳并上报 */
    if ((sts & m1) != 0U)
    {
        u16 t = (u16)eTMR0->CH[BOARD_HALL_CH_1].CVAL;
        if (s_cb != NULL) { s_cb(0U, t, lv); }
    }
    /* HALL_02 边沿 */
    if ((sts & m2) != 0U)
    {
        u16 t = (u16)eTMR0->CH[BOARD_HALL_CH_2].CVAL;
        if (s_cb != NULL) { s_cb(1U, t, lv); }
    }
}

/* ========================================================================== */
/* 对外接口                                                                    */
/* ========================================================================== */

/**
 * @brief      安装中断并启动 eTMR0 计数。
 * @param[in]  cb  边沿回调（中断上下文调用）
 */
void HAL_HALL_Init(hal_hall_cb_t cb)
{
    s_cb = cb;
    /* 清除两路通道的历史标志，避免使能中断后立即进入一次伪中断 */
    eTMR0->STS = ((1UL << BOARD_HALL_CH_1) | (1UL << BOARD_HALL_CH_2)) << eTMR_STS_CH0F_SHIFT;
    /* 安装自定义中断处理函数，替代 SDK 默认的测量型 ISR */
    INT_SYS_InstallHandler(BOARD_HALL_IRQ, HAL_HALL_Isr, (isr_t *)0);
    /* 使能两路通道中断 */
    eTMR_DRV_EnableChnInt(BOARD_ETMR_INSTANCE, BOARD_HALL_CH_1);
    eTMR_DRV_EnableChnInt(BOARD_ETMR_INSTANCE, BOARD_HALL_CH_2);
    /* 使能 NVIC 中断并启动计数器 */
    INT_SYS_EnableIRQ(BOARD_HALL_IRQ);
    eTMR_DRV_Enable(BOARD_ETMR_INSTANCE);
}

/**
 * @brief   读两路 Hall 当前电平。
 * @return  bit0 = HALL_01，bit1 = HALL_02
 */
u8 HAL_HALL_ReadLevels(void)
{
    return read_levels();
}

/**
 * @brief   关闭 Hall 捕获（休眠前调用）。
 * @details 依次关闭 NVIC 中断、通道中断，最后停止计数器。
 */
void HAL_HALL_Stop(void)
{
    INT_SYS_DisableIRQ(BOARD_HALL_IRQ);
    eTMR_DRV_DisableChnInt(BOARD_ETMR_INSTANCE, BOARD_HALL_CH_1);
    eTMR_DRV_DisableChnInt(BOARD_ETMR_INSTANCE, BOARD_HALL_CH_2);
    eTMR_DRV_Disable(BOARD_ETMR_INSTANCE);
}
