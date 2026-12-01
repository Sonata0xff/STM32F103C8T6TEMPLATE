#include "esc.h"
#ifdef ESC_API_EN
//control variable
NSCP_ConfigTypeDef recv_handle;
//esc_status is 32 bits or smaller, so the STM32 hardware guarantees atomic access.But this feature only guarantees single read/write atomic for now.
volatile ESC_Status esc_status = ESC_STATUS_ON;
ESC_ConfigTypeDef esc_config;
//pwm_high_prd is 32 bits or smaller, so the STM32 hardware guarantees atomic access.But this feature only guarantees single read/write atomic for now.
volatile uint16_t pwm_high_prd = ESC_INI_PWM_PRD;//sys change, sys read, default is 8us of 42us
volatile uint16_t throttle_tmp = 0;
//---------------private func--------------
//nscp init func
void ESC_NSCP_Init()
{
	__HAL_RCC_DMA1_CLK_ENABLE();
	__HAL_RCC_TIM2_CLK_ENABLE();
	__HAL_RCC_GPIOA_CLK_ENABLE();
}
void HAL_TIM_OC_MspInit(TIM_HandleTypeDef *htim)
{
	__HAL_RCC_TIM1_CLK_ENABLE();
}

void HAL_TIM_PWM_MspInit(TIM_HandleTypeDef *htim)
{
	__HAL_RCC_TIM1_CLK_ENABLE();
	__HAL_RCC_GPIOA_CLK_ENABLE();
	__HAL_RCC_GPIOB_CLK_ENABLE();
	__HAL_RCC_DMA1_CLK_ENABLE();
	__HAL_RCC_TIM3_CLK_ENABLE();
	__HAL_RCC_TIM4_CLK_ENABLE();
	GPIO_InitTypeDef pwm_port = {
		.Mode = GPIO_MODE_AF_PP,
		.Pull = GPIO_NOPULL,
		.Speed = GPIO_SPEED_FREQ_HIGH
	};
	//OCx init
	pwm_port.Pin = GPIO_PIN_8;
	HAL_GPIO_Init(GPIOA, &pwm_port);
	pwm_port.Pin = GPIO_PIN_9;
	HAL_GPIO_Init(GPIOA, &pwm_port);
	pwm_port.Pin = GPIO_PIN_10;
	HAL_GPIO_Init(GPIOA, &pwm_port);
	//OCxN init
	pwm_port.Pin = GPIO_PIN_13;
	HAL_GPIO_Init(GPIOB, &pwm_port);
	pwm_port.Pin = GPIO_PIN_14;
	HAL_GPIO_Init(GPIOB, &pwm_port);
	pwm_port.Pin = GPIO_PIN_15;
	HAL_GPIO_Init(GPIOB, &pwm_port);
	
	//dma init
	HAL_DMA_Init(&esc_config.out_dma_conf);
	__HAL_LINKDMA((&esc_config.out_tim_conf), hdma[TIM_DMA_ID_UPDATE], (esc_config.out_dma_conf));
	
	//NVIC Init
	HAL_NVIC_SetPriorityGrouping(NVIC_PRIORITYGROUP_2);
	HAL_NVIC_SetPriority(DMA1_Channel5_IRQn, 1, 1);
	HAL_NVIC_EnableIRQ(DMA1_Channel5_IRQn);
}

void DMA1_Channel2_IRQHandler()
{
	HAL_DMA_IRQHandler(&esc_config.nscp_dma_han);
	NSCP_Recv_Trans_Post_Handle(&recv_handle);
}
void DMA1_Channel5_IRQHandler()
{
	HAL_DMA_IRQHandler(&esc_config.out_dma_conf);
}
void DMA1_Channel6_IRQHandler()
{
	HAL_DMA_IRQHandler(&esc_config.fb_six_trans_conf);
}
uint16_t six_map[6] = {0x0180, 0x0108, 0x0018, 0x0810, 0x0801, 0x0081};
uint16_t opm_switch_array[3] = {0x0004, 0x0010, 0x0008};
volatile uint16_t CNT_val_tmp = 0;
volatile uint16_t CNT_val_tmp_cache = 0;
volatile uint16_t loop_time = 0;
uint32_t fb_exit_mask = 0x1c;
uint32_t fb_enable_mask = 1;
volatile uint16_t hit_times = 0;
volatile uint16_t standard_low_cross_period = ESC_FB_LOW_PRED_BOUND / 2;
HAL_StatusTypeDef HAL_FB_TIM_OC_Start_IT(TIM_HandleTypeDef *htim, uint32_t Channel, Sample_PeriodTyepDef* period_ins);
void HAL_ECS_DMAPeriodElapsedCplt(struct __DMA_HandleTypeDef * hdma)
{
	//six period open drain
	/*TIM1->RCR = six_period - 1;*/
	if (esc_status != ESC_STATIS_LOW_TRANS) return;
	if (loop_time == ESC_FB_BOUND) {
		HAL_FB_TIM_OC_Start_IT(&esc_config.fb_timer_pulse_conf, TIM_CHANNEL_1, &esc_config.fb_sample_prd);
		HAL_TIM_OC_Start(&(esc_config.fb_pred_timer_conf), TIM_CHANNEL_1);
		esc_config.fb_pred_timer_conf.Instance->SR &= (~TIM_SR_CC1IF);//reset interrupt signal
		loop_time ++;
	} else if (loop_time < ESC_FB_BOUND) {
		loop_time ++;
		return;
	}
	//switch to close-loop control
	if (hit_times >= ESC_FB_STAB_BOUND) {// detect stable loops
		HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_SET);
		//close open-loop drag DMA
		__HAL_TIM_DISABLE_DMA(&esc_config.out_tim_conf, TIM_DMA_UPDATE);
		//start the close-loop control DMA
		__HAL_TIM_ENABLE_DMA(&(esc_config.fb_pred_timer_conf), TIM_DMA_CC1);
		//reset nscp data
		recv_handle.data = 0;
		//mark status
		esc_status = ESC_STATUS_LOW_STAB;
			
	}
}

