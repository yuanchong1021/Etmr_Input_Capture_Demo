/**
 * @file    hal_adc.h
 * @brief   HAL 层：ADC 单次采样（电源电压 24V_AD = ADC0_SE4）
 *
 * @details 本模块只封装一件事：对电源电压采样通道（ADC0_SE4，网络名 24V_AD）
 *          做一次软件触发的单通道转换并取回 12 bit 原始值。
 *          - 换算成 mV、滤波、越限判定都在服务层 vbat_sense 中完成；
 *          - 转换配置来自 SDK 生成的 adc_config0（软件触发、单步、单通道 SE4）；
 *          - 采用轮询方式等待转换完成，不使用 ADC 中断。
 *
 * @note    调用时序：HAL_ADC_Init() → 周期调用 HAL_ADC_ReadVbatRaw() → 休眠前 HAL_ADC_Deinit()。
 */
#ifndef HAL_ADC_H
#define HAL_ADC_H

#include "types.h"

/**
 * @brief   初始化 ADC0。
 * @details 按 adc_config0 配置转换器（软件触发、单步转换、单通道 SE4）并使能 ADC。
 * @note    需在 Board_Init（时钟、引脚复用已配置）之后调用。
 */
void HAL_ADC_Init(void);

/**
 * @brief      启动一次转换并轮询等待结果。
 * @details    清 EOC 标志 → 软件触发 → 轮询 EOC → 读 FIFO（取低 12 bit）→ 清 EOC。
 *             轮询上限约 100 us（典型转换时间约 3 us），超时则停止转换并返回错误。
 * @param[out] raw  转换结果，12 bit 原始值（0 ~ 4095）；超时时不修改
 * @return     操作结果
 * @retval     RET_OK       转换成功，*raw 有效
 * @retval     RET_TIMEOUT  等待转换完成超时
 * @note       阻塞调用，仅可在任务上下文中使用（由 5 ms 任务调用）。
 */
ret_t HAL_ADC_ReadVbatRaw(u16 *raw);

/**
 * @brief   关闭 ADC。
 * @details 禁用 ADC0，降低休眠电流。
 * @note    休眠前调用；唤醒后经软复位重新走 HAL_ADC_Init()。
 */
void HAL_ADC_Deinit(void);

#endif /* HAL_ADC_H */
