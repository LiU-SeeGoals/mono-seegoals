#ifndef TELEM_H
#define TELEM_H

#include "stm32h7xx_hal.h"
#include "stm32h7xx_hal_crc.h"
#include "stm32h7xx_hal_spi.h"
#include <stdint.h>

/** Initialization method for the telemetry subsystem.
 * Takes the given spi handle and uses it to transmit telemetry messages.
 *
 * @param hspi The spi handle to be used for telemetry communication
 * @param hcrc Handle for the hardware accelerated crc implementation
 */
void TELEM_Init(SPI_HandleTypeDef* hspi, CRC_HandleTypeDef* hcrc, uint8_t robot_id);

#endif
