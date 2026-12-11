/**
 * @file    sys_mgr.h
 * @brief   应用层：系统管理（初始化编排 + 任务表 + 软件热保护）
 *
 * @details SYS_MGR_Init 是整个应用的总入口：初始化上下文、HAL、各服务与应用模块，
 *          登记任务表。sys_mgr_task 维护系统节拍与软件热保护模型（SR-FLT-006）。
 */
#ifndef SYS_MGR_H
#define SYS_MGR_H

#include "sunroof_context.h"

/**
 * @brief      总初始化：在 Board_Init 之后调用一次；传入 main.c 中的 static g_sys。
 * @details    初始化顺序：上下文 → HAL（时基、GPIO）→ 服务层（驱动先置安全态，再输入、电压）
 *             → 应用层（学习/位置、防夹、电机、运动、电源）→ 热保护模型 → 登记任务表。
 * @param[in,out] sys  全局上下文指针，本模块保存该指针供 SYS_MGR_Run 使用
 */
void SYS_MGR_Init(SunroofSystem_t *sys);

/**
 * @brief   主循环中反复调用。
 * @details 调用任务调度器，分发所有到期任务。
 */
void SYS_MGR_Run(void);

#endif /* SYS_MGR_H */
