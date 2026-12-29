/* USER CODE BEGIN Header */
/**
 ******************************************************************************
 * @file           : main.c
 * @brief          : Main program body
 ******************************************************************************
 * @attention
 *
 * Copyright (c) 2026 STMicroelectronics.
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
#include "adc.h"
#include "dma.h"
#include "i2c.h"
#include "spi.h"
#include "tim.h"
#include "usart.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "task1_measurement.h"
#include "task2_calibration.h"
#include "task3_pulse.h"
#include "current_supervisor.h"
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
SysWorkMode system_mode = MODE_MEASUREMENT;
/* >>>>>>>>>>>>>>>>>>>>>>>>>>>>>>> DRV8833 <<<<<<<<<<<<<<<<<<<<<<<<<<<<<< */
DRV_HandleTypeDef hdrv1;
/* >>>>>>>>>>>>>>>>>>>>>>>>>>>>>>> LDC1101 <<<<<<<<<<<<<<<<<<<<<<<<<<<<<< */
LDC_HandleTypeDef hldc1;
/* >>>>>>>>>>>>>>>>>>>>>>>>>>>>>>> LED <<<<<<<<<<<<<<<<<<<<<<<<<<<<<< */
LED_Handle_t hled1;
LED_Handle_t hled2;
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

#define PERIPHERAL_PROBE_MS 100U
#define PERIPHERAL_RETRY_MS 2000U

static void LogInitResult(const char *module, bool ok, const char *detail) {
    UART2_Log(ok ? "INFO" : "ERROR", module, "%s %s", ok ? "READY" : "INIT_FAILED", detail);
}

/* F407 的 APB 分频不为 1 时，定时器输入时钟为 PCLK 的两倍。 */
static uint32_t TimerRate(const TIM_HandleTypeDef *timer, uint32_t pclk) {
    uint32_t clock = pclk == HAL_RCC_GetHCLKFreq() ? pclk : 2U * pclk;
    return clock / (timer->Init.Prescaler + 1U) / (timer->Init.Period + 1U);
}

static void LogAdcConfig(void) {
    /* 单通道连续转换，从 PA6 采样时间寄存器及初始化参数计算理论速率。 */
    static const uint16_t cycles[] = {3, 15, 28, 56, 84, 112, 144, 480};
    unsigned sample = cycles[(hadc1.Instance->SMPR2 & ADC_SMPR2_SMP6) >> ADC_SMPR2_SMP6_Pos];
    unsigned bits = 12U - 2U * (hadc1.Init.Resolution >> ADC_CR1_RES_Pos);
    unsigned div = 2U * (1U + (hadc1.Init.ClockPrescaler >> ADC_CCR_ADCPRE_Pos));
    uint32_t clock = HAL_RCC_GetPCLK2Freq() / div;
    UART2_Log("INFO", "ADC1", "CONFIGURED pin=PA6 channel=6 bits=%u dma=circular", bits);
    UART2_Log("INFO", "ADC1", "clock_hz=%lu sample_cycles=%u rate_sps=%.2f",
              (unsigned long)clock, sample, (double)clock / (sample + bits));
    UART2_Log("INFO", "INA241A5", "CONFIGURED gain=%u shunt_mohm=%u zero_mv=%u",
              CURRENT_INA241_GAIN, CURRENT_SHUNT_MOHM, CURRENT_VREF_MV / 2U);
}

