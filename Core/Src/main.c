/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : [최종 개선] HDA 자동 감속 및 초기 속도 동기화
  ******************************************************************************
  */
/* USER CODE END Header */
#include "main.h"
#include <string.h>
#include <stdbool.h>

/* 핸들러 및 변수 */
UART_HandleTypeDef huart2_manual;
ADC_HandleTypeDef hadc1_manual;
uint16_t adc_raw[2]; 

/* 시스템 상태 변수 */
typedef enum { M_MANUAL, M_AUTO, M_HDA, M_PUPPY } PadMode;
PadMode current_pad_mode = M_MANUAL;

uint8_t current_speed_idx = 2; // 0~4
bool left_signal_active = false;
bool right_signal_active = false;

bool stick_pushed_left = false;
bool stick_pushed_right = false;
bool gesture_performed = false;

/* 함수 프로토타입 */
void SystemClock_Config(void);
void Manual_Init_All(void);
uint16_t ADC_Read_Channel(uint32_t channel);
void Send_Cmd(uint8_t cmd);

int main(void)
{
  HAL_Init();
  SystemClock_Config();
  Manual_Init_All();

  uint32_t heartbeat_tick = 0;
  uint8_t last_move_cmd = 'S';
  bool prev_l_sw = true, prev_r_sw = true, prev_swa = true, prev_swb = true;

  // 1. 시스템 안정화 및 초기 속도 동기화
  HAL_Delay(1000);
  Send_Cmd('2'); // 초기 속도 Standard로 차와 동기화
  current_speed_idx = 2;

  while (1)
  {
    uint32_t now = HAL_GetTick();

    if (now - heartbeat_tick > 500) {
        HAL_GPIO_TogglePin(GPIOC, GPIO_PIN_13);
        heartbeat_tick = now;
    }

    adc_raw[0] = ADC_Read_Channel(ADC_CHANNEL_0); // X (우측스틱)
    adc_raw[1] = ADC_Read_Channel(ADC_CHANNEL_1); // Y (좌측스틱)
    
    bool l_sw = HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_6); 
    bool r_sw = HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_7);
    bool swa = HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_4);
    bool swb = HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_5);

    // 2. PA4 (SWA) 지시등 제스처 및 자율주행 토글
    if (!swa) { 
        if (adc_raw[0] > 3500) stick_pushed_left = true;
        else if (adc_raw[0] < 1000) stick_pushed_right = true;
        else if (adc_raw[0] > 1500 && adc_raw[0] < 2500) {
            if (stick_pushed_left) {
                left_signal_active = !left_signal_active;
                Send_Cmd(left_signal_active ? 'Q' : 'X');
                stick_pushed_left = false; gesture_performed = true;
            }
            if (stick_pushed_right) {
                right_signal_active = !right_signal_active;
                Send_Cmd(right_signal_active ? 'C' : 'X');
                stick_pushed_right = false; gesture_performed = true;
            }
        }
    }

    if (prev_swa == false && swa == true) {
        if (!gesture_performed) {
            if (current_pad_mode == M_AUTO) { Send_Cmd('P'); current_pad_mode = M_MANUAL; }
            else { Send_Cmd('A'); current_pad_mode = M_AUTO; }
        }
        gesture_performed = false;
    }

    // 3. 모드 전환 로직
    // [좌측스틱 버튼: HDA]
    if (prev_l_sw && !l_sw) {
        if (current_pad_mode == M_HDA) { 
            Send_Cmd('P'); current_pad_mode = M_MANUAL; 
        } else { 
            // [개선] HDA 진입 시 속도를 1단계(Comfort)로 자동 변경
            Send_Cmd('1'); current_speed_idx = 1;
            HAL_Delay(50);
            Send_Cmd('T'); current_pad_mode = M_HDA; 
        }
    }
    // [우측스틱 버튼: 댕댕이]
    if (prev_r_sw && !r_sw) {
        if (current_pad_mode == M_PUPPY) { Send_Cmd('P'); current_pad_mode = M_MANUAL; }
        else { HAL_UART_Transmit(&huart2_manual, (uint8_t*)"DDE", 3, 50); current_pad_mode = M_PUPPY; }
    }
    // [PA5: FSD 속도 변경]
    if (prev_swb && !swb) {
        current_speed_idx = (current_speed_idx + 1) % 5;
        Send_Cmd('0' + current_speed_idx);
    }

    // 4. HDA 차선 변경 제스처
    if (current_pad_mode == M_HDA && swa) {
        if (adc_raw[0] > 3500) stick_pushed_left = true;
        else if (adc_raw[0] < 1000) stick_pushed_right = true;
        else if (adc_raw[0] > 1500 && adc_raw[0] < 2500) {
            if (stick_pushed_left) { Send_Cmd('Q'); stick_pushed_left = false; }
            if (stick_pushed_right) { Send_Cmd('C'); stick_pushed_right = false; }
        }
    }

    // 5. 수동 주행
    if (current_pad_mode == M_MANUAL && swa) {
        uint8_t current_move_cmd = 'S';
        if      (adc_raw[1] > 3500) current_move_cmd = 'F';
        else if (adc_raw[1] < 1000) current_move_cmd = 'B';
        else if (adc_raw[0] > 3500) current_move_cmd = 'L';
        else if (adc_raw[0] < 1000) current_move_cmd = 'R';
        else                        current_move_cmd = 'S';

        if (current_move_cmd != last_move_cmd) {
            Send_Cmd(current_move_cmd);
            last_move_cmd = current_move_cmd;
        }
    }

    prev_l_sw = l_sw; prev_r_sw = r_sw; prev_swa = swa; prev_swb = swb;
    HAL_Delay(25);
  }
}

