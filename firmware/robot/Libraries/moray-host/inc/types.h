#include <stdint.h>
#ifndef MORAY_TYPES

typedef enum moray_status {
  MORAY_OK,
  MORAY_LACK_OF_SPACE,
  MORAY_NO_BLOCKS_AVAILIBLE,
  MORAY_BLOCK_LOCKED,
  MORAY_ALREADY_TRANSMITTING,
  MORAY_PAYLOAD_TOO_LARGE,
  MORAY_NO_STX,
  MORAY_MESSAGE_TOO_SHORT,
  MORAY_MESSAGE_TOO_LONG,
  MORAY_NO_ETX,
  MORAY_INCORECT_PAYLOAD_LENGTH,
  MORAY_INCORECT_CRC,
} moray_status;

typedef enum moray_msg_id {
  MORAY_MSG_INITCOMMS = 0,
  MORAY_MSG_ACK = 1,
  MORAY_MSG_ERROR = 2,
  MORAY_MSG_FIELD_IDS = 3,
  MORAY_MSG_TELEM_DATA = 4,
  MORAY_MSG_RADIO_START_COMMUNICATION = 0x80,
  MORAY_MSG_RADIO_RADIO_IDENTIFICATION = 0x81,
} moray_msg_id;

typedef struct moray_message {
  moray_msg_id msg_id;
  uint8_t *payload;
  uint16_t length;
} moray_message;

#endif
#define MORAY_TYPES
