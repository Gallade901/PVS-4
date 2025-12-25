/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2025 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "i2c.h"
#include "tim.h"
#include "usart.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <string.h>
#include <stdio.h>
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define PCA9538_ADDR 0xE2
#define PCA9538_INPUT_REG 0x00
#define PCA9538_OUTPUT_REG 0x01
#define PCA9538_CONFIG_REG 0x03

#define KEYBOARD_ROWS 4
#define KEYBOARD_COLS 3
#define DEBOUNCE_TIME 50
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */
static uint8_t keyboard_state[KEYBOARD_ROWS][KEYBOARD_COLS];
static uint32_t keyboard_debounce[KEYBOARD_ROWS][KEYBOARD_COLS];
static uint8_t keyboard_pressed[KEYBOARD_ROWS][KEYBOARD_COLS];

const char KEYBOARD_MAP[KEYBOARD_ROWS][KEYBOARD_COLS] = {
    {'1', '2', '3'},
    {'4', '5', '6'},
    {'7', '8', '9'},
    {'+', '0', 'a'}
};
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
#define BUZZER_ON  1
#define BUZZER_OFF 0
#define BUZZER_FREQ 440

static HAL_StatusTypeDef PCA9538_WriteReg(uint8_t reg, uint8_t data) {
    return HAL_I2C_Mem_Write(&hi2c1, PCA9538_ADDR, reg, 1, &data, 1, 100);
}

static HAL_StatusTypeDef PCA9538_ReadReg(uint8_t reg, uint8_t *data) {
    return HAL_I2C_Mem_Read(&hi2c1, PCA9538_ADDR, reg, 1, data, 1, 100);
}

static void UART_SendString(const char* str) {
    HAL_UART_Transmit(&huart6, (uint8_t*)str, strlen(str), 10);
}

static void Keyboard_Init(void) {
    PCA9538_WriteReg(PCA9538_CONFIG_REG, 0xF0);

    PCA9538_WriteReg(PCA9538_OUTPUT_REG, 0x0F);

    memset(keyboard_state, 0, sizeof(keyboard_state));
    memset(keyboard_debounce, 0, sizeof(keyboard_debounce));
    memset(keyboard_pressed, 0, sizeof(keyboard_pressed));

    UART_SendString("Keyboard initialized\r\n");
}

static void Keyboard_Scan(void) {
    uint32_t now = HAL_GetTick();

    for (uint8_t row = 0; row < KEYBOARD_ROWS; row++) {
        // Активировать текущую строку (установить в 0)
        uint8_t output = 0x0F & ~(1 << row);
        PCA9538_WriteReg(PCA9538_OUTPUT_REG, output);

        // Небольшая задержка для стабилизации
        HAL_Delay(1);

        // Прочитать состояние столбцов
        uint8_t input = 0;
        if (PCA9538_ReadReg(PCA9538_INPUT_REG, &input) == HAL_OK) {
            for (uint8_t col = 0; col < KEYBOARD_COLS; col++) {
                uint8_t bit = 4 + col;
                uint8_t pressed = !(input & (1 << bit));  // 1 = нажата

                // Обработка дребезга
                if (pressed != keyboard_state[row][col]) {
                    keyboard_state[row][col] = pressed;
                    keyboard_debounce[row][col] = now;
                } else {
                    if (now - keyboard_debounce[row][col] >= DEBOUNCE_TIME) {
                        if (pressed && !keyboard_pressed[row][col]) {
                            keyboard_pressed[row][col] = 1;  // Клавиша нажата
                        } else if (!pressed && keyboard_pressed[row][col]) {
                            keyboard_pressed[row][col] = 0;  // Клавиша отпущена
                        }
                    }
                }
            }
        }
    }

    // Вернуть все строки в высокий уровень
    PCA9538_WriteReg(PCA9538_OUTPUT_REG, 0x0F);
}

static char Keyboard_GetKey(void) {
    uint8_t pressed_count = 0;
    uint8_t last_row = 0, last_col = 0;

    // Подсчет нажатых клавиш
    for (uint8_t row = 0; row < KEYBOARD_ROWS; row++) {
        for (uint8_t col = 0; col < KEYBOARD_COLS; col++) {
            if (keyboard_pressed[row][col]) {
                pressed_count++;
                last_row = row;
                last_col = col;
            }
        }
    }

    // Если нажата не одна клавиша - игнорируем
    if (pressed_count != 1) {
        return 0;
    }

    static uint8_t key_handled[KEYBOARD_ROWS][KEYBOARD_COLS] = {0};

    // Проверяем, не обрабатывали ли уже эту клавишу
    if (key_handled[last_row][last_col]) {
        return 0;
    }

    // Помечаем клавишу как обработанную
    key_handled[last_row][last_col] = 1;

    // Сбрасываем обработку для ненажатых клавиш
    for (uint8_t row = 0; row < KEYBOARD_ROWS; row++) {
        for (uint8_t col = 0; col < KEYBOARD_COLS; col++) {
            if (!keyboard_pressed[row][col]) {
                key_handled[row][col] = 0;
            }
        }
    }

    // Возвращаем символ клавиши
    return KEYBOARD_MAP[last_row][last_col];
}


