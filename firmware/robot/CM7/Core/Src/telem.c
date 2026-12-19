#include "telem.h"
#include "stm32h7xx_hal_crc.h"
#include "stm32h7xx_hal_spi.h"
#include "cmsis_gcc.h"

#include "sg-telem.h"
#include <stdint.h>

static SPI_HandleTypeDef* spi_handle;
static CRC_HandleTypeDef* crc_handle;

void TELEM_Init(SPI_HandleTypeDef* hspi, CRC_HandleTypeDef* hcrc, uint8_t robot_id) {
    spi_handle = hspi;
    crc_handle = hcrc;

    sg_telem_initialize_radio(robot_id);

    SG_TELEM_LOG("Test value", (uint8_t)5);
}

/* Provides a hardware accelerated crc32 method */
uint32_t sg_telem_calc_crc32(uint8_t *buf, uint16_t len) {
    return HAL_CRC_Calculate(crc_handle, (uint32_t*)buf, len);
}

/* Provides a microsecond timestamp source for the telemetry */
uint32_t sg_telem_us_timestamp() {
    // TODO: use a 32bit timer for the timestamp
    return 0x12345678;
}

sg_telem_status sg_telem_transmit(const uint8_t *data, uint16_t size) {
    // TODO: handle errors
    HAL_SPI_Transmit_DMA(spi_handle, data, size);

    return SG_TELEM_OK;
}

sg_telem_status sg_telem_receive(uint8_t *data, uint16_t size) {
    // TODO: handle errors
    HAL_SPI_Receive_DMA(spi_handle, data, size);

    return SG_TELEM_OK;
}

sg_telem_status sg_telem_transmit_receive(const uint8_t *tx_data, uint8_t *rx_data, uint16_t size) {
    // TODO: handle errors
    HAL_SPI_TransmitReceive_DMA(spi_handle, tx_data, rx_data, size);

    return SG_TELEM_OK;
}

void sg_telem_disable_interupts() {
    __disable_irq();
}

void sg_telem_enable_interupts() {
    __enable_irq();
}
