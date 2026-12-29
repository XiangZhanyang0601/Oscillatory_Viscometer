/*
 * oled.h
 *
 *  Created on: 2022年8月16日
 *      Author: HP
 */

#ifndef OLED_DRIVER_H_
    #define OLED_DRIVER_H_

    #ifdef __cplusplus
extern "C" {
    #endif

    #include "stm32f4xx_hal.h"
    #include "oledfont.h"

    #define OLED_TEXT_SIZE_12 12U
    #define OLED_TEXT_SIZE_16 16U
extern I2C_HandleTypeDef hi2c1;

void WriteCmd(void);
void OLED_WR_CMD(uint8_t cmd);
void OLED_WR_DATA(uint8_t data);
HAL_StatusTypeDef OLED_Probe(void);
void OLED_Init(void);
void OLED_Clear(void);
void OLED_Refresh_DMA(void);
void OLED_ClearDMAFlag(void);
void OLED_Display_On(void);
void OLED_Display_Off(void);
void OLED_Set_Pos(uint8_t x, uint8_t y);
void OLED_On(void);
void OLED_ShowNum(uint8_t x, uint8_t y, unsigned int num, uint8_t len, uint8_t size2, uint8_t Color_Turn);
void OLED_Showdecimal(uint8_t x, uint8_t y, float num, uint8_t z_len, uint8_t f_len, uint8_t size2, uint8_t Color_Turn);
void OLED_ShowChar(uint8_t x, uint8_t y, uint8_t chr, uint8_t Char_Size, uint8_t Color_Turn);
void OLED_ShowString(uint8_t x, uint8_t y, char *chr, uint8_t Char_Size, uint8_t Color_Turn);
void OLED_ShowCHinese(uint8_t x, uint8_t y, uint8_t no, uint8_t Color_Turn);
void OLED_DrawBMP(uint8_t x0, uint8_t y0, uint8_t x1, uint8_t y1, uint8_t *BMP, uint8_t Color_Turn);
void OLED_HorizontalShift(uint8_t direction);
void OLED_Some_HorizontalShift(uint8_t direction, uint8_t start, uint8_t end);
void OLED_VerticalAndHorizontalShift(uint8_t direction);
void OLED_DisplayMode(uint8_t mode);
void OLED_IntensityControl(uint8_t intensity);

    #ifdef __cplusplus
}
    #endif

#endif /* OLED_OLED_H_ */
// ————————————————
// 版权声明：本文为CSDN博主「想要亿只独角兽」的原创文章，遵循CC 4.0 BY-SA版权协议，转载请附上原文出处链接及本声明。
// 原文链接：https://blog.csdn.net/LYH6767/article/details/126032948
