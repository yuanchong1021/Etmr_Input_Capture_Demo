/**
 * @file    hal_adc.c
 * @brief   HAL 层：ADC 单次采样实现
 *
 * @details adc_config0 改为 ADC_CONV_STEP（每次软件触发转换一个通道），
 *          由 5 ms 任务调用一次，轮询 EOC 标志读取 FIFO。
 *          不使用中断和 DMA，保证实现简单、时序确定。
 */

/* ========================================================================== */
/* 头文件                                                                      */
/* ========================================================================== */
#include "hal_adc.h"
#include "cfg_board.h"
#include "adc_config.h"

/* ========================================================================== */
/* 宏定义                                                                      */
/* ========================================================================== */
/** 轮询 EOC 的最大循环次数：48MHz 下约 100us，而一次转换约 3us，留足余量 */
#define ADC_POLL_LOOPS      (2000U)     /* 轮询上限：48MHz 下约 100us，转换约 3us */

/* ========================================================================== */
/* 对外接口                                                                    */
/* ========================================================================== */

/**
 * @brief   初始化 ADC0。
 * @details 1. 用 SDK 生成的 adc_config0 配置转换器；
 *          2. 使能 ADC 模块。
 *          配置函数的返回值忽略：配置参数为静态常量，失败只可能是工程配置错误，
 *          后续读取会以超时形式体现，由 vbat_sense 判为电压无效。
 */
void HAL_ADC_Init(void)
{
    (void)ADC_DRV_ConfigConverter(BOARD_ADC_INSTANCE, &adc_config0);
    ADC_DRV_Enable(BOARD_ADC_INSTANCE);
}

/**
 * @brief      启动一次转换并轮询等待结果。
 * @param[out] raw  转换结果，12 bit 原始值（0 ~ 4095）
 * @retval     RET_OK       转换成功
 * @retval     RET_TIMEOUT  超过 ADC_POLL_LOOPS 次轮询仍未完成
 */
ret_t HAL_ADC_ReadVbatRaw(u16 *raw)
{
    u32 n = 0U;     /* 轮询计数 */

    /* 清除可能残留的转换完成标志，确保本次读到的是新结果 */
    ADC_DRV_ClearEocFlagCmd(BOARD_ADC_INSTANCE);
    /* 软件触发一次转换 */
    ADC_DRV_Start(BOARD_ADC_INSTANCE);
    /* 轮询等待转换完成，带超时保护 */
    while (!ADC_DRV_GetEndOfConversionFlag(BOARD_ADC_INSTANCE))
    {
        if (++n >= ADC_POLL_LOOPS)
        {
            /* 超时：停止转换，避免 ADC 处于未知状态 */
            ADC_DRV_Stop(BOARD_ADC_INSTANCE);
            return RET_TIMEOUT;
        }
    }
    /* 读 FIFO，仅保留低 12 bit 有效数据 */
    *raw = (u16)(ADC_DRV_ReadFIFO(BOARD_ADC_INSTANCE) & 0x0FFFU);
    /* 读完后清标志，为下次转换做准备 */
    ADC_DRV_ClearEocFlagCmd(BOARD_ADC_INSTANCE);
    return RET_OK;
}

/**
 * @brief   关闭 ADC（休眠前调用）。
 */
void HAL_ADC_Deinit(void)
{
    ADC_DRV_Disable(BOARD_ADC_INSTANCE);
}