void HAL_ECS_FB_DMAPeriodElapsedCplt(struct __DMA_HandleTypeDef * hdma)
{
	//nscp get data and Throttle calcuate
	throttle_tmp = recv_handle.data;
	throttle_tmp += THROTTLE_LOW_BOUND;//This way of nscp recive reading is specialized.Not for common use.
	if (throttle_tmp > THROTTLE_UP_BOUND) return;
	pwm_high_prd = ((pwm_high_prd * 3 + throttle_tmp) >> 2 );
	//six period get and set.once for six
	esc_config.out_tim_conf.Instance->CCR1 = pwm_high_prd - 1;
	esc_config.out_tim_conf.Instance->CCR2 = pwm_high_prd - 1;
	esc_config.out_tim_conf.Instance->CCR3 = pwm_high_prd - 1;
}

HAL_StatusTypeDef HAL_ECS_TIM_Base_Start_DMA(TIM_HandleTypeDef *htim, const uint32_t *pData, uint16_t Length)
{
	uint32_t tmpsmcr;
  /* Check the parameters */
  assert_param(IS_TIM_DMA_INSTANCE(htim->Instance));

  /* Set the TIM state */
  if (htim->State == HAL_TIM_STATE_BUSY)
  {
    return HAL_BUSY;
  }
  else if (htim->State == HAL_TIM_STATE_READY)
  {
    if ((pData == NULL) || (Length == 0U))
    {
      return HAL_ERROR;
    }
    else
    {
      htim->State = HAL_TIM_STATE_BUSY;
    }
  }
  else
  {
    return HAL_ERROR;
  }

  /* Set the DMA Period elapsed callbacks */
  htim->hdma[TIM_DMA_ID_UPDATE]->XferCpltCallback = HAL_ECS_DMAPeriodElapsedCplt;
  htim->hdma[TIM_DMA_ID_UPDATE]->XferHalfCpltCallback = NULL;

  /* Set the DMA error callback */
  htim->hdma[TIM_DMA_ID_UPDATE]->XferErrorCallback = TIM_DMAError ;

  /* Enable the DMA channel */
  if (HAL_DMA_Start_IT(htim->hdma[TIM_DMA_ID_UPDATE], (uint32_t)pData, (uint32_t)&esc_config.out_tim_conf.Instance->CCER,
                       Length) != HAL_OK)
  {
		__HAL_DMA_DISABLE_IT(htim->hdma[TIM_DMA_ID_UPDATE], DMA_IT_HT);
    /* Return error status */
    return HAL_ERROR;
  }

  /* Enable the TIM Update DMA request */
  __HAL_TIM_ENABLE_DMA(htim, TIM_DMA_UPDATE);

  /* Enable the Peripheral, except in trigger mode where enable is automatically done with trigger */
  if (IS_TIM_SLAVE_INSTANCE(htim->Instance))
  {
    tmpsmcr = htim->Instance->SMCR & TIM_SMCR_SMS;
    if (!IS_TIM_SLAVEMODE_TRIGGER_ENABLED(tmpsmcr))
    {
      __HAL_TIM_ENABLE(htim);
    }
  }
  else
  {
    __HAL_TIM_ENABLE(htim);
  }

  /* Return function status */
  return HAL_OK;
}

HAL_StatusTypeDef HAL_ECS_TIM_Base_Stop_DMA(TIM_HandleTypeDef *htim)
{
	/* Check the parameters */
  assert_param(IS_TIM_DMA_INSTANCE(htim->Instance));

  /* Disable the TIM Update DMA request */
  __HAL_TIM_DISABLE_DMA(htim, TIM_DMA_UPDATE);

  (void)HAL_DMA_Abort_IT(htim->hdma[TIM_DMA_ID_UPDATE]);

  /* Disable the Peripheral */
  __HAL_TIM_DISABLE(htim);

  /* Set the TIM state */
  htim->State = HAL_TIM_STATE_READY;

  /* Return function status */
  return HAL_OK;
}

