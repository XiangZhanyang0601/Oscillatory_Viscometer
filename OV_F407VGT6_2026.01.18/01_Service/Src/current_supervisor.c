#include "current_supervisor.h"
#include "adc.h"
#include "oscillate.h"
#include "usart.h"

#define VREF_MV        3300U
#define SHUNT_MOHM     100U
#define TX_UNIT_UA     10U
#define ADC_MAX_CODE   4095U
#define INA241_GAIN    200U
#define BLOCK_POINTS   256U
#define FRAME_BYTES    (2U * BLOCK_POINTS + 2U)

/* PCLK2 / 8 / (480 + 12) = 21.34 kSPS。每 11.996 ms 产生一帧，发送耗时 5.14 ms。 */
static uint16_t samples[2 * BLOCK_POINTS] __attribute__((aligned(4)));
static uint8_t frames[2][FRAME_BYTES];
/* ADC DMA、TX DMA 和 USART6 的抢占优先级相同，队列只在这些中断中修改。
 * count 包含正在发送的一帧，只有发送结束后才能复用 head。 */
static uint8_t head;
static uint8_t count;
static volatile uint32_t dropped;
static volatile int32_t latest_uA;
static volatile bool valid;
static volatile enum { MONITOR_OFF, MONITOR_RUNNING, MONITOR_STOPPING } state;

/* REF1 与 ADC 参考电压同为 3.3 V，REF2 接地，零电流对应 1.65 V。
 * 用两倍码值保留 2047.5 的半码零点，仅扣除固定偏置，不跟踪波形均值。 */
static int32_t CurrentCounts(uint16_t code, int32_t unit_uA) {
    const int32_t full_scale_uA = (VREF_MV * 500000U) / (INA241_GAIN * SHUNT_MOHM);
    const int32_t max_code = ADC_MAX_CODE;
    int32_t scaled = (2 * (int32_t)code - max_code) * full_scale_uA;
    /* 100 mΩ 时满量程 ±82500 μA。APP 用 1 μA，串口用 10 μA，分别直接舍入。 */
    int32_t divisor = max_code * unit_uA;
    int32_t rounding = scaled >= 0 ? divisor / 2 : -(divisor / 2);
    return (scaled + rounding) / divisor;
}

static void StartTx(void) {
    /* TIM1/TIM4 可抢占 DMA 回调，停振不能插进状态检查与启动 TX 之间。 */
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    if (state == MONITOR_RUNNING && HAL_UART_Transmit_DMA(&huart6, frames[head], FRAME_BYTES) != HAL_OK) {
        ++dropped;
        count = 0U;
    }
    __set_PRIMASK(mask);
}

void CurrentSupervisor_TxDoneISR(bool success) {
    if (state != MONITOR_RUNNING || count == 0U) {
        return;
    }
    if (!success) {
        ++dropped;
    }
    head ^= 1U;
    if (--count != 0U) {
        StartTx();
    }
}

static void Publish(const uint16_t *block) {
    if (state != MONITOR_RUNNING) {
        return;
    }
    latest_uA = CurrentCounts(block[BLOCK_POINTS - 1U], 1);
    valid = true;
    if (count == 2U) {
        ++dropped;
        return;
    }
    /* AA + 256 个小端 16 位采样点 + FF。原始码不做偏置校正、换算或滤波。 */
    uint8_t *frame = frames[head ^ count];
    frame[0] = 0xAAU;
    for (uint32_t i = 0; i < BLOCK_POINTS; ++i) {
#if CURRENT_SUPERVISOR_RAW_ADC
        uint16_t bits = block[i];
#else
        uint16_t bits = (uint16_t)CurrentCounts(block[i], TX_UNIT_UA);
#endif
        frame[2U * i + 1U] = (uint8_t)bits;
        frame[2U * i + 2U] = (uint8_t)(bits >> 8);
    }
    frame[FRAME_BYTES - 1U] = 0xFFU;
    if (++count == 1U) {
        StartTx();
    }
}

void HAL_ADC_ConvHalfCpltCallback(ADC_HandleTypeDef *hadc) {
    if (hadc == &hadc1) {
        Publish(samples);
    }
}

void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc) {
    if (hadc == &hadc1) {
        Publish(samples + BLOCK_POINTS);
    }
}

void CurrentSupervisor_ProcessStop(void) {
    if (state != MONITOR_STOPPING) {
        return;
    }
    HAL_ADC_Stop_DMA(&hadc1);
    HAL_UART_AbortTransmit(&huart6);
    count = 0U;
    head = 0U;
    valid = false;
    state = MONITOR_OFF;
}

void CurrentSupervisor_Stop(void) {
#if CURRENT_SUPERVISOR_RAW_ADC
    /* 调试时保留停振前后的连续数据，扫频结束和外设重试也不关 ADC。 */
    return;
#else
    if (state == MONITOR_RUNNING) {
        state = MONITOR_STOPPING;
        /* 立即停止转换和 TX 搬运。HAL 的阻塞式清理只在主循环执行。 */
        __HAL_ADC_DISABLE(&hadc1);
        __HAL_DMA_DISABLE(huart6.hdmatx);
    }
    if (__get_IPSR() == 0U) {
        CurrentSupervisor_ProcessStop();
    }
#endif
}

/* 在 PWM 开启前做一次预转换，仅用于 ADC 启动稳定，不参与零点计算。 */
static bool PrimeADC(void) {
    CLEAR_BIT(hadc1.Instance->CR2, ADC_CR2_CONT);
    bool ready = HAL_ADC_Start(&hadc1) == HAL_OK && HAL_ADC_PollForConversion(&hadc1, 1U) == HAL_OK;
    if (ready) {
        (void)HAL_ADC_GetValue(&hadc1);
    } else {
        HAL_ADC_Stop(&hadc1);
    }
    SET_BIT(hadc1.Instance->CR2, ADC_CR2_CONT);
    return ready;
}

static bool SamplingRequested(void) {
#if CURRENT_SUPERVISOR_RAW_ADC
    return true;
#else
    return Oscillate_GetState() == OSCILLATE_RUNNING;
#endif
}

bool CurrentSupervisor_Start(void) {
    CurrentSupervisor_ProcessStop();
    if (state != MONITOR_OFF || !SamplingRequested()) {
        return state == MONITOR_RUNNING;
    }
    if (!PrimeADC()) {
        return false;
    }
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    if (SamplingRequested()) {
        state = HAL_ADC_Start_DMA(&hadc1, (uint32_t *)samples, 2U * BLOCK_POINTS) == HAL_OK
                    ? MONITOR_RUNNING : MONITOR_STOPPING;
    } else {
        state = MONITOR_STOPPING;
    }
    __set_PRIMASK(mask);
    CurrentSupervisor_ProcessStop();
    return state == MONITOR_RUNNING;
}

bool CurrentSupervisor_GetLatest_uA(int32_t *current_uA) {
    if (state != MONITOR_RUNNING || !valid || current_uA == NULL) {
        return false;
    }
    *current_uA = latest_uA;
    return true;
}

uint32_t CurrentSupervisor_GetDroppedFrames(void) {
    return dropped;
}
