#include "com.h"

/*
 * Concurrency
 *
 * The nRF24L01 (SPI1) is owned by the radio task (COM_RadioTask). The EXTI
 * ISR only sets notification bits; packets are read and decoded in the task
 * and handed to the motion task with NAV_PostCommand(). Other tasks that need
 * the radio (UI status/reset) ask the radio task with COM_Request*().
 */

/* Private includes */
#include "FreeRTOS.h"
#include "app_rtos.h"
#include "task.h"
#include "log.h"
#include "main.h"
#include "nav.h"
#include <nrf24l01.h>
#include <nrf_helper_defines.h>
#include "robot_command.h"
#include <stdint.h>
#include <stdio.h>

/* Private defines */
#define MSG_PING 0
#define MSG_ACTION 1
#define CONNECT_MAGIC 0x4d, 0xf8, 0x42, 0x79
#define CONTROLLER_ADDR {2, 255, 255, 255, 255}
#define ROBOT_ADDR(id) {1, 255, 255, id, 255}
#define RF_CONTROLLER_PIPE 0

/* Radio task notification bits */
#define RADIO_EVT_NRF_IRQ (1U << 0)
#define RADIO_EVT_PRINT_INFO (1U << 1)
#define RADIO_EVT_RESET (1U << 2)

/* How often the radio task checks the link when no packets arrive */
#define RADIO_IDLE_PERIOD_MS 50
/* Upper bound on packets handled per wake-up while the IRQ line stays low */
#define RADIO_MAX_IRQ_LOOPS 8

/* Private functions declarations */
static void parse_controller_packet(uint8_t* payload, uint8_t len);
static char* ping_ack_to_string(uint8_t ack);

/* Private variables */
static LOG_Module internal_log_mod;
static int nRFon = 0;
static volatile uint8_t ping_ack;
volatile uint8_t last_rec_id = 0xff;
volatile uint32_t last_rec_time = 0;
static bool link_up = false;

/*
 * Public functions implementations
 */

void COM_Init(SPI_HandleTypeDef* hspi, uint8_t* nrf_available)
{
    LOG_InitModule(&internal_log_mod, "COM", LOG_LEVEL_INFO, 0);

    // Initialize and enter standby-I mode
    NRF_Init(hspi, NRF_CSN_GPIO_Port, NRF_CSN_Pin, NRF_CE_GPIO_Port, NRF_CE_Pin);
    if (NRF_VerifySPI() != NRF_OK) {
        LOG_ERROR("Couldn't verify nRF24 SPI communication...\r\n");
        return;
    } else {
        *nrf_available = 1;
    }

    nRFon = 1;

    // Resets all registers but keeps the device in standby-I mode
    NRF_Reset();

    // Setup the nRF registers for rx purpose
    COM_RF_Init();
}

void COM_RF_Init()
{
    NRF_Reset();

    uint8_t address[5] = ROBOT_ADDR(COM_Get_ID());
    NRF_WriteRegister(NRF_REG_RX_ADDR_P0, address, 5);

    // Channel 2.400 + 0.107 GHz
    NRF_WriteRegisterByte(NRF_REG_RF_CH, 107);

    // No retransmissions
    NRF_WriteRegisterByte(NRF_REG_SETUP_RETR, 0x00);

    // No auto-acknowledgement
    NRF_WriteRegisterByte(NRF_REG_EN_AA, 0x00);

    // Channel rf 2525
    // 125
    // 2400 + 107
    NRF_WriteRegisterByte(NRF_REG_RF_CH, 107);

    // Dynamic data length
    NRF_WriteRegisterByte(NRF_REG_DYNPD, 0x01);
    NRF_WriteRegisterByte(NRF_REG_FEATURE, 0x04);

    // Enter RX mode
    NRF_EnterMode(NRF_MODE_RX);

    LOG_DEBUG("Initialized RF...\r\n");
}

void COM_RF_HandleIRQ()
{
    uint8_t status = NRF_ReadStatus();

    if (status & STATUS_MASK_RX_DR) {
        // Received message
        const uint8_t pipe = (NRF_ReadStatus() & STATUS_MASK_RX_P_NO) >> 1;
        COM_RF_Receive(pipe);
    }

    if (status & STATUS_MASK_TX_DS) {
        // ACK received
        NRF_SetRegisterBit(NRF_REG_STATUS, STATUS_TX_DS);
    }

    if (status & STATUS_MASK_MAX_RT) {
        // Max retries while sending.
        NRF_SetRegisterBit(NRF_REG_STATUS, STATUS_MAX_RT);
    }

    if (!status) {
        LOG_ERROR("RF_HandleIRQ called but status empty...\r\n");
    }
}