HAL_StatusTypeDef HAL_FB_TIM_OC_Start_IT(TIM_HandleTypeDef *htim, uint32_t Channel, Sample_PeriodTyepDef* period_ins)
{
  /* Check the parameters */
  assert_param(IS_TIM_CCX_INSTANCE(htim->Instance, Channel));

  /* Check the TIM channel state */
  if (TIM_CHANNEL_STATE_GET(htim, Channel) != HAL_TIM_CHANNEL_STATE_READY)
  {
    return HAL_ERROR;
  }
	
  /* Set the TIM channel state */
  TIM_CHANNEL_STATE_SET(htim, Channel, HAL_TIM_CHANNEL_STATE_BUSY);
	//shutdown preload
  htim->Instance->CCMR1 &= (~TIM_CCMR1_OC1PE);
	//reset counter
	htim->Instance->CNT = 0;
	//reset period
	htim->Instance->ARR = period_ins->arr_value;
	switch (Channel) {
		case TIM_CHANNEL_1:
			htim->Instance->CCR1 = period_ins->ccr_value;
			break;
		case TIM_CHANNEL_2:
			htim->Instance->CCR2 = period_ins->ccr_value;
			break;
		case TIM_CHANNEL_3:
			htim->Instance->CCR3 = period_ins->ccr_value;
			break;
		case TIM_CHANNEL_4:
			htim->Instance->CCR4 = period_ins->ccr_value;
			break;
		default:
			return HAL_ERROR;
	}
	//clear interupt flag
	__HAL_TIM_CLEAR_FLAG(htim, TIM_FLAG_UPDATE);
	//interrupt enable
	__HAL_TIM_ENABLE_IT(htim, TIM_IT_UPDATE);
	//open opm
	htim->Instance->CR1 |= TIM_OPMODE_SINGLE;
	
	
   /* Enable the Output compare channel */
  TIM_CCxChannelCmd(htim->Instance, Channel, TIM_CCx_ENABLE);
	//start timer
	__HAL_TIM_ENABLE(htim);
	
  /* Return function status */
  return HAL_OK;
}


void FB_OC_IT_Fast_Restart(TIM_HandleTypeDef *htim, uint32_t Channel, Sample_PeriodTyepDef* period_ins)
{
	//set channel status
	TIM_CHANNEL_STATE_SET(htim, Channel, HAL_TIM_CHANNEL_STATE_BUSY);
	//reset counter
	htim->Instance->CNT = 0;
	//reset period
	htim->Instance->ARR = period_ins->arr_value;
	switch (Channel) {
		case TIM_CHANNEL_1:
			htim->Instance->CCR1 = period_ins->ccr_value;
			break;
		case TIM_CHANNEL_2:
			htim->Instance->CCR2 = period_ins->ccr_value;
			break;
		case TIM_CHANNEL_3:
			htim->Instance->CCR3 = period_ins->ccr_value;
			break;
		case TIM_CHANNEL_4:
			htim->Instance->CCR4 = period_ins->ccr_value;
			break;
		default:
			break;
	}
	//clear interupt flag
	__HAL_TIM_CLEAR_FLAG(htim, TIM_FLAG_UPDATE);
	//interrupt enable
	__HAL_TIM_ENABLE_IT(htim, TIM_IT_UPDATE);
	//start timer
	__HAL_TIM_ENABLE(htim);
}

HAL_StatusTypeDef HAL_FB_TIM_OC_Stop_IT(TIM_HandleTypeDef *htim, uint32_t Channel)
{
  /* Check the parameters */
  assert_param(IS_TIM_CCX_INSTANCE(htim->Instance, Channel));
	
	//disable interrupt
	 __HAL_TIM_DISABLE_IT(htim, TIM_IT_UPDATE);
	
  /* Disable the Output compare channel */
  TIM_CCxChannelCmd(htim->Instance, Channel, TIM_CCx_DISABLE);

  if (IS_TIM_BREAK_INSTANCE(htim->Instance) != RESET)
  {
    /* Disable the Main Output */
    __HAL_TIM_MOE_DISABLE(htim);
  }

  /* Disable the Peripheral */
  __HAL_TIM_DISABLE(htim);

  /* Set the TIM channel state */
  TIM_CHANNEL_STATE_SET(htim, Channel, HAL_TIM_CHANNEL_STATE_READY);
  

  /* Return function status */
  return HAL_OK;
}

void HAL_FB_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
	EXTI->IMR &= (~fb_exit_mask);
	esc_config.fb_timer_pulse_conf.Instance->CR1 &= (~fb_enable_mask);
	__HAL_TIM_DISABLE_IT(&esc_config.fb_timer_pulse_conf, TIM_IT_UPDATE);
	hit_times = 0;
	//algo for overtime
	//coding ... for now it's just keep the value same.
	//algo end
	EXTI->PR = fb_exit_mask;
}