/* MX 初始化失败时由 Error_Handler 接管。这里仅报告已完成的外设配置。 */
static void LogHardwareConfig(void) {
    UART2_Log("INFO", "SYSTEM", "INITIALIZING sysclk_hz=%lu", (unsigned long)HAL_RCC_GetSysClockFreq());
    UART2_Log("INFO", "GPIO", "CONFIGURED");
    UART2_Log("INFO", "DMA", "CONFIGURED");
    uint32_t pclk1 = HAL_RCC_GetPCLK1Freq();
    uint32_t pclk2 = HAL_RCC_GetPCLK2Freq();
    uint32_t spi_div = 2U << (hspi2.Init.BaudRatePrescaler >> SPI_CR1_BR_Pos);
    UART2_Log("INFO", "I2C1", "CONFIGURED device=OLED clock_hz=%lu", (unsigned long)hi2c1.Init.ClockSpeed);
    UART2_Log("INFO", "SPI2", "CONFIGURED device=LDC1101 clock_hz=%lu", (unsigned long)(pclk1 / spi_div));
    UART2_Log("INFO", "TIM1", "CONFIGURED tick_hz=%lu role=excitation", (unsigned long)TimerRate(&htim1, pclk2));
    UART2_Log("INFO", "TIM2", "CONFIGURED carrier_hz=%lu role=PWM", (unsigned long)TimerRate(&htim2, pclk1));
    UART2_Log("INFO", "TIM3", "CONFIGURED tick_hz=%lu role=ui", (unsigned long)TimerRate(&htim3, pclk1));
    UART2_Log("INFO", "TIM4", "CONFIGURED tick_hz=%lu role=scan", (unsigned long)TimerRate(&htim4, pclk1));
    UART2_Log("INFO", "TIM5", "CONFIGURED tick_hz=%lu", (unsigned long)TimerRate(&htim5, pclk1));
    UART2_Log("INFO", "USART2", "CONFIGURED baud=%lu role=control", (unsigned long)huart2.Init.BaudRate);
    UART2_Log("INFO", "USART3", "CONFIGURED baud=%lu role=measurement", (unsigned long)huart3.Init.BaudRate);
    UART2_Log("INFO", "USART6", "CONFIGURED baud=%lu role=%s", (unsigned long)huart6.Init.BaudRate,
              CURRENT_SUPERVISOR_RAW_ADC ? "raw_adc" : "current");
    LogAdcConfig();
}

static const char *Peripherals_Probe(uint32_t *last_probe, const char **module) {
    *module = "DRV8833";
    if (Oscillate_GetState() == OSCILLATE_START_FAULT) {
        return "START_FAILED nFAULT=low pwm=blocked";
    }
    if (DRV_FaultActive(&hdrv1)) {
        return "FAULT nFAULT=low pin=PA7";
    }
    uint32_t now = HAL_GetTick();
    if (now - *last_probe < PERIPHERAL_PROBE_MS) {
        return NULL;
    }
    /* DMA 刷新期间暂缓 I2C 探测，超时后按总线异常处理。 */
    if (HAL_I2C_GetState(&hi2c1) != HAL_I2C_STATE_READY && now - *last_probe < PERIPHERAL_PROBE_MS + 100U) {
        return NULL;
    }
    /* 串口命令也会访问 SPI，探测期间延后 USART2 中断。 */
    HAL_NVIC_DisableIRQ(USART2_IRQn);
    bool connected = ldc1101_isConnected(&hldc1);
    HAL_NVIC_EnableIRQ(USART2_IRQn);
    if (!connected) {
        *module = "LDC1101";
        return "PROBE_FAILED bus=SPI2";
    }
    *last_probe = now;
    *module = "OLED";
    return OLED_Probe() == HAL_OK ? NULL : "PROBE_FAILED bus=I2C1";
}

/* SPI2 仅连接 LDC1101。重建总线时保持片选无效，配置后恢复采样使用的分频。 */
static bool LDC_Configure(void) {
    uint32_t prescaler = hspi2.Init.BaudRatePrescaler;
    HAL_GPIO_WritePin(LDC1_hardware.cs_port, LDC1_hardware.cs_pin, GPIO_PIN_SET);
    __HAL_RCC_SPI2_FORCE_RESET();
    __HAL_RCC_SPI2_RELEASE_RESET();
    hspi2.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_32;
    bool ready = false;
    if (HAL_SPI_Init(&hspi2) != HAL_OK) {
        UART2_Log("ERROR", "SPI2", "INIT_FAILED phase=configure");
    } else {
        HAL_Delay(2U);
        if (ldc1101_init(&hldc1, &LDC1_hardware) != DEVICE_OK) {
            UART2_Log("ERROR", "LDC1101", "INIT_FAILED bus=SPI2");
        } else if (ldc1101_writeConfig(&hldc1, LDC_LHR_cfg, LDC_LHR_cfg_size) != DEVICE_OK) {
            UART2_Log("ERROR", "LDC1101", "CONFIG_FAILED reg=0x%02X expected=0x%02X raw=0x%02X HAL=%u",
                      (unsigned)hldc1.config_check.reg, (unsigned)hldc1.config_check.expected,
                      (unsigned)hldc1.config_check.actual, (unsigned)hldc1.config_check.status);
        } else {
            ready = true;
        }
    }
    hspi2.Init.BaudRatePrescaler = prescaler;
    if (HAL_SPI_Init(&hspi2) != HAL_OK) {
        UART2_Log("ERROR", "SPI2", "INIT_FAILED phase=restore_clock");
        return false;
    }
    return ready;
}

