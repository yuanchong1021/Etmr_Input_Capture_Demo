/**
 * @file    task_sched.c
 * @brief   通用周期任务调度器实现——沿用参考工程
 *
 * @details 到期判定用 HAL_TICK 的毫秒时基，差值比较对 32 位回绕安全。
 *          每次运行后 last += period（而非 last = now），周期不随分发抖动累积漂移；
 *          若某任务严重滞后（落后超过一个周期），把基准拉回当前时刻，避免追赶风暴。
 */

/* ========================================================================== */
/* 头文件                                                                      */
/* ========================================================================== */
#include "task_sched.h"
#include <stddef.h>
#include "hal_tick.h"

/* ========================================================================== */
/* 模块内变量                                                                  */
/* ========================================================================== */
static const task_desc_t *s_tasks;                  /* 已登记的任务表 */
static uint8_t            s_count;                  /* 有效任务个数 */
static uint32_t           s_last[TASK_SCHED_MAX];   /* 各任务上次运行的基准时刻（ms） */

/* ========================================================================== */
/* 对外接口                                                                    */
/* ========================================================================== */

/**
 * @brief      登记任务表并初始化各任务基准时刻。
 * @param[in]  tasks  静态任务数组
 * @param[in]  count  任务个数（超过 TASK_SCHED_MAX 时截断）
 */
void TASK_SCHED_Init(const task_desc_t *tasks, uint8_t count)
{
    uint8_t  i;
    uint32_t now = HAL_TICK_GetMs();    /* 当前时刻，作为所有任务的起始基准 */

    /* 超出容量的任务被丢弃，防止 s_last 越界 */
    if (count > TASK_SCHED_MAX)
    {
        count = TASK_SCHED_MAX;
    }
    s_tasks = tasks;
    s_count = count;
    for (i = 0U; i < count; i++)
    {
        s_last[i] = now;
    }
}

/**
 * @brief         分发所有到期任务。
 * @details       按任务表顺序遍历：
 *                - fn 为空：跳过；
 *                - period_ms 为 0：每次调用都运行；
 *                - 否则距上次基准 ≥ period_ms 时运行，基准按周期步进。
 * @param[in,out] sys  全局上下文
 */
void TASK_SCHED_Run(SunroofSystem_t *sys)
{
    uint8_t  i;
    uint32_t now = HAL_TICK_GetMs();    /* 本轮统一使用同一个时刻判定 */

    for (i = 0U; i < s_count; i++)
    {
        const task_desc_t *t = &s_tasks[i];

        /* 空任务项：跳过 */
        if (t->fn == NULL)
        {
            continue;
        }
        /* 周期为 0：每轮都运行 */
        if (t->period_ms == 0U)
        {
            t->fn(sys);                              /* 每次都跑 */
            continue;
        }
        /* 到期判定（无符号差值，回绕安全） */
        if ((uint32_t)(now - s_last[i]) >= t->period_ms)
        {
            /* 基准按周期步进，避免分发抖动累积成周期漂移 */
            s_last[i] += t->period_ms;
            /* 落后超过一个周期：拉回基准，防止补跑风暴 */
            if ((uint32_t)(now - s_last[i]) >= t->period_ms)
            {
                s_last[i] = now;
            }
            t->fn(sys);
        }
    }
}
