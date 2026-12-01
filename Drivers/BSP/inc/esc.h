#include "bsp_config.h"

#ifdef ESC_API_EN
#ifndef ESC_H
#define ESC_H

#include "stm32f1xx.h"                  // Device header
#include "stm32f1xx_hal.h"
#include "NSCP.h"

#define LOW_STAB_PRD 238 // 10ms
#define ESC_PRD 42 //42us
#define ESC_INI_PWM_PRD 5 // 5~8us
#define ESC_NSCP_ONE_PRD 4 //2us
#define ESC_NSCP_PRD 5 //2.5us
#define ESC_NSCP_SAMP_PRD 2//1us
#define ESC_NSCP_SDA_PIN GPIO_PIN_1 //sda line
#define ESC_FB_PRED_PRESCALER 3600 //50us
#define ESC_FB_PRED_MAX_WAIT 0xFFFF //3s maybe
#define ESC_FB_BOUND 60 //the latest loops that start feedback sys
#define ESC_FB_STAB_BOUND 30 //the latest loops that start feedback sys
#define ESC_FB_LOW_PRED_BOUND 200 //200 ticks means 10ms
#define THROTTLE_UP_BOUND 36 //ESC_PRD - ESC_INI_PWM_PRD - 1
#define THROTTLE_LOW_BOUND 5 //ESC_INI_PWM_PRD
#define advance_val 20 //advance value 

typedef enum {
	ESC_STATUS_ON = 0,
	ESC_STATUS_IDLE,
	ESC_STATIS_LOW_TRANS,
	ESC_STATUS_LOW_STAB,
	ESC_STATUS_TRANS
} ESC_Status;

typedef enum {
	ESC_ERR_NERR,
} ESC_ERROR;

typedef struct {
	uint32_t arr_value;
	uint32_t ccr_value;
} Sample_PeriodTyepDef;

typedef struct {
	EXTI_HandleTypeDef handle;
	EXTI_ConfigTypeDef handle_conf;
	GPIO_InitTypeDef fb_gpio;
} FB_ExtiTypedef;

//inner instruction
typedef struct {
	//nscp config
	DMA_HandleTypeDef nscp_dma_han;
	TIM_HandleTypeDef nscp_pwm_conf;
	GPIO_InitTypeDef nscp_gpio_conf;
	//output config
	TIM_SlaveConfigTypeDef nscp_slav_conf;
	TIM_HandleTypeDef out_tim_conf;
	DMA_HandleTypeDef out_dma_conf;
	TIM_OC_InitTypeDef out_pwm_config;
	//feedback sysetm config
	DMA_HandleTypeDef fb_six_trans_conf;
	TIM_HandleTypeDef fb_pred_timer_conf;
	DMA_HandleTypeDef fb_opm_dma_conf;
	TIM_HandleTypeDef fb_timer_pulse_conf;
	Sample_PeriodTyepDef fb_sample_prd;
	FB_ExtiTypedef fb_channel1;
	FB_ExtiTypedef fb_channel2;
	FB_ExtiTypedef fb_channel3;
	
} ESC_ConfigTypeDef;

//inner func
void HAL_ECS_DMAPeriodElapsedCplt(struct __DMA_HandleTypeDef * hdma);
HAL_StatusTypeDef HAL_ECS_TIM_Base_Start_DMA(TIM_HandleTypeDef *htim, const uint32_t *pData, uint16_t Length);
HAL_StatusTypeDef HAL_ECS_TIM_Base_Stop_DMA(TIM_HandleTypeDef *htim);
//esc app enterance.
ESC_ERROR ESC_APP_Main();


#ifdef ESC_INNER_DEBUG_API_OPEN
//ESC inner algo func.
//WARNING!!!:Unless you know what you are doing, or you should not call these functions.
//The wrong calling orders may cause circuit or motor Irreversible damage!!!
void ESC_APP_On();
void ESC_APP_Init();
void ESC_APP_Trans_To_Ready();
uint16_t ESC_Get_Data_From_NSCP();
#endif

#ifdef ESC_DEBUG_MODE
ESC_ERROR ESC_TRANS_LOW_STAB_Check_func();
#endif

#endif
#endif