static bool Peripherals_InitOnce(uint32_t *blink_ms) {
    *blink_ms = 1000U;
    if (BSP_DRV_Init(&hdrv1, &DRV1_hardware) != DEVICE_OK) {
        UART2_Log("ERROR", "DRV8833", "INIT_FAILED invalid configuration");
        return false;
    }
    if (DRV_FaultActive(&hdrv1)) {
        UART2_Log("ERROR", "DRV8833", "INIT_FAILED nFAULT=low pin=PA7");
        return false;
    }
    UART2_Log("INFO", "DRV8833", "CONFIGURED nFAULT=%s", DRV_FaultMonitoringEnabled() ? "enabled" : "disabled");
    if (OLED_Probe() != HAL_OK) {
        UART2_Log("ERROR", "OLED", "PROBE_FAILED bus=I2C1");
        HAL_I2C_DeInit(&hi2c1);
        MX_I2C1_Init();
        OLED_ClearDMAFlag();
        return false;
    }
    if (!LDC_Configure()) {
        *blink_ms = 500U;
        return false;
    }
    OLED_Init();
    OLED_Clear();
    OLED_Display_On();
    bool driver_ok = !DRV_FaultActive(&hdrv1);
    bool ldc_ok = ldc1101_isConnected(&hldc1);
    bool oled_ok = OLED_Probe() == HAL_OK;
    if (!driver_ok) {
        UART2_Log("ERROR", "DRV8833", "FAULT nFAULT=low pin=PA7");
    }
    LogInitResult("OLED", oled_ok, "bus=I2C1");
    if (ldc_ok) {
        /* 一次读回两个字节，速率与寄存器报告使用同一个 RCOUNT。 */
        uint16_t rc = ldc1101_getLHRRCount(&hldc1);
        if (rc == 0U) {
            UART2_Log("ERROR", "LDC1101", "READBACK_FAILED RCOUNT=0x0000");
            return false;
        }
        UART2_Log("INFO", "LDC1101", "READY bus=SPI2 ref_hz=%lu rate_sps=%.2f",
                  (unsigned long)REF_CLK_HZ, ldc1101_rateFromRCount(rc));
        UART2_Log("INFO", "LDC1101", "RCOUNT=0x%04X LSB[0x%02X]=0x%02X MSB[0x%02X]=0x%02X",
                  (unsigned)rc, _LDC1101_REG_LHR_RCOUNT_LSB, (unsigned)(rc & 0xFFU),
                  _LDC1101_REG_LHR_RCOUNT_MSB, (unsigned)(rc >> 8));
    } else {
        UART2_Log("ERROR", "LDC1101", "PROBE_FAILED bus=SPI2");
    }
    return driver_ok && ldc_ok && oled_ok;
}

static void Peripherals_WaitReady(void) {
    uint32_t blink_ms;
    while (!Peripherals_InitOnce(&blink_ms)) {
        LEDCtl_Blink(LEDCTL_ERROR, blink_ms, blink_ms);
        UART2_Log("WARN", "SYSTEM", "RETRY_WAIT delay_ms=%u", PERIPHERAL_RETRY_MS);
        HAL_Delay(PERIPHERAL_RETRY_MS);
    }
    LEDCtl_Off(LEDCTL_ERROR);
}