void HAL_FB_TIM_IRQHandler(TIM_HandleTypeDef *htim)
{
	uint32_t itsource = htim->Instance->DIER;
	uint32_t itflag   = htim->Instance->SR;
  if (((itflag & (TIM_FLAG_UPDATE)) == (TIM_FLAG_UPDATE)) &&
			((itsource & (TIM_IT_UPDATE)) == (TIM_IT_UPDATE)))
  {
		__HAL_TIM_CLEAR_FLAG(htim, TIM_FLAG_UPDATE);
		HAL_FB_TIM_PeriodElapsedCallback(htim);
  }
}
void TIM4_IRQHandler()
{
	HAL_FB_TIM_IRQHandler(&esc_config.fb_timer_pulse_conf);
}
void EXTI2_IRQHandler()
{
	HAL_EXTI_IRQHandler(&esc_config.fb_channel1.handle);
}
void EXTI3_IRQHandler()
{
	HAL_EXTI_IRQHandler(&esc_config.fb_channel2.handle);
}
void EXTI4_IRQHandler()
{
	HAL_EXTI_IRQHandler(&esc_config.fb_channel3.handle);
}
void FB_Channel1_handle()
{
	EXTI->IMR &= (~fb_exit_mask);
	esc_config.fb_timer_pulse_conf.Instance->CR1 &= (~fb_enable_mask);
	__HAL_TIM_DISABLE_IT(&esc_config.fb_timer_pulse_conf, TIM_IT_UPDATE);
	CNT_val_tmp = esc_config.fb_pred_timer_conf.Instance->CNT;
	if (hit_times < ESC_FB_STAB_BOUND) hit_times++;
	//algo for trigger
	if (esc_status == ESC_STATUS_LOW_STAB) {
		//close-loop control
		CNT_val_tmp = (CNT_val_tmp + CNT_val_tmp_cache * 7) >> 3;
		esc_config.fb_pred_timer_conf.Instance->CCR1 = (CNT_val_tmp * ESC_FB_LOW_PRED_BOUND) / standard_low_cross_period - 1;
		//esc_config.fb_pred_timer_conf.Instance->CCR1 = ESC_FB_LOW_PRED_BOUND - 1;
		CNT_val_tmp_cache = CNT_val_tmp;
	} else {
		//open-loop drag
		esc_config.fb_pred_timer_conf.Instance->CCR1 = ESC_FB_LOW_PRED_BOUND - 1;
		standard_low_cross_period = (standard_low_cross_period + CNT_val_tmp * 7) >> 3;
		CNT_val_tmp_cache = standard_low_cross_period;
	}
	//algo end
	EXTI->PR = fb_exit_mask;
}

void FB_Channel2_handle()
{
	EXTI->IMR &= (~fb_exit_mask);
	esc_config.fb_timer_pulse_conf.Instance->CR1 &= (~fb_enable_mask);
	__HAL_TIM_DISABLE_IT(&esc_config.fb_timer_pulse_conf, TIM_IT_UPDATE);
	CNT_val_tmp = esc_config.fb_pred_timer_conf.Instance->CNT;
	if (hit_times < ESC_FB_STAB_BOUND) hit_times++;
	//algo for trigger
	if (esc_status == ESC_STATUS_LOW_STAB) {
		//close-loop control
		CNT_val_tmp = (CNT_val_tmp + CNT_val_tmp_cache * 7) >> 3;
		esc_config.fb_pred_timer_conf.Instance->CCR1 = (CNT_val_tmp * ESC_FB_LOW_PRED_BOUND) / standard_low_cross_period - 1;
		//esc_config.fb_pred_timer_conf.Instance->CCR1 = ESC_FB_LOW_PRED_BOUND - 1;
		CNT_val_tmp_cache = CNT_val_tmp;
	} else {
		//open-loop drag
		esc_config.fb_pred_timer_conf.Instance->CCR1 = ESC_FB_LOW_PRED_BOUND - 1;
		standard_low_cross_period = (standard_low_cross_period + CNT_val_tmp * 7) >> 3;
		CNT_val_tmp_cache = standard_low_cross_period;
	}
	//algo end
	EXTI->PR = fb_exit_mask;
}