void Send_Cmd(uint8_t cmd) {
    HAL_UART_Transmit(&huart2_manual, &cmd, 1, 10);
}

uint16_t ADC_Read_Channel(uint32_t channel) {
    ADC_ChannelConfTypeDef sConfig = {0};
    sConfig.Channel = channel; sConfig.Rank = 1;
    sConfig.SamplingTime = ADC_SAMPLETIME_15CYCLES;
    HAL_ADC_ConfigChannel(&hadc1_manual, &sConfig);
    HAL_ADC_Start(&hadc1_manual);
    HAL_ADC_PollForConversion(&hadc1_manual, 10);
    uint16_t val = HAL_ADC_GetValue(&hadc1_manual);
    HAL_ADC_Stop(&hadc1_manual);
    return val;
}

void Manual_Init_All(void)
{
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_USART2_CLK_ENABLE();
  __HAL_RCC_ADC1_CLK_ENABLE();

  GPIO_InitTypeDef GPIO_Init = {0};
  GPIO_Init.Pin = GPIO_PIN_13; GPIO_Init.Mode = GPIO_MODE_OUTPUT_PP;
  HAL_GPIO_Init(GPIOC, &GPIO_Init);

  GPIO_Init.Pin = GPIO_PIN_4|GPIO_PIN_5|GPIO_PIN_6|GPIO_PIN_7;
  GPIO_Init.Mode = GPIO_MODE_INPUT; GPIO_Init.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(GPIOA, &GPIO_Init);

  GPIO_Init.Pin = GPIO_PIN_2|GPIO_PIN_3;
  GPIO_Init.Mode = GPIO_MODE_AF_PP; GPIO_Init.Alternate = GPIO_AF7_USART2;
  HAL_GPIO_Init(GPIOA, &GPIO_Init);

  huart2_manual.Instance = USART2;
  huart2_manual.Init.BaudRate = 9600;
  huart2_manual.Init.WordLength = UART_WORDLENGTH_8B;
  huart2_manual.Init.StopBits = UART_STOPBITS_1;
  huart2_manual.Init.Parity = UART_PARITY_NONE;
  huart2_manual.Init.Mode = UART_MODE_TX_RX;
  HAL_UART_Init(&huart2_manual);

  hadc1_manual.Instance = ADC1;
  hadc1_manual.Init.ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV2;
  hadc1_manual.Init.Resolution = ADC_RESOLUTION_12B;
  hadc1_manual.Init.ScanConvMode = DISABLE;
  hadc1_manual.Init.ContinuousConvMode = DISABLE;
  hadc1_manual.Init.EOCSelection = ADC_EOC_SINGLE_CONV;
  HAL_ADC_Init(&hadc1_manual);
}

void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_OFF;
  HAL_RCC_OscConfig(&RCC_OscInitStruct);
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK|RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_HSI;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;
  HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_0);
}

void Error_Handler(void) { while(1); }