static void Application_Init(void) {
    //*------------- Service Initialization -------------*//
    Oscillate_Init();
    LHRSample_Init();

    //*------------- Application Initialization -------------*//
    switch (system_mode) {
        case MODE_MEASUREMENT:
            Task1_Measurement_Init();
            break;
        case MODE_CALIBRATION:
            Task2_Calibration_Init();
            break;
        case MODE_PULSE_FEEDBACK:
            Task3_Pulse_Init();
            break;
        default:
            break;
    }
}

static void LogSystemState(bool ready) {
    const char *mode = "unknown";
    switch (system_mode) {
        case MODE_MEASUREMENT:    mode = "measurement"; break;
        case MODE_CALIBRATION:    mode = "calibration"; break;
        case MODE_PULSE_FEEDBACK: mode = "pulse_feedback"; break;
        default: ready = false; break;
    }
    UART2_Log("INFO", "APP", "MODE name=%s", mode);
    UART2_Log("INFO", "OSCILLATE", "STOPPED set_hz=%.2f forward_pct=%.1f", Oscillate_GetFreq(), Oscillate_GetDutyRatio());
    UART2_Log("INFO", "SCAN", "start_hz=%.2f end_hz=%.2f step_hz=%.2f hold_ms=%lu",
              freq_config->freq_scan_start, freq_config->freq_scan_end, freq_config->freq_scan_step,
              (unsigned long)freq_config->freq_scan_hold_ms);
    UART2_Log(ready ? "INFO" : "WARN", "SYSTEM", "%s", ready ? "STANDBY" : "DEGRADED");
}

/* USER CODE END 0 */

/**
 * @brief  The application entry point.
 * @retval int
 */
int main(void) {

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
    MX_DMA_Init();
    MX_I2C1_Init();
    MX_SPI2_Init();
    MX_TIM2_Init();
    MX_USART2_UART_Init();
    MX_USART3_UART_Init();
    MX_TIM1_Init();
    MX_TIM3_Init();
    MX_TIM4_Init();
    MX_ADC1_Init();
    MX_USART6_UART_Init();
    MX_TIM5_Init();
    /* USER CODE BEGIN 2 */
    LogHardwareConfig();
    bool hardware_ok = true;
#if CURRENT_SUPERVISOR_RAW_ADC
    hardware_ok = CurrentSupervisor_Start();
    LogInitResult("ADC1", hardware_ok, "mode=raw_adc");
#else
    UART2_Log("INFO", "CURRENT", "STANDBY trigger=oscillation ua_per_count=%u", CURRENT_TX_UNIT_UA);
#endif
    buttons_init();
    UART2_Log("INFO", "BUTTONS", "CONFIGURED");

    bool run_led_ok = LED_Init(&hled1, &LED1_hardware);
    bool error_led_ok = LED_Init(&hled2, &LED2_hardware);
    LEDCtl_Bind(LEDCTL_RUN, &hled1);
    LEDCtl_Bind(LEDCTL_ERROR, &hled2);
    LogInitResult("LED_RUN", run_led_ok, "pin=PB2");
    LogInitResult("LED_ERROR", error_led_ok, "pin=PD0");

    bool tick_ok = HAL_TIM_Base_Start_IT(&htim3) == HAL_OK;
    LogInitResult("TIM3", tick_ok, "role=ui_tick");
    hardware_ok = hardware_ok && run_led_ok && error_led_ok && tick_ok;

    Peripherals_WaitReady();
    Application_Init();

    bool rx_ok = HAL_UART_Receive_DMA(&huart2, (uint8_t *)UART2_RX_DMA_buffer[UART2_RX_activeBuffer], MSG_LEN) == HAL_OK;
    __HAL_UART_ENABLE_IT(&huart2, UART_IT_IDLE);
    LogInitResult("USART2", rx_ok, "role=command_rx mode=DMA+IDLE");
    hardware_ok = hardware_ok && rx_ok;
    Command_SetEnabled(true);
    LogSystemState(hardware_ok);
    uint32_t last_probe = HAL_GetTick();
    /* USER CODE END 2 */

    /* Infinite loop */
    /* USER CODE BEGIN WHILE */
    while (1) {
        CurrentSupervisor_ProcessStop();
        const char *module;
        const char *fault = Peripherals_Probe(&last_probe, &module);
        if (fault != NULL) {
            Command_SetEnabled(false);
            Oscillate_Stop();
            LHRSample_Stop();
            LEDCtl_Off(LEDCTL_RUN);
            LEDCtl_Blink(LEDCTL_ERROR, 500, 500);
            UART2_TX_send = false;
            UART2_Log("ERROR", module, "%s", fault);
            UART2_Log("WARN", "SYSTEM", "RECOVERING commands=disabled delay_ms=%u", PERIPHERAL_RETRY_MS);
            HAL_Delay(PERIPHERAL_RETRY_MS);
            Peripherals_WaitReady();
            /* 丢弃中断的测量，恢复到当前模式待机，等待重新触发。 */
            Application_Init();
            last_probe = HAL_GetTick();
            Command_SetEnabled(true);
            LogSystemState(hardware_ok);
            continue;
        }
        if (system_mode == MODE_MEASUREMENT) {
            Task1_Measurement_Run();
        } else if (system_mode == MODE_CALIBRATION) {
            Task2_Calibration_Run();
        } else if (system_mode == MODE_PULSE_FEEDBACK) {
            Task3_Pulse_Run();
        }
        if (Oscillate_GetState() == OSCILLATE_START_FAULT) {
            continue; /* 立即回到故障处理，避免按键切换模式覆盖启动失败状态。 */
        }
        if (OLED_GetUpdatePending()) {
            OLED_Update(system_mode);
        }
        if (Button_GetScanPending()) {
            Button_ClearScanPending();
            button_ticks();
        }
        /* UART2 Transmission */
        if (UART2_TX_send) {
            HAL_UART_Transmit(&huart2, (uint8_t *)UART2_TX_buffer, strlen(UART2_TX_buffer), 0x0100);
            UART2_TX_send = false;
            memset(UART2_TX_buffer, 0, MSG_LEN);
        }
    }

    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */

    /* USER CODE END 3 */
}

