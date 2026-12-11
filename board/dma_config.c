/*
 * Copyright 2020-2026 Yuntu Microelectronics Co., Ltd.
 * All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 * 
 * @file dma_config.c
 * @brief 
 * 
 */


#include <stddef.h>
#include "dma_config.h"


/*dma_config0*/


const dma_channel_config_t dma_config0 = {
    .virtChnConfig=0,
    .source=DMA_REQ_ADC0,
    .callback=NULL,
    .callbackParam=NULL,
};


const dma_channel_config_t *const dmaChnConfigArray[NUM_OF_CONFIGURED_DMA_CHANNEL] = {
    &dma_config0,
};

const dma_user_config_t dmaController_InitConfig = {
    .haltOnError = false,
};

dma_chn_state_t dma_config0_State;



dma_chn_state_t *const dmaChnState[NUM_OF_CONFIGURED_DMA_CHANNEL]={
    &dma_config0_State,
};

dma_state_t dmaState;

dma_loop_transfer_config_t dma_transfer_config0LoopConfig = {
    .triggerLoopIterationCount=1,
    .srcOffsetEnable=false,
    .dstOffsetEnable=false,
    .triggerLoopOffset=0,
    .transferLoopChnLinkEnable=false,
    .transferLoopChnLinkNumber=0,
    .triggerLoopChnLinkEnable=false,
    .triggerLoopChnLinkNumber=0,
};

dma_transfer_config_t dma_transfer_config0 = {
    .srcAddr=(uint32_t)0,
    .destAddr=(uint32_t)0,
    .srcOffset=0,
    .destOffset=0,
    .srcTransferSize=DMA_TRANSFER_SIZE_1B,
    .destTransferSize=DMA_TRANSFER_SIZE_1B,
    .srcModulo=DMA_MODULO_OFF,
    .destModulo=DMA_MODULO_OFF,
    .transferLoopByteCount=0,
    .srcLastAddrAdjust=0,
    .destLastAddrAdjust=0,
    .interruptEnable=false,
    .loopTransferConfig=&dma_transfer_config0LoopConfig,
};