void FB_Channel3_handle()
{
	EXTI->IMR &= (~fb_exit_mask);
	esc_config.fb_timer_pulse_conf.Instance->CR1 &= (~fb_enable_mask);
	__HAL_TIM_DISABLE_IT(&esc_config.fb_timer_pulse_conf, TIM_IT_UPDATE);
	CNT_val_tmp = esc_config.fb_pred_timer_conf.Instance->CNT;
	if (hit_times < ESC_FB_STAB_BOUND) hit_times++;
	//algo for trigger
	if (esc_status == ESC_STATUS_LOW_STAB) {
		//close-loop control
		CNT_val_tmp = (CNT_val_tmp + CNT_val_tmp_cache * 7) >> 3;
		esc_config.fb_pred_timer_conf.Instance->CCR1 = (CNT_val_tmp * ESC_FB_LOW_PRED_BOUND) / standard_low_cross_period - 1;
		//esc_config.fb_pred_timer_conf.Instance->CCR1 = ESC_FB_LOW_PRED_BOUND - 1;
		CNT_val_tmp_cache = CNT_val_tmp;
	} else {
		//open-loop drag
		esc_config.fb_pred_timer_conf.Instance->CCR1 = ESC_FB_LOW_PRED_BOUND - 1;
		standard_low_cross_period = (standard_low_cross_period + CNT_val_tmp * 7) >> 3;
		CNT_val_tmp_cache = standard_low_cross_period;
	}
	//algo end
	EXTI->PR = fb_exit_mask;
}