/**
 * @brief System Clock Configuration
 * @retval None
 */
void SystemClock_Config(void) {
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
    RCC_OscInitStruct.HSEState       = RCC_HSE_ON;
    RCC_OscInitStruct.PLL.PLLState   = RCC_PLL_ON;
    RCC_OscInitStruct.PLL.PLLSource  = RCC_PLLSOURCE_HSE;
    RCC_OscInitStruct.PLL.PLLM       = 8;
    RCC_OscInitStruct.PLL.PLLN       = 336;
    RCC_OscInitStruct.PLL.PLLP       = RCC_PLLP_DIV2;
    RCC_OscInitStruct.PLL.PLLQ       = 4;
    if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK) {
        Error_Handler();
    }

    /** Initializes the CPU, AHB and APB buses clocks
     */
    RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    RCC_ClkInitStruct.SYSCLKSource   = RCC_SYSCLKSOURCE_PLLCLK;
    RCC_ClkInitStruct.AHBCLKDivider  = RCC_SYSCLK_DIV1;
    RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV4;
    RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV2;

    if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_5) != HAL_OK) {
        Error_Handler();
    }
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

/**
 * @brief  This function is executed in case of error occurrence.
 * @retval None
 */
void Error_Handler(void) {
    /* USER CODE BEGIN Error_Handler_Debug */
    /* User can add his own implementation to report the HAL error return state */
    __disable_irq();
    while (1) {
    }
    /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
 * @brief  Reports the name of the source file and the source line number
 *         where the assert_param error has occurred.
 * @param  file: pointer to the source file name
 * @param  line: assert_param error line source number
 * @retval None
 */
void assert_failed(uint8_t *file, uint32_t line) {
    /* USER CODE BEGIN 6 */
    /* User can add his own implementation to report the file name and line number,
       ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
    /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
