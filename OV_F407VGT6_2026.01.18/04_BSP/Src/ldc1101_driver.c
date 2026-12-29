#include "ldc1101_driver.h"
#include "stdlib.h"

#define LDC_SPI_TIMEOUT_MS 10U

bool ldc1101_isConnected(LDC_HandleTypeDef *hldc) {
    return ldc1101_readByte(hldc, _LDC1101_REG_CHIP_ID) == 0xD4U;
}

DEVICE_StatusTypeDef ldc1101_init(LDC_HandleTypeDef *hldc,const LDC_InitTypeDef *init) {
    if (hldc == NULL || init == NULL) {
        return DEVICE_ERROR;
    }
    hldc->hspi        = init->hspi;
    hldc->cs_port     = init->cs_port;
    hldc->cs_pin      = init->cs_pin;
    hldc->power_state = LDC_SLEEP;
    hldc->mode        = LDC_DEFAULT;
    if (!ldc1101_isConnected(hldc)) {
        return DEVICE_ERROR;
    }
    return DEVICE_OK;
}

// SPI写单个寄存器
void ldc1101_writeByte(LDC_HandleTypeDef *hldc, uint8_t addr, uint8_t _data) {
    uint8_t writeReg[2] = {addr & 0x7F, _data};

    HAL_GPIO_WritePin(hldc->cs_port, hldc->cs_pin, GPIO_PIN_RESET);
    HAL_SPI_Transmit(hldc->hspi, writeReg, 2, LDC_SPI_TIMEOUT_MS);
    HAL_GPIO_WritePin(hldc->cs_port, hldc->cs_pin, GPIO_PIN_SET);
}
// SPI顺序写多个寄存器（起始地址自动递增）
void ldc1101_writeBurst(LDC_HandleTypeDef *hldc, uint8_t start_addr, uint8_t *data, uint8_t len) {
    if (((start_addr + len - 1U) > 0x3FU) || (len > _LDC1101_REG_WRITE_READ) || (len == 0U)) {
        return;
    }
    uint8_t tx_data[_LDC1101_REG_WRITE_READ + 1];
    tx_data[0] = start_addr & 0x7FU;

    for (uint8_t i = 0; i < len; i++) {
        tx_data[i + 1U] = data[i];
    }
    HAL_GPIO_WritePin(hldc->cs_port, hldc->cs_pin, GPIO_PIN_RESET);
    HAL_SPI_Transmit(hldc->hspi, tx_data, len + 1U, LDC_SPI_TIMEOUT_MS);
    HAL_GPIO_WritePin(hldc->cs_port, hldc->cs_pin, GPIO_PIN_SET);
}

// SPI读单个寄存器
uint8_t ldc1101_readByte(LDC_HandleTypeDef *hldc, uint8_t addr) {
    uint8_t tx_data[2];
    uint8_t rx_data[2];

    tx_data[0] = 0x80 | addr;
    tx_data[1] = 0x00;

    HAL_GPIO_WritePin(hldc->cs_port, hldc->cs_pin, GPIO_PIN_RESET);
    HAL_StatusTypeDef status = HAL_SPI_TransmitReceive(hldc->hspi, tx_data, rx_data, 2, LDC_SPI_TIMEOUT_MS);
    HAL_GPIO_WritePin(hldc->cs_port, hldc->cs_pin, GPIO_PIN_SET);

    return status == HAL_OK ? rx_data[1] : 0xFFU;
}
// SPI顺序读多个寄存器（起始地址自动递增）
void ldc1101_readBurst(LDC_HandleTypeDef *hldc, uint8_t start_addr, uint8_t *out_data, uint8_t len) {
    if (((start_addr + len - 1U) > 0x3FU) || (len > _LDC1101_REG_TOTAL) || (len == 0U)) {
        return;
    }
    uint8_t tx_data[_LDC1101_REG_TOTAL + 1] = {0};
    uint8_t rx_data[_LDC1101_REG_TOTAL + 1] = {0};

    tx_data[0] = 0x80 | start_addr;

    HAL_GPIO_WritePin(hldc->cs_port, hldc->cs_pin, GPIO_PIN_RESET);
    HAL_SPI_TransmitReceive(hldc->hspi, tx_data, rx_data, len + 1U, LDC_SPI_TIMEOUT_MS);
    HAL_GPIO_WritePin(hldc->cs_port, hldc->cs_pin, GPIO_PIN_SET);

    for (uint8_t i = 0; i < len; i++) {
        out_data[i] = rx_data[i + 1U];
    }
}

