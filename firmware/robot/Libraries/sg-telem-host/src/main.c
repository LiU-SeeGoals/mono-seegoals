#include "moray.h"
#include <stdint.h>
#include <stdio.h>

static uint32_t CRCTable[256];
// Initialization by multiple threads is redundant, but safe.
static void CRC32_init(void) {
  uint32_t crc32 = 1;
  // C guarantees CRCTable[0] = 0 already.
  for (unsigned int i = 128; i; i >>= 1) {
    crc32 = (crc32 >> 1) ^ (crc32 & 1 ? 0xedb88320 : 0);
    for (unsigned int j = 0; j < 256; j += 2 * i)
      CRCTable[i + j] = crc32 ^ CRCTable[j];
  }
}

uint32_t CRC32(const uint8_t data[], size_t data_length) {
  uint32_t crc32 = 0xFFFFFFFFu;

  if (CRCTable[255] == 0)
    CRC32_init();

  for (size_t i = 0; i < data_length; i++) {
    crc32 ^= data[i];
    crc32 = (crc32 >> 8) ^ CRCTable[crc32 & 0xFF];
  }

  // Finalize the CRC-32 value by inverting all the bits
  crc32 ^= 0xFFFFFFFFu;
  return crc32;
}

int main(void) {
  MORAY_LOG("Slask", (uint8_t)5);
  MORAY_LOG("Test1", (uint16_t)512);
  MORAY_LOG("TEST2", (int64_t)-234565);

  MORAY_LOG("test_bool", (bool)true);
  moray_print_field_ids();
  CRC32_init();

  flush_block();
  print_block();

  // moray_proto_field_ids(0);
  moray_proto_initcomms(0x01);
  moray_print_tx_buffer();

  uint8_t message[] = {2,   129, 4, 0, 1, 0, 1, 0, 159, 210,
                       175, 204, 3, 0, 0, 0, 0, 0, 0,   0};

  moray_message parsed_message;
  moray_status response = moray_handle_message(message, 20, &parsed_message);
  printf("Response: %x\n", response);

  printf("MessageID: %x \n", parsed_message.msg_id);

  printf("payload = [");
  uint32_t i;
  for (i = 0; i < parsed_message.length; i++) {
    if ((i % 16) == 0) {
      printf("\n  ");
    }
    printf("0x%02x, ", parsed_message.payload[i]);
  }
  printf("\n]\n");
}

uint32_t moray_calc_crc32(uint8_t *buf, size_t len) { return ~CRC32(buf, len); }

uint32_t moray_us_timestamp() { return 0x12345678; }