void COM_RF_Receive(uint8_t pipe)
{
    HAL_GPIO_WritePin(LED_YELLOW_GPIO_Port, LED_YELLOW_Pin, GPIO_PIN_SET);
    uint8_t len = 0;
    NRF_Status status;
    status = NRF_SendReadCommand(NRF_CMD_R_RX_PL_WID, &len, 1);
    if (status != NRF_OK) {
        LOG_ERROR("Couldn't read length of RF packet...\r\n");
    }

    uint8_t payload[len];
    status = NRF_ReadPayload(payload, len);
    if (status != NRF_OK) {
        LOG_ERROR("Couldn't read RF packet payload...\r\n");
    }

    NRF_SetRegisterBit(NRF_REG_STATUS, STATUS_RX_DR);

    last_rec_time = HAL_GetTick();
    last_rec_id = 0xff; // Re-arm the timeout message in COM_Update

    parse_controller_packet(payload, len);

    HAL_GPIO_WritePin(LED_YELLOW_GPIO_Port, LED_YELLOW_Pin, GPIO_PIN_RESET);
    NRF_SendCommand(NRF_CMD_FLUSH_RX);
}

void COM_RF_PrintInfo(void)
{
    uint8_t ret = NRF_ReadStatus();

    if (!nRFon) {
        LOG_INFO("nRF24 not running...\r\n");
        return;
    }

    LOG_INFO("Status register: %02X\r\n", ret);
    LOG_INFO("TX_FULL:  %1X\r\n", ret & (1 << 0));
    LOG_INFO("RX_P_NO:  %1X\r\n", (ret & (0x3 << 1)) >> 1);
    LOG_INFO("MAX_RT:   %1X\r\n", (ret & (1 << 4)) >> 4);
    LOG_INFO("TX_DS:    %1X\r\n", (ret & (1 << 5)) >> 5);
    LOG_INFO("RX_DR:    %1X\r\n", (ret & (1 << 6)) >> 6);
    LOG_INFO("\r\n");

    ret = NRF_ReadRegisterByte(NRF_REG_FIFO_STATUS);
    LOG_INFO("FIFO status register: %02X\r\n", ret);
    LOG_INFO("RX_EMPTY:   %2X\r\n", ret & (1 << 0));
    LOG_INFO("RX_FULL:    %2X\r\n", (ret & (1 << 1)) >> 1);
    LOG_INFO("TX_EMPTY:   %2X\r\n", (ret & (1 << 4)) >> 4);
    LOG_INFO("TX_FULL:    %2X\r\n", (ret & (1 << 5)) >> 5);
    LOG_INFO("TX_REUSE:   %2X\r\n", (ret & (1 << 6)) >> 6);
    LOG_INFO("\r\n");

    ret = NRF_ReadRegisterByte(NRF_REG_CONFIG);
    LOG_INFO("Config register: %02X\r\n", ret);
    LOG_INFO("PRIM_RX:      %1X\r\n", ret & (1 << 0));
    LOG_INFO("PWR_UP:       %1X\r\n", ret & (1 << 1));
    LOG_INFO("CRCO:         %1X\r\n", ret & (1 << 2));
    LOG_INFO("EN_CRC:       %1X\r\n", ret & (1 << 3));
    LOG_INFO("MASK_MAX_RT:  %1X\r\n", ret & (1 << 4));
    LOG_INFO("MASK_TX_DS:   %1X\r\n", ret & (1 << 5));
    LOG_INFO("MASK_RX_DR:   %1X\r\n", ret & (1 << 6));
    LOG_INFO("\r\n");
}

void COM_RF_Reset()
{
    // Initialize and enter standby-I mode
    if (NRF_VerifySPI() != NRF_OK) {
        LOG_ERROR("Couldn't verify nRF24 SPI communication...\r\n");
        return;
    } else {
        LOG_INFO("Could communicate with nRF24.\r\n");
    }

    // Resets all registers but keeps the device in standby-I mode
    NRF_Reset();

    LOG_INFO("nRF24 resetted.\r\n");

    COM_RF_Init();
}

bool COM_Update()
{
    if (last_rec_time != 0 && HAL_GetTick() - last_rec_time < COM_BASESTATION_TIMEOUT_MS) {
        return true;
    }
    if (last_rec_time != 0 && last_rec_id != 0xfe) {
        last_rec_id = 0xfe;
        LOG_INFO("Basestation connection timed out\r\n");
    }
    return false;
}

