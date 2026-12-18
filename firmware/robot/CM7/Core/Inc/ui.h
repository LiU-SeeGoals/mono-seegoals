#ifndef UI_H
#define UI_H

#include "main.h"

/* Public variables */
// ...

/*
 * Public function
 */

void UI_Init(UART_HandleTypeDef* huart);
/** UI task body, see app_rtos.h. */
void UI_Task(void* arg);
/** USART3 RX complete / error interrupts. */
void UI_RxCallback(UART_HandleTypeDef* huart);
void UI_ErrorCallback(UART_HandleTypeDef* huart);

#endif /* UI_H */
