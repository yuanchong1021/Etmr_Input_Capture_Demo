/* USER CODE BEGIN Header */
/*
 *  Copyright 2020-2026 Yuntu Microelectronics Co., Ltd.
 *  All rights reserved.
 *
 *  SPDX-License-Identifier: BSD-3-Clause
 *
 * @file main.c
 * @brief 天窗电机控制器主程序
 *        MCU = YTM32B1LE15H0MFMR，功率级 = MPQ6528 + 4×N-MOSFET H 桥，双 Hall 位置反馈。
 *        五层分层：应用 / 公共 / 服务 / HAL / 驱动（沿用参考工程架构）。
 *        全系统唯一上下文 g_sys 定义在本文件（static），经 SYS_MGR_Init 下传指针。
 *
 *   程序流程：
 *        上电 → Board_Init（SDK 外设初始化）→ SYS_MGR_Init（应用初始化、登记任务表）
 *        → 主循环反复调用 SYS_MGR_Run（协作式调度，按周期分发各任务）。
 *        休眠在 pwr_mgr 任务内部完成，IGN 唤醒后软复位，重新从上电流程开始。
 *
 *   注意：本文件由 YT 工具生成，自定义内容务必写在 USER CODE 注释对之间；
 *        注释对之外（含 Board_Init 实现）会在工具重新生成时被覆盖。
 *        Board_Init 保持 board 工程原样（时钟、引脚、eTMR 输入捕获、MPWM、打印、ECC），
 *        LPTMR / ADC / Flash 的初始化在 HAL 层各模块的 Init 中完成。
 */
/* USER CODE END Header */
#include "sdk_project_config.h"
/* Includes ------------------------------------------------------------------*/
/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "sunroof_context.h"    /* 全局上下文类型 SunroofSystem_t */
#include "sys_mgr.h"            /* 应用总入口 SYS_MGR_Init / SYS_MGR_Run */
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */
/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */
/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
/* USER CODE BEGIN PV */
/* 全系统运行时唯一数据结构：各层不引用全局，统一经 SYS_MGR_Init 下传指针 */
static SunroofSystem_t g_sys;
/* USER CODE END PV */

/* Private function declare --------------------------------------------------*/
/* USER CODE BEGIN PFDC */
/**
 * @brief   板级外设初始化（工具生成，保持 board 工程原样）。
 * @details 依次初始化：时钟 → 引脚复用 → eTMR0 及输入捕获（Hall）→ MPWM0（H 桥 PWM）
 *          → 调试打印 → Flash ECC 故障检测。
 *          时钟配置失败时执行软件复位。
 * @note    LPTMR（时基）、ADC、Flash 驱动不在此初始化，由 HAL 层各模块的 Init 完成。
 */
/* USER CODE END PFDC */
static void Board_Init(void);

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
/* USER CODE END 0 */


/**
 * @brief  The application entry point.
 * @retval int
 */
int main(void)
{
    /* USER CODE BEGIN 1 */
    /* USER CODE END 1 */ 
    Board_Init();
    /* USER CODE BEGIN 2 */
    /* 应用总入口：初始化上下文 / HAL / 服务 / 应用 + 登记任务表 */
    SYS_MGR_Init(&g_sys);
    /* USER CODE END 2 */

    /* Infinite loop */
    /* USER CODE BEGIN WHILE */
    while (1)
    {
        /* USER CODE END WHILE */
        /* USER CODE BEGIN 3 */
        /* 协作式调度：分发所有到期的周期任务 */
        SYS_MGR_Run();
    }
    /* USER CODE END 3 */
}

static void Board_Init(void)
{
    CLOCK_SYS_Init(g_clockManConfigsArr,CLOCK_MANAGER_CONFIG_CNT,g_clockManCallbacksArr,CLOCK_MANAGER_CALLBACK_CNT);
    if(STATUS_SUCCESS != CLOCK_SYS_UpdateConfiguration(CLOCK_MANAGER_ACTIVE_INDEX,CLOCK_MANAGER_POLICY_AGREEMENT))
    {
        /* USER CODE BEGIN ERROR_HANDLER 1 */
        /* 时钟切换失败：软件复位重试 */
        SystemSoftwareReset();
        /* USER CODE END ERROR_HANDLER 1 */
    }
    PINS_DRV_Init(NUM_OF_CONFIGURED_PINS0,g_pin_mux_InitConfigArr0);
    eTMR_DRV_Init(0,&EtmrConfig,&EtmrConfig_State);
    eTMR_DRV_InitInputCapture(0,&EtmrIcConfig);
    MPWM_DRV_Init(0,&MPWM_State0);
    MPWM_DRV_SetClkSrc(0,MPWM_BUS_CLOCK);
    MPWM_DRV_InitPwm(0,&MpwmPwmConfig);
}

/* USER CODE BEGIN 4 */
/* USER CODE END 4 */