//power start running func.
void ESC_APP_On()
{
	//nscp config
	recv_handle.Channel = TIM_CHANNEL_2;
	recv_handle.one_period = ESC_NSCP_ONE_PRD;
	recv_handle.period = ESC_NSCP_PRD;
	recv_handle.sampling_period = ESC_NSCP_SAMP_PRD;
	recv_handle.sda_pin = ESC_NSCP_SDA_PIN;
	recv_handle.tim_cc_id = TIM_DMA_ID_CC2;
	recv_handle.dma_ir_handle = DMA1_Channel2_IRQn;
	recv_handle.dma_conf = DMA1_Channel2;
	recv_handle.tim_conf = TIM2;
	recv_handle.sda_gpio_handle = GPIOA;
	recv_handle.func_handle = ESC_NSCP_Init;
	
	recv_handle.dma_handle = &esc_config.nscp_dma_han;
	recv_handle.pwm_handle = &esc_config.nscp_pwm_conf;
	recv_handle.pwm_slave_handle = &esc_config.nscp_slav_conf;
	recv_handle.sda_handle = &esc_config.nscp_gpio_conf;
	
	//esc output config
	esc_config.out_tim_conf.Instance = TIM1;
	esc_config.out_tim_conf.Init.Prescaler = 72 - 1; //1Mhz, 1us
	esc_config.out_tim_conf.Init.CounterMode = TIM_COUNTERMODE_UP;
	esc_config.out_tim_conf.Init.Period = ESC_PRD - 1;// 42us
	esc_config.out_tim_conf.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
	esc_config.out_tim_conf.Init.RepetitionCounter = LOW_STAB_PRD - 1; //10ms
	esc_config.out_tim_conf.hdma[TIM_DMA_ID_UPDATE] = &esc_config.out_dma_conf;
	
	esc_config.out_dma_conf.Instance = DMA1_Channel5;
	esc_config.out_dma_conf.Init.Direction = DMA_MEMORY_TO_PERIPH;
	esc_config.out_dma_conf.Init.MemDataAlignment = DMA_MDATAALIGN_HALFWORD;
	esc_config.out_dma_conf.Init.MemInc = DMA_MINC_ENABLE;
	esc_config.out_dma_conf.Init.Mode = DMA_CIRCULAR;
	esc_config.out_dma_conf.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
	esc_config.out_dma_conf.Init.PeriphInc = DMA_PINC_DISABLE;
	esc_config.out_dma_conf.Init.Priority = DMA_PRIORITY_HIGH;
	
	
	esc_config.out_pwm_config.OCMode = TIM_OCMODE_PWM1;
	esc_config.out_pwm_config.Pulse = ESC_INI_PWM_PRD - 1; //8us
	esc_config.out_pwm_config.OCIdleState = TIM_OCIDLESTATE_RESET;
	esc_config.out_pwm_config.OCNIdleState = TIM_OCNIDLESTATE_RESET;
	esc_config.out_pwm_config.OCPolarity = TIM_OCPOLARITY_HIGH;
	esc_config.out_pwm_config.OCNPolarity = TIM_OCNPOLARITY_HIGH;
	
	//esc feedback config
	esc_config.fb_six_trans_conf.Instance = DMA1_Channel6;
	esc_config.fb_six_trans_conf.Init.Direction = DMA_MEMORY_TO_PERIPH;
	esc_config.fb_six_trans_conf.Init.PeriphInc = DMA_PINC_DISABLE;
	esc_config.fb_six_trans_conf.Init.MemInc = DMA_MINC_ENABLE;
	esc_config.fb_six_trans_conf.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
	esc_config.fb_six_trans_conf.Init.MemDataAlignment = DMA_MDATAALIGN_HALFWORD;
	esc_config.fb_six_trans_conf.Init.Mode = DMA_CIRCULAR;
	esc_config.fb_six_trans_conf.Init.Priority = DMA_PRIORITY_HIGH;
	
	esc_config.fb_pred_timer_conf.Instance = TIM3;
	esc_config.fb_pred_timer_conf.Init.Prescaler = ESC_FB_PRED_PRESCALER - 1; //50us;
	esc_config.fb_pred_timer_conf.Init.CounterMode = TIM_COUNTERMODE_UP;
	esc_config.fb_pred_timer_conf.Init.Period = ESC_FB_PRED_MAX_WAIT;
	esc_config.fb_pred_timer_conf.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
	esc_config.fb_pred_timer_conf.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
	esc_config.fb_pred_timer_conf.Channel = HAL_TIM_ACTIVE_CHANNEL_1;
	esc_config.fb_pred_timer_conf.hdma[TIM_DMA_ID_CC1] = &(esc_config.fb_six_trans_conf);
	esc_config.fb_pred_timer_conf.hdma[TIM_DMA_ID_CC1]->XferCpltCallback = HAL_ECS_FB_DMAPeriodElapsedCplt;
  esc_config.fb_pred_timer_conf.hdma[TIM_DMA_ID_CC1]->XferHalfCpltCallback = NULL;
	
	esc_config.fb_opm_dma_conf.Instance = DMA1_Channel1;
	esc_config.fb_opm_dma_conf.Init.Direction = DMA_MEMORY_TO_PERIPH;
	esc_config.fb_opm_dma_conf.Init.PeriphInc = DMA_PINC_DISABLE;
	esc_config.fb_opm_dma_conf.Init.MemInc = DMA_MINC_ENABLE;
	esc_config.fb_opm_dma_conf.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
	esc_config.fb_opm_dma_conf.Init.MemDataAlignment = DMA_MDATAALIGN_HALFWORD;
	esc_config.fb_opm_dma_conf.Init.Mode = DMA_CIRCULAR;
	esc_config.fb_opm_dma_conf.Init.Priority = DMA_PRIORITY_HIGH;
	
	esc_config.fb_timer_pulse_conf.Instance = TIM4;
	esc_config.fb_timer_pulse_conf.Init.Prescaler = ESC_FB_PRED_PRESCALER - 1;//50us
	esc_config.fb_timer_pulse_conf.Init.CounterMode = TIM_COUNTERMODE_UP;
	esc_config.fb_timer_pulse_conf.Init.Period = 180 - 1;//9ms
	esc_config.fb_timer_pulse_conf.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
	esc_config.fb_timer_pulse_conf.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
	esc_config.fb_timer_pulse_conf.Channel = HAL_TIM_ACTIVE_CHANNEL_1;
	esc_config.fb_timer_pulse_conf.hdma[TIM_DMA_ID_CC1] = &esc_config.fb_opm_dma_conf;
	
	esc_config.fb_channel1.fb_gpio.Mode = GPIO_MODE_IT_RISING_FALLING;
	esc_config.fb_channel1.fb_gpio.Pin = GPIO_PIN_2;//PA2 - bef1
	esc_config.fb_channel1.fb_gpio.Pull = GPIO_NOPULL;
	esc_config.fb_channel1.fb_gpio.Speed = GPIO_SPEED_FREQ_HIGH;
	esc_config.fb_channel1.handle_conf.GPIOSel = EXTI_GPIOA;
	esc_config.fb_channel1.handle_conf.Line = EXTI_LINE_2;
	esc_config.fb_channel1.handle_conf.Mode = EXTI_MODE_INTERRUPT;
	esc_config.fb_channel1.handle_conf.Trigger = EXTI_TRIGGER_RISING_FALLING;
	
	esc_config.fb_channel2.fb_gpio.Mode = GPIO_MODE_IT_RISING_FALLING;
	esc_config.fb_channel2.fb_gpio.Pin = GPIO_PIN_3;//PA3 - bef2
	esc_config.fb_channel2.fb_gpio.Pull = GPIO_NOPULL;
	esc_config.fb_channel2.fb_gpio.Speed = GPIO_SPEED_FREQ_HIGH;
	esc_config.fb_channel2.handle_conf.GPIOSel = EXTI_GPIOA;
	esc_config.fb_channel2.handle_conf.Line = EXTI_LINE_3;
	esc_config.fb_channel2.handle_conf.Mode = EXTI_MODE_INTERRUPT;
	esc_config.fb_channel2.handle_conf.Trigger = EXTI_TRIGGER_RISING_FALLING;
	
	esc_config.fb_channel3.fb_gpio.Mode = GPIO_MODE_IT_RISING_FALLING;
	esc_config.fb_channel3.fb_gpio.Pin = GPIO_PIN_4;//PA4 - bef3
	esc_config.fb_channel3.fb_gpio.Pull = GPIO_NOPULL;
	esc_config.fb_channel3.fb_gpio.Speed = GPIO_SPEED_FREQ_HIGH;
	esc_config.fb_channel3.handle_conf.GPIOSel = EXTI_GPIOA;
	esc_config.fb_channel3.handle_conf.Line = EXTI_LINE_4;
	esc_config.fb_channel3.handle_conf.Mode = EXTI_MODE_INTERRUPT;
	esc_config.fb_channel3.handle_conf.Trigger = EXTI_TRIGGER_RISING_FALLING;
	
	
	
	
}
//app env init. 
void ESC_APP_Init()
{
	//esc output init
	HAL_TIM_PWM_Init(&esc_config.out_tim_conf);
	esc_config.out_tim_conf.Instance->BDTR |= TIM_BDTR_OSSR;
	//esc output ch1 init & start -- pwm
	HAL_TIM_PWM_ConfigChannel(&esc_config.out_tim_conf,
															&esc_config.out_pwm_config,
															TIM_CHANNEL_1);
	esc_config.out_tim_conf.Instance->CCMR1 &= ~(TIM_CCMR1_OC1PE);
	HAL_TIM_PWM_Start(&esc_config.out_tim_conf, TIM_CHANNEL_1);
	esc_config.out_tim_conf.Instance->CCER &= ~(TIM_CCER_CC1E);
	//esc output ch2 init & start -- pwm
	HAL_TIM_PWM_ConfigChannel(&esc_config.out_tim_conf,
															&esc_config.out_pwm_config,
															TIM_CHANNEL_2);
	esc_config.out_tim_conf.Instance->CCMR1 &= ~(TIM_CCMR1_OC2PE);
	HAL_TIM_PWM_Start(&esc_config.out_tim_conf, TIM_CHANNEL_2);
	esc_config.out_tim_conf.Instance->CCER &= ~(TIM_CCER_CC2E);
	//esc output ch3 init & start -- pwm
	HAL_TIM_PWM_ConfigChannel(&esc_config.out_tim_conf,
															&esc_config.out_pwm_config,
															TIM_CHANNEL_3);
	esc_config.out_tim_conf.Instance->CCMR2 &= ~(TIM_CCMR2_OC3PE);
	HAL_TIM_PWM_Start(&esc_config.out_tim_conf, TIM_CHANNEL_3);
	esc_config.out_tim_conf.Instance->CCER &= ~(TIM_CCER_CC3E);
	
	//esc feedback init
	HAL_NVIC_SetPriority(DMA1_Channel6_IRQn, 1, 1);
	HAL_NVIC_EnableIRQ(DMA1_Channel6_IRQn);
	HAL_TIM_OC_Init(&(esc_config.fb_pred_timer_conf));
	esc_config.fb_pred_timer_conf.Instance->CCMR1 &= (~TIM_CCMR1_OC1PE);//shutdown preload
	esc_config.fb_pred_timer_conf.Instance->CCR1 = ESC_FB_LOW_PRED_BOUND - 1;//the init six period
	HAL_DMA_Init(&(esc_config.fb_six_trans_conf));
	__HAL_LINKDMA((&(esc_config.fb_pred_timer_conf)), hdma[TIM_DMA_ID_CC1], (esc_config.fb_six_trans_conf));
	HAL_DMA_Start_IT(&(esc_config.fb_six_trans_conf), (uint32_t)six_map, (uint32_t)&esc_config.out_tim_conf.Instance->CCER, 6);
	__HAL_DMA_DISABLE_IT(esc_config.fb_pred_timer_conf.hdma[TIM_DMA_ID_CC1], DMA_IT_HT);
	//__HAL_TIM_ENABLE_DMA(&(esc_config.fb_pred_timer_conf), TIM_DMA_CC1);
	//HAL_TIM_OC_Start(&(esc_config.fb_pred_timer_conf), TIM_CHANNEL_1);
	//esc_config.fb_pred_timer_conf.Instance->SR &= (~TIM_SR_CC1IF);//reset interrupt signal
	
	HAL_NVIC_SetPriority(TIM4_IRQn, 1, 1);
	HAL_NVIC_EnableIRQ(TIM4_IRQn);
	HAL_NVIC_SetPriority(EXTI2_IRQn, 1, 1);
	HAL_NVIC_EnableIRQ(EXTI2_IRQn);
	HAL_NVIC_SetPriority(EXTI3_IRQn, 1, 1);
	HAL_NVIC_EnableIRQ(EXTI3_IRQn);
	HAL_NVIC_SetPriority(EXTI4_IRQn, 1, 1);
	HAL_NVIC_EnableIRQ(EXTI4_IRQn);
	esc_config.fb_sample_prd.arr_value = 180 - 1;//9ms
	esc_config.fb_sample_prd.ccr_value = 80;//4ms
	HAL_TIM_OC_Init(&esc_config.fb_timer_pulse_conf);
	HAL_DMA_Init(&esc_config.fb_opm_dma_conf);
	__HAL_LINKDMA((&esc_config.fb_timer_pulse_conf), hdma[TIM_DMA_ID_CC1], (esc_config.fb_opm_dma_conf));
	//bef1
	HAL_GPIO_Init(GPIOA, &esc_config.fb_channel1.fb_gpio);
	HAL_EXTI_SetConfigLine(&esc_config.fb_channel1.handle, &esc_config.fb_channel1.handle_conf);
	EXTI->IMR &= (~fb_exit_mask);
	EXTI->PR = fb_exit_mask;
	HAL_EXTI_RegisterCallback(&esc_config.fb_channel1.handle, HAL_EXTI_COMMON_CB_ID, FB_Channel1_handle);
	//bef2
	HAL_GPIO_Init(GPIOA, &esc_config.fb_channel2.fb_gpio);
	HAL_EXTI_SetConfigLine(&esc_config.fb_channel2.handle, &esc_config.fb_channel2.handle_conf);
	EXTI->IMR &= (~fb_exit_mask);
	EXTI->PR = fb_exit_mask;
	HAL_EXTI_RegisterCallback(&esc_config.fb_channel2.handle, HAL_EXTI_COMMON_CB_ID, FB_Channel2_handle);
	//berf3
	HAL_GPIO_Init(GPIOA, &esc_config.fb_channel3.fb_gpio);
	HAL_EXTI_SetConfigLine(&esc_config.fb_channel3.handle, &esc_config.fb_channel3.handle_conf);
	EXTI->IMR &= (~fb_exit_mask);
	EXTI->PR = fb_exit_mask;
	HAL_EXTI_RegisterCallback(&esc_config.fb_channel3.handle, HAL_EXTI_COMMON_CB_ID, FB_Channel3_handle);
	
	HAL_DMA_Start(&esc_config.fb_opm_dma_conf, (uint32_t)opm_switch_array, (uint32_t)&EXTI->IMR, 3);
	__HAL_TIM_ENABLE_DMA(&esc_config.fb_timer_pulse_conf, TIM_DMA_CC1);
	//HAL_FB_TIM_OC_Start_IT(&esc_config.fb_timer_pulse_conf, TIM_CHANNEL_1, &esc_config.fb_sample_prd);
	
	
	
	//nscp init & start
	NSCP_Recv_Config_Init(&recv_handle);
	NSCP_Recv_Init(&recv_handle);
	NSCP_Recv_Start(&recv_handle);
	
	//set status
	esc_status = ESC_STATUS_IDLE;
}

