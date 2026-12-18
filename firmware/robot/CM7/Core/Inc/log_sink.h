#ifndef LOG_SINK_H
#define LOG_SINK_H

/*
 * Non-blocking UART backend for the shared LOG module (shared/src/log.c).
 *
 * LOG_Printf formats in the calling task and copies the text into a ring
 * buffer. The log task drains the buffer to USART3 with interrupt-driven
 * transmits, so logging never blocks a control loop on the UART.
 *
 * Logging from an ISR is not supported: the message is dropped. ISRs should
 * set a flag or wake a task, and the task logs.
 */

#include "stm32h7xx_hal.h"
#include <stdint.h>

void LOGSINK_Init(void);
void LOGSINK_Task(void* arg);

/** Number of messages dropped because the ring buffer was full or LOG was called from an ISR. */
uint32_t LOGSINK_GetDropped(void);

/** Writes directly to USART3 by polling. Only for fault handlers, with interrupts disabled. */
void LOGSINK_PanicWrite(const char* msg);

#endif /* LOG_SINK_H */
