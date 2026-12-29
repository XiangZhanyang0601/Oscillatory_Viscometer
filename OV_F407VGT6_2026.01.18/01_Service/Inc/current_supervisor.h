#ifndef CURRENT_SUPERVISOR_H
#define CURRENT_SUPERVISOR_H

#include <stdbool.h>
#include <stdint.h>

/* 1：上电持续发送 PA6 原始码（uint16，0~4095）。
 * 0：仅振动时发送有符号电流（int16，每计数 10 μA）。仅改变串口输出，APP 接口仍返回 μA。 */
#ifndef CURRENT_SUPERVISOR_RAW_ADC
    #define CURRENT_SUPERVISOR_RAW_ADC 0
#endif

/* 电流传感器配置，初始化报告与采样换算共用。 */
#define CURRENT_SHUNT_MOHM 100U
#define CURRENT_INA241_GAIN 200U
#define CURRENT_TX_UNIT_UA 10U
#define CURRENT_VREF_MV 3300U

/* 原始码模式下 Start 可重复调用，忽略振动服务发出的 Stop。 */
bool CurrentSupervisor_Start(void);
void CurrentSupervisor_Stop(void);
/* 主循环处理定时器中断请求的 DMA 清理。 */
void CurrentSupervisor_ProcessStop(void);
/* 扣除 INA241A5 固定 1.65 V 偏置后的有符号电流（μA），每 256 点更新一次。未采样或首块未完成时返回 false。 */
bool CurrentSupervisor_GetLatest_uA(int32_t *current_uA);
uint32_t CurrentSupervisor_GetDroppedFrames(void);

/* 由 USART6 发送完成和错误回调调用。 */
void CurrentSupervisor_TxDoneISR(bool success);

#endif