void COM_RF_Send(uint8_t* msg, uint8_t length)
{
    NRF_EnterMode(NRF_MODE_STANDBY1);

    if (NRF_TransmitAndWait(msg, length) != NRF_OK) {
        LOG_ERROR("Failed sending message...\r\n");
    }

    NRF_EnterMode(NRF_MODE_RX);
}

uint8_t COM_Get_ID()
{
    uint32_t w0 = HAL_GetUIDw0();
    uint32_t w1 = HAL_GetUIDw1();
    uint32_t w2 = HAL_GetUIDw2();

    // The following are the robots for the 2026 robocup competition
    if (w0 == 3080240 && w1 == 842223876 && w2 == 842544439) {
        return 1;
    }
    if (w0 == 3801132 && w1 == 892490001 && w2 == 842217265) {
        return 2;
    }
    if (w0 == 4259883 && w1 == 892490001 && w2 == 842217265)
    {
        return 3;
    }
    if (w0 == 4522020 && w1 == 892490001 && w2 == 842217265) {
        return 4;
    }
    if (w0 == 3473474 && w1 == 842223884 && w2 == 859256630)
    {
        return 5;
    }
    if (w0 == 2228262 && w1 == 892555521 && w2 == 859059248) {
        return 6;
    }
    if (w0 == 5177382  && w1 == 842223876 && w2 == 842544439) {
        return 7;
    }
    if (w0 == 2555961 && w1 == 892555537 && w2 == 859059248)
    {
        return 7;
    }

    LOG_ERROR("Failed ID lookup for robot ID: %d %d %d\r\n", w0, w1, w2);
    return 255;
}

/*
 * Private function implementations
 */

static void parse_controller_packet(uint8_t* payload, uint8_t len)
{
    if (len != ROBOT_COMMAND_SIZE) {
        LOG_DEBUG("Invalid packet size: %d (expected %d)\r\n", len, ROBOT_COMMAND_SIZE);
        return;
    }

    RobotCommand cmd = {0};
    if (!robot_command_decode(payload, &cmd)) {
        LOG_DEBUG("Failed to decode robot command\r\n");
        return;
    }

    NAV_PostCommand(&cmd);
}

/*
 * Radio task
 */

void COM_RadioTask(void* arg)
{
    (void)arg;

    for (;;) {
        uint32_t events = 0;
        (void)xTaskNotifyWaitIndexed(APP_NOTIFY_EVENT, 0, UINT32_MAX, &events, pdMS_TO_TICKS(RADIO_IDLE_PERIOD_MS));

        // The EXTI is edge triggered, so an edge that arrived before this task
        // existed (or while it was busy) is caught by also polling the line.
        bool irq_asserted = nRFon && HAL_GPIO_ReadPin(NRF_IRQ_GPIO_Port, NRF_IRQ_Pin) == GPIO_PIN_RESET;
        if ((events & RADIO_EVT_NRF_IRQ) || irq_asserted) {
            // Keep serving the IRQ while it is still asserted (low)
            int loops = 0;
            do {
                COM_RF_HandleIRQ();
            } while (nRFon && HAL_GPIO_ReadPin(NRF_IRQ_GPIO_Port, NRF_IRQ_Pin) == GPIO_PIN_RESET && ++loops < RADIO_MAX_IRQ_LOOPS);
        }
        if (events & RADIO_EVT_PRINT_INFO) {
            COM_RF_PrintInfo();
        }
        if (events & RADIO_EVT_RESET) {
            COM_RF_Reset();
        }

        // Link supervision: stop the robot once if packets stop arriving
        bool have_link = COM_Update();
        if (link_up && !have_link) {
            NAV_RequestLinkLostStop();
        }
        link_up = have_link;
    }
}

void COM_NRF_IRQFromISR(void) { APP_NotifyBitsFromISR(APP_TASK_RADIO, RADIO_EVT_NRF_IRQ); }

void COM_RequestPrintInfoFromISR(void) { APP_NotifyBitsFromISR(APP_TASK_RADIO, RADIO_EVT_PRINT_INFO); }

static void request(uint32_t bits)
{
    TaskHandle_t radio = APP_GetTask(APP_TASK_RADIO);
    if (radio != NULL) {
        (void)xTaskNotifyIndexed(radio, APP_NOTIFY_EVENT, bits, eSetBits);
    }
}

void COM_RequestPrintInfo(void) { request(RADIO_EVT_PRINT_INFO); }

void COM_RequestReset(void) { request(RADIO_EVT_RESET); }

static char* ping_ack_to_string(uint8_t ack)
{
    switch (ack) {
    case 0:
        return "Unknown transmission error";
    case 1:
        return "ACK received";
    case 2:
        return "Max retries reached while sending";
    default:
        return "Invalid ACK code";
    }
}