DEVICE_StatusTypeDef ldc1101_setPowerMode(LDC_HandleTypeDef *hldc, uint8_t mode) {
    switch (mode) {
        case _LDC1101_FUNC_MODE_ACTIVE_CONVERSION_MODE:
            ldc1101_writeByte(hldc, _LDC1101_REG_CFG_POWER_STATE, mode);
            hldc->power_state = LDC_ACTIVE;
            break;
        case _LDC1101_FUNC_MODE_SLEEP_MODE:
            ldc1101_writeByte(hldc, _LDC1101_REG_CFG_POWER_STATE, mode);
            hldc->power_state = LDC_SLEEP;
            break;
        case _LDC1101_FUNC_MODE_SHUTDOWN_MODE:
            ldc1101_writeByte(hldc, _LDC1101_REG_CFG_POWER_STATE, mode);
            hldc->power_state = LDC_SHUTDOWN;
            break;
        default:
            return DEVICE_ERROR;
    }
    return DEVICE_OK;
}

/* 配置阶段使用全双工传输，写操作也读走接收数据，保留 HAL 返回值。 */
static bool configTransfer(LDC_HandleTypeDef *hldc, uint8_t reg, uint8_t expected, bool read) {
    uint8_t tx[2] = {read ? (uint8_t)(reg | 0x80U) : reg, read ? 0U : expected};
    uint8_t rx[2] = {0};
    hldc->config_check.reg      = reg;
    hldc->config_check.expected = expected;
    HAL_GPIO_WritePin(hldc->cs_port, hldc->cs_pin, GPIO_PIN_RESET);
    hldc->config_check.status = HAL_SPI_TransmitReceive(hldc->hspi, tx, rx, 2U, LDC_SPI_TIMEOUT_MS);
    HAL_GPIO_WritePin(hldc->cs_port, hldc->cs_pin, GPIO_PIN_SET);
    hldc->config_check.actual = rx[1];
    return hldc->config_check.status == HAL_OK;
}

static bool waitRegister(LDC_HandleTypeDef *hldc, uint8_t reg, uint8_t mask, uint8_t expected, uint32_t timeout_ms) {
    uint32_t start = HAL_GetTick();
    do {
        if (!configTransfer(hldc, reg, expected, true)) {
            return false;
        }
        if ((hldc->config_check.actual & mask) == expected) {
            return true;
        }
        HAL_Delay(1U);
    } while (HAL_GetTick() - start < timeout_ms);
    return false;
}

DEVICE_StatusTypeDef ldc1101_writeConfig(LDC_HandleTypeDef *hldc, const LDC_RegConfig_t *cfg, uint16_t cfg_size) {
    if (hldc == NULL || cfg == NULL || cfg_size == 0) {
        return DEVICE_ERROR;
    }
    /* CHIP_ID 可读时上电复位仍可能未结束。先等 STATUS.POR_READ 清零，再确认休眠。 */
    if (!waitRegister(hldc, _LDC1101_REG_RP_L_MEASUREMENT_STATUS, 0x01U, 0U, 100U) ||
        !configTransfer(hldc, _LDC1101_REG_CFG_POWER_STATE, LDC_SLEEP, false) ||
        !waitRegister(hldc, _LDC1101_REG_CFG_POWER_STATE, 0x03U, LDC_SLEEP, 20U)) {
        return DEVICE_ERROR;
    }
    hldc->power_state = LDC_SLEEP;
    for (uint16_t i = 0; i < cfg_size; i++) {
        if (!configTransfer(hldc, cfg[i].reg, cfg[i].value, false)) {
            return DEVICE_ERROR;
        }
    }
    /* 两个字节都写完再校验，避免在更新 RCOUNT 的中途读回。 */
    for (uint16_t i = 0; i < cfg_size; i++) {
        if ((cfg[i].reg == _LDC1101_REG_LHR_RCOUNT_LSB || cfg[i].reg == _LDC1101_REG_LHR_RCOUNT_MSB) &&
            !waitRegister(hldc, cfg[i].reg, 0xFFU, cfg[i].value, 10U)) {
            return DEVICE_ERROR;
        }
    }
    return DEVICE_OK;
}

