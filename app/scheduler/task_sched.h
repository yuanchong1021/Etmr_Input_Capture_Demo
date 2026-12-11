/**
 * @file    task_sched.h
 * @brief   通用周期任务调度器（裸机协作式，表驱动）——沿用参考工程
 *
 * @details 用一张静态任务表描述"哪个函数、多久跑一次"，主循环反复调用
 *          TASK_SCHED_Run() 即可按各自周期分发。任务按表中顺序分发，因此
 *          把"输入采集 → 仲裁 → 执行"按顺序登记即可保证数据依赖正确。
 *
 *          特点：无动态内存、无中断、任务不可重入；单个任务应短小非阻塞。
 */
#ifndef TASK_SCHED_H
#define TASK_SCHED_H

#include <stdint.h>
#include "sunroof_context.h"

#ifndef TASK_SCHED_MAX
#define TASK_SCHED_MAX   (12U)       /**< 最大任务数 */
#endif

/**
 * @brief   任务函数类型：任务是纯函数，接收全局上下文指针。
 * @param   sys  全局上下文
 */
typedef void (*task_fn_t)(SunroofSystem_t *sys);

/** 一个周期任务的静态描述（可放 const） */
typedef struct {
    task_fn_t   fn;                  /**< 任务函数（传入 sys）        */
    uint16_t    period_ms;           /**< 运行周期，0 = 每次都跑      */
    const char *name;                /**< 便于调试                   */
} task_desc_t;

/**
 * @brief      登记任务表。
 * @details    保存任务表指针与个数，并把所有任务的上次运行时刻置为当前时刻，
 *             即每个任务在登记后一个周期才首次运行。
 * @param[in]  tasks  静态任务数组（调用方保证生命周期）
 * @param[in]  count  任务个数（≤ TASK_SCHED_MAX，超出部分被忽略）
 * @note       依赖 HAL_TICK，须在 HAL_TICK_Init() 之后调用。
 */
void TASK_SCHED_Init(const task_desc_t *tasks, uint8_t count);

/**
 * @brief         主循环中反复调用：把 sys 传给所有到期任务。
 * @param[in,out] sys  全局上下文，原样传给各任务
 */
void TASK_SCHED_Run(SunroofSystem_t *sys);

#endif /* TASK_SCHED_H */
