/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.h
  * @brief          : Header for main.c file.
  *                   This file contains the common defines of the application.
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

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "stm32f4xx_hal.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* Exported types ------------------------------------------------------------*/
/* USER CODE BEGIN ET */

/* USER CODE END ET */

/* Exported constants --------------------------------------------------------*/
/* USER CODE BEGIN EC */

/* USER CODE END EC */

/* Exported macro ------------------------------------------------------------*/
/* USER CODE BEGIN EM */

/* USER CODE END EM */

/* Exported functions prototypes ---------------------------------------------*/
void Error_Handler(void);

/* USER CODE BEGIN EFP */

/* USER CODE END EFP */

/* Private defines -----------------------------------------------------------*/
#define ADC_CS_Pin GPIO_PIN_4
#define ADC_CS_GPIO_Port GPIOA
#define ADC_SCK_Pin GPIO_PIN_5
#define ADC_SCK_GPIO_Port GPIOA
#define ADC_MISO_Pin GPIO_PIN_6
#define ADC_MISO_GPIO_Port GPIOA
#define ADC_MOSI_Pin GPIO_PIN_7
#define ADC_MOSI_GPIO_Port GPIOA
#define ADC_DRDY_Pin GPIO_PIN_4
#define ADC_DRDY_GPIO_Port GPIOC
#define ADC_DRDY_EXTI_IRQn EXTI4_IRQn
#define VBAT_SENSE_ADC_Pin GPIO_PIN_5
#define VBAT_SENSE_ADC_GPIO_Port GPIOC
#define VBAT_SENSE_EN_Pin GPIO_PIN_0
#define VBAT_SENSE_EN_GPIO_Port GPIOB
#define BQ24072_PGOOD_Pin GPIO_PIN_1
#define BQ24072_PGOOD_GPIO_Port GPIOB
#define BQ24072_CHG_Pin GPIO_PIN_2
#define BQ24072_CHG_GPIO_Port GPIOB
#define KEY_UP_Pin GPIO_PIN_7
#define KEY_UP_GPIO_Port GPIOE
#define KEY_MENU_Pin GPIO_PIN_8
#define KEY_MENU_GPIO_Port GPIOE
#define KEY_LEFT_Pin GPIO_PIN_9
#define KEY_LEFT_GPIO_Port GPIOE
#define KEY_RIGHT_Pin GPIO_PIN_10
#define KEY_RIGHT_GPIO_Port GPIOE
#define KEY_ENTER_Pin GPIO_PIN_11
#define KEY_ENTER_GPIO_Port GPIOE
#define KEY_DOWN_Pin GPIO_PIN_12
#define KEY_DOWN_GPIO_Port GPIOE
#define KEY_FREQ_Pin GPIO_PIN_13
#define KEY_FREQ_GPIO_Port GPIOE
#define KEY_HOLD_Pin GPIO_PIN_14
#define KEY_HOLD_GPIO_Port GPIOE
#define KEY_PWR_Pin GPIO_PIN_15
#define KEY_PWR_GPIO_Port GPIOE
#define PWR_HOLD_Pin GPIO_PIN_10
#define PWR_HOLD_GPIO_Port GPIOB
#define DISP_RST_Pin GPIO_PIN_12
#define DISP_RST_GPIO_Port GPIOB
#define DISP_SCK_Pin GPIO_PIN_13
#define DISP_SCK_GPIO_Port GPIOB
#define DISP_MISO_Pin GPIO_PIN_14
#define DISP_MISO_GPIO_Port GPIOB
#define DISP_MOSI_Pin GPIO_PIN_15
#define DISP_MOSI_GPIO_Port GPIOB
#define DISP_DC_Pin GPIO_PIN_8
#define DISP_DC_GPIO_Port GPIOD
#define DISP_CS_Pin GPIO_PIN_9
#define DISP_CS_GPIO_Port GPIOD
#define DISP_BLK_Pin GPIO_PIN_12
#define DISP_BLK_GPIO_Port GPIOD
#define ETH_CS_Pin GPIO_PIN_15
#define ETH_CS_GPIO_Port GPIOA
#define ETH_SCK_Pin GPIO_PIN_10
#define ETH_SCK_GPIO_Port GPIOC
#define ETH_MISO_Pin GPIO_PIN_11
#define ETH_MISO_GPIO_Port GPIOC
#define ETH_MOSI_Pin GPIO_PIN_12
#define ETH_MOSI_GPIO_Port GPIOC
#define ETH_INTN_Pin GPIO_PIN_0
#define ETH_INTN_GPIO_Port GPIOD
#define ETH_INTN_EXTI_IRQn EXTI0_IRQn
#define ETH_RSTN_Pin GPIO_PIN_1
#define ETH_RSTN_GPIO_Port GPIOD
#define EEPROM_SCL_Pin GPIO_PIN_6
#define EEPROM_SCL_GPIO_Port GPIOB
#define EEPROM_SDA_Pin GPIO_PIN_7
#define EEPROM_SDA_GPIO_Port GPIOB

/* USER CODE BEGIN Private defines */

/* USER CODE END Private defines */

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