// 进入 LHR 模式
void ldc1101_goTo_Lmode(LDC_HandleTypeDef *hldc) {
    ldc1101_writeByte(hldc, _LDC1101_REG_CFG_ADDITIONAL_DEVICE, 0x01);
    ldc1101_writeByte(hldc, _LDC1101_REG_AMPLITUDE_CONTROL_REQUIREMENT, 0x01);
    hldc->mode = LDC_MODE_LHR;
}

// 进入 RP+L 模式
void ldc1101_goTo_RPmode(LDC_HandleTypeDef *hldc) {
    ldc1101_writeByte(hldc, _LDC1101_REG_CFG_ADDITIONAL_DEVICE, 0x02);
    ldc1101_writeByte(hldc, _LDC1101_REG_AMPLITUDE_CONTROL_REQUIREMENT, 0x00);
    hldc->mode = LDC_MODE_RPL;
}

// 设置采样率
bool ldc1101_setLHRSampleRate(LDC_HandleTypeDef *hldc, float sample_rate) {
    if (hldc == NULL || sample_rate < 15.0f || sample_rate > 1.83908e5f) {
        return false;
    }
    ldc1101_setPowerMode(hldc, LDC_SLEEP);
    if (ldc1101_readByte(hldc, _LDC1101_REG_CFG_POWER_STATE) == _LDC1101_FUNC_MODE_SLEEP_MODE) {
        float T_sample         = 1.0f / sample_rate;
        float T_conv           = T_sample - 55.0f / REF_CLK_HZ;             // 减去参考周期时间
        uint16_t rcount        = (uint16_t)((T_conv * REF_CLK_HZ) / 16.0f); // 计算RCOUNT值
        uint8_t rcount_data[2] = {rcount & 0xFF, (rcount >> 8) & 0xFF};
        ldc1101_writeBurst(hldc, _LDC1101_REG_LHR_RCOUNT_LSB, rcount_data, 2);
        return true;
    }else{
        return false;
    }
}

// 读取 Rp 数据
uint16_t ldc1101_getRPData(LDC_HandleTypeDef *hldc) {
    uint8_t data[2];
    ldc1101_readBurst(hldc, _LDC1101_REG_RP_DATA_LSB, data, 2);
    return ((uint16_t)data[0]) | ((uint16_t)data[1] << 8);
}

// 读取 L 数据
uint16_t ldc1101_getLData(LDC_HandleTypeDef *hldc) {
    uint8_t data[2];
    ldc1101_readBurst(hldc, _LDC1101_REG_L_DATA_LSB, data, 2);
    return ((uint16_t)data[0]) | ((uint16_t)data[1] << 8);
}

// 读取 LHR 数据
uint32_t ldc1101_getLHRData(LDC_HandleTypeDef *hldc) {
    uint8_t data[3];
    ldc1101_readBurst(hldc, _LDC1101_REG_LHR_DATA_LSB, data, 3);
    return ((uint32_t)data[0]) | ((uint32_t)data[1] << 8) | ((uint32_t)data[2] << 16);
}

// 获取采样率（十六进制格式）
uint16_t ldc1101_getLHRRCount(LDC_HandleTypeDef *hldc) {
    uint16_t rcount;
    ldc1101_readBurst(hldc, _LDC1101_REG_LHR_RCOUNT_LSB, (uint8_t *)&rcount, 2);
    return rcount;
}

// 获取采样率(十进制格式)
float ldc1101_getLHRSampleRate(LDC_HandleTypeDef *hldc) {
    return ldc1101_rateFromRCount(ldc1101_getLHRRCount(hldc));
}

float ldc1101_rateFromRCount(uint16_t rcount) {
    float conv_cycles = (float)(rcount * 16U + 55U); // RCOUNT*16 + 55 reference cycles
    return REF_CLK_HZ / conv_cycles;
}