static void Buzzer_Control(uint8_t state, uint16_t frequency) {
    if (state == BUZZER_ON) {
        // Включение звука с заданной частотой
        uint32_t timer_clock = 144000000;  // Частота таймера (APB2 * 2)

        // Расчет параметров PWM для заданной частоты
        uint16_t prescaler = (timer_clock / 1000000) - 1;  // Делитель до 1 МГц
        uint32_t arr = (1000000 / frequency) - 1;           // Период для заданной частоты

        if (arr > 65535) arr = 65535;  // Ограничение для 16-битного таймера
        if (arr < 10) arr = 10;        // Минимальный период

        // Остановить PWM перед изменением настроек
        HAL_TIM_PWM_Stop(&htim1, TIM_CHANNEL_1);

        // Настройка таймера
        htim1.Instance->PSC = prescaler;      // Предделитель
        htim1.Instance->ARR = arr;            // Период
        htim1.Instance->CCR1 = arr / 2;       // Скважность 50%
        htim1.Instance->CNT = 0;              // Сброс счетчика

        // Обновить регистры
        htim1.Instance->EGR = TIM_EGR_UG;

        // Запустить PWM
        HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_1);

        // Вывод в UART для отладки
        char buf[64];
        snprintf(buf, sizeof(buf), "Buzzer ON: %d Hz\r\n", frequency);
        UART_SendString(buf);
    }
    else {
        // Выключение звука
        HAL_TIM_PWM_Stop(&htim1, TIM_CHANNEL_1);
        UART_SendString("Buzzer OFF\r\n");
    }
}
typedef struct {
    uint8_t green;
    uint8_t yellow;
    uint8_t red;
    uint16_t freq;
    char symbol;
} Pulse_t;
const Pulse_t PULSES[9] = {
      {20,  0,   0,  262, '1'},  // Зеленый 20%
      {50,  0,   0,  294, '2'},  // Зеленый 50%
      {100, 0,   0,  330, '3'},  // Зеленый 100%
      {0,   20,  0,  349, '4'},  // Желтый 20%
      {0,   50,  0,  392, '5'},  // Желтый 50%
      {0,   100, 0,  440, '6'},  // Желтый 100%
      {0,   0,   20, 494, '7'},  // Кра�?ный 20%
      {0,   0,   50, 523, '8'},  // Кра�?ный 50%
      {0,   0,   100, 587, '9'}  // Кра�?ный 100%
};
int mode = 0; // 0 - sound and pin/ 1 - pin/ 2 - sound
static int phase = 0;
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim) {
    if (htim -> Instance == TIM6){
    	phase++;
    	if (phase > 8) {
    		phase = 0;
    	}
    	if (mode < 2) {
			htim4.Instance->CCR2 = PULSES[phase].green;
			htim4.Instance->CCR3 = PULSES[phase].yellow;
			htim4.Instance->CCR4 = PULSES[phase].red;
    	}
    	if (mode == 0 || mode == 2) {
    		Buzzer_Control(BUZZER_ON, PULSES[phase].freq);
    	}

    }
}

uint8_t uart_new_game;


/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{
  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_USART6_UART_Init();
  MX_TIM6_Init();
  MX_TIM1_Init();
  MX_TIM4_Init();
  MX_I2C1_Init();
  /* USER CODE BEGIN 2 */
  Keyboard_Init();
  UART_SendString("\r\n\r\n=== RHYTHM GAME ===\r\n");
  UART_SendString("System initialized successfully!\r\n");
  UART_SendString("\r\nCommands:\r\n");
  UART_SendString("  1-9 : Key\r\n");
  UART_SendString("  +   : Change speed\r\n");
  UART_SendString("  0   : Start/Stop game\r\n");



  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  uint8_t state_game = 0;
  const uint16_t SPEED_DURATIONS[3] = {20000, 10000, 5000};
  int current_speed = 0;
  int points = 0;

  uint32_t last_scan_time = 0;

  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
//	HAL_UART_Receive(&huart6, &uart_new_game, 1, 1000);
	uint32_t current_time = HAL_GetTick();
	if (current_time - last_scan_time >= 10) {

		last_scan_time = current_time;
		Keyboard_Scan();
		char key = Keyboard_GetKey();

		if (key == '0') {
			if (state_game) {
				HAL_TIM_PWM_Stop(&htim4, TIM_CHANNEL_2);
				HAL_TIM_PWM_Stop(&htim4, TIM_CHANNEL_3);
				HAL_TIM_PWM_Stop(&htim4, TIM_CHANNEL_4);
				state_game = 0;
				HAL_TIM_Base_Stop_IT(&htim6);
				Buzzer_Control(BUZZER_OFF, 0);
				UART_SendString("points: ");
				char str[20];

				sprintf(str, "%d\r\n", points);

				UART_SendString(str);
			} else {
				points = 0;
				UART_SendString("Start game!\r\n");
				HAL_TIM_PWM_Start(&htim4, TIM_CHANNEL_2);

				HAL_TIM_PWM_Start(&htim4, TIM_CHANNEL_3);
				HAL_TIM_PWM_Start(&htim4, TIM_CHANNEL_4);
				state_game = 1;
				__HAL_TIM_SET_COUNTER(&htim6, 0);
				__HAL_TIM_SET_AUTORELOAD(&htim6, SPEED_DURATIONS[current_speed] - 1);
				HAL_TIM_Base_Start_IT(&htim6);
	//			uart_new_game = '\0';
				key = '\0';
				continue;
			}

		}
		if (state_game){
			if (key-'0' == phase+1){
				points++;
			}

		}else{
			if (key == '+') {
				current_speed++;
				current_speed %= 3;
			} else if (key == 'a') {
				mode++;
				mode %= 3;
			}
		}
	//	uart_new_game = '\0';
		key = '\0';

		}
  }

  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 15;
  RCC_OscInitStruct.PLL.PLLN = 216;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = 4;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Activate the Over-Drive mode
  */
  if (HAL_PWREx_EnableOverDrive() != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV4;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV2;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_5) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}

#ifdef  USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