//trans the system from Idle to low speed stable
void ESC_APP_Trans_To_Ready()
{
	esc_status = ESC_STATIS_LOW_TRANS;
	//start the tik
	HAL_ECS_TIM_Base_Start_DMA(&esc_config.out_tim_conf, (uint32_t*)six_map, 6);
	//wait for stab, and transport to close control
	while (loop_time <= ESC_FB_BOUND);
	
	while(1) {
		while (!(esc_config.fb_timer_pulse_conf.Instance->SR & TIM_SR_CC1IF)) {
			EXTI->PR = fb_exit_mask;
		}
		esc_config.fb_timer_pulse_conf.Instance->SR &= (~TIM_SR_CC1IF);//reset siignal
		while(!(esc_config.fb_pred_timer_conf.Instance->SR & TIM_SR_CC1IF));
		esc_config.fb_pred_timer_conf.Instance->SR &= (~TIM_SR_CC1IF);
		esc_config.fb_pred_timer_conf.Instance->CNT = 0;
		FB_OC_IT_Fast_Restart(&esc_config.fb_timer_pulse_conf, TIM_CHANNEL_1, &esc_config.fb_sample_prd);
	}
	#ifdef ESC_DEBUG_MODE
	ESC_ERROR check_result = ESC_TRANS_LOW_STAB_Check_func();
	#endif
}

uint16_t ESC_Get_Data_From_NSCP()
{
	return NSCP_Recv_Get_Data(&recv_handle);
}

//---------------public func---------------
ESC_ERROR ESC_APP_Main()
{
	//LED init
	__HAL_RCC_GPIOC_CLK_ENABLE();
	GPIO_InitTypeDef led_conf = {
		.Mode = GPIO_MODE_OUTPUT_PP,
		.Pin = GPIO_PIN_13,
		.Pull = GPIO_NOPULL,
		.Speed = GPIO_SPEED_FREQ_HIGH,
	};
	HAL_GPIO_Init(GPIOC, &led_conf);
	HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_RESET);
	//ESC device config
	ESC_APP_On();
	//ESC device init& start
	ESC_APP_Init();
	//stablize the motor speed and switch to close control.
	ESC_APP_Trans_To_Ready();
	return ESC_ERR_NERR;
}

//---------------debug func----------------
#ifdef ESC_DEBUG_MODE
__weak ESC_ERROR ESC_TRANS_LOW_STAB_Check_func()
{
	return ESC_ERR_NERR;
}
#endif
#endif