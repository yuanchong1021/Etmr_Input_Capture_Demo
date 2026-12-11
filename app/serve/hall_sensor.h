/**
 * @file    hall_sensor.h
 * @brief   服务层：Hall 位置计数 / 周期测量 / 堵转与 Hall 故障判定
 *
 * @details - 双 Hall 正交解码：方向由两路相位确定（SR-LRN-301），每个边沿计 1
 *          - 单 Hall 降级（CFG_HALL_DUAL = 0）：仅 HALL_01 边沿计数，方向取驱动方向
 *          - 周期：最近一个完整 Hall 周期（4 个边沿间隔之和），供防夹使用（SR-AP-004）
 *          - 堵转：运行中 CFG_STALL_TIMEOUT_MS 无边沿（SR-LRN-104）
 *          - Hall 故障：一路有边沿另一路长期无边沿，或非法跳变过多（SR-FLT-004）
 */
#ifndef HALL_SENSOR_H
#define HALL_SENSOR_H

#include "sunroof_context.h"

/**
 * @brief         初始化 Hall 计数并启动边沿捕获。
 * @param[in,out] sys       全局上下文；写 sys->hall
 * @param[in]     pos_init  位置初值（Hall 计数，通常来自 NVM）
 * @note          由 pos_learn 在读取 NVM 后调用。
 */
void HALL_SENSOR_Init(SunroofSystem_t *sys, s32 pos_init);

/**
 * @brief         周期任务：拷贝中断数据到 sys->hall，做堵转/故障/稳定判定。
 * @param[in,out] sys  全局上下文
 */
void HALL_SENSOR_Task(SunroofSystem_t *sys);

/**
 * @brief         电机起转时调用：清本次运行的堵转/故障/周期基准，登记驱动方向。
 * @param[in,out] sys  全局上下文
 * @param[in]     dir  本次驱动方向（单 Hall 模式下用于确定计数方向）
 */
void HALL_SENSOR_OnMotorStart(SunroofSystem_t *sys, motion_dir_t dir);

/**
 * @brief   关闭 Hall 捕获（休眠前调用）。
 */
void HALL_SENSOR_Deinit(void);

/**
 * @brief         设置当前位置（原点校正：置 0）。
 * @param[in,out] sys  全局上下文
 * @param[in]     pos  新位置（Hall 计数）
 */
void HALL_SENSOR_SetPos(SunroofSystem_t *sys, s32 pos);

#endif /* HALL_SENSOR_H */
