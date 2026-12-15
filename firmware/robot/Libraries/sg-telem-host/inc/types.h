#include <stdint.h>
#ifndef SG_TELEM_TYPES

typedef enum sg_telem_status {
  SG_TELEM_OK,
  SG_TELEM_LACK_OF_SPACE,
  SG_TELEM_NO_BLOCKS_AVAILIBLE,
  SG_TELEM_BLOCK_LOCKED,
  SG_TELEM_ALREADY_TRANSMITTING,
  SG_TELEM_PAYLOAD_TOO_LARGE,
  SG_TELEM_NO_STX,
  SG_TELEM_MESSAGE_TOO_SHORT,
  SG_TELEM_MESSAGE_TOO_LONG,
  SG_TELEM_NO_ETX,
  SG_TELEM_INCORECT_PAYLOAD_LENGTH,
  SG_TELEM_INCORECT_CRC,
} sg_telem_status;

typedef enum sg_telem_msg_id {
  SG_TELEM_MSG_INITCOMMS = 0,
  SG_TELEM_MSG_ACK = 1,
  SG_TELEM_MSG_ERROR = 2,
  SG_TELEM_MSG_FIELD_IDS = 3,
  SG_TELEM_MSG_TELEM_DATA = 4,
  SG_TELEM_MSG_RADIO_START_COMMUNICATION = 0x80,
  SG_TELEM_MSG_RADIO_RADIO_IDENTIFICATION = 0x81,
} sg_telem_msg_id;

typedef struct sg_telem_message {
  sg_telem_msg_id msg_id;
  uint8_t *payload;
  uint16_t length;
} sg_telem_message;

#endif
#define SG_TELEM_TYPES
