/*
 * Copyright 2020-2026 Yuntu Microelectronics Co., Ltd.
 * All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 * 
 * @file etmr_config.c
 * @brief 
 * 
 */


#include <stddef.h>
#include "etmr_config.h"

/*
 * Common
*/

etmr_pwm_sync_t EtmrConfigPwmSync={
    .regSyncFreq=1,
    .regSyncSel=REG_SYNC_WITH_MOD,
    .cntInitSyncSel=CNT_SYNC_WITH_REG,
    .maskOutputSyncSel=CHMASK_SYNC_WITH_REG,
    .regSyncTrigSrc=DISABLE_TRIGGER,
    .cntInitSyncTrigSrc=DISABLE_TRIGGER,
    .maskOutputSyncTrigSrc=DISABLE_TRIGGER,
    .hwTrigFromTmuEnable=false,
    .hwTrigFromCimEnable=false,
    .hwTrigFromPadEnable=false,
};


etmr_trig_config_t EtmrConfigTrigConf={
    .trigSrc=TRIGGER_FROM_MATCHING_EVENT,
    .pwmOutputChannel=0,
    .outputTrigFreq=1,
    .modMatchTrigEnable=false,
    .numOfChannels=0,
    .channelTrigParamConfig=NULL,
};

etmr_user_config_t EtmrConfig={
    .etmrClockSource=eTMR_CLOCK_SOURCE_INTERNALCLK,
    .etmrPrescaler=16,
    .debugMode=false,
    .syncMethod=&EtmrConfigPwmSync,
    .outputTrigConfig=&EtmrConfigTrigConf,
    .isTofIntEnabled=false,
};

etmr_state_t EtmrConfig_State;


/*
 * MC
*/


/*
 * PWM
*/


/*
 * IC
*/










etmr_ic_ch_param_t EtmrIcConfigInputCh[2]={
    {
        .hwChannelId=0,
        .edge=eTMR_DUAL_EDGES,
        .measurementType=eTMR_PERIOD_MEASUREMENT,
        .capHoldEn=false,  
        .filterSampleCounter=0,
        .filterSamplePeriod=0,
        .interruptEnable=true,
        .dmaEnable=false,
        .enableNotification=false,
        .channelsCallbacks=NULL,
        .channelsCallbacksParams=NULL,
    },
    {
        .hwChannelId=1,
        .edge=eTMR_DUAL_EDGES,
        .measurementType=eTMR_PERIOD_MEASUREMENT,
        .capHoldEn=false,  
        .filterSampleCounter=0,
        .filterSamplePeriod=0,
        .interruptEnable=true,
        .dmaEnable=false,
        .enableNotification=false,
        .channelsCallbacks=NULL,
        .channelsCallbacksParams=NULL,
    },
};


etmr_ic_param_t EtmrIcConfig={
    .numChannels=2,
    .countValue=65535,
    .inputChConfig=EtmrIcConfigInputCh,
};


/*
 * OC
*/


/*
 * QD
*/


