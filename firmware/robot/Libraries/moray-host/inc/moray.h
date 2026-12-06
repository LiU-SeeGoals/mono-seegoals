#ifndef MORAY_MORAY
#include <stdbool.h>
#include <stdint.h>

/* for printf debugging */
#include <stdio.h>

#include "write_fns.h"
#include "types.h"

#define _MORAY_KEEP __attribute__((used))

#define _MORAY_SECTION __attribute__((section(".moray")))

/* This attribute is to guarantee that the data in the .moray section is as
 * Packed as possible. Without this the compiler likes to 8 byte align the
 * strings.
 */
#define _MORAY_ALIGN __attribute__((aligned(1)))

/* External values positioned at the start and end of the .moray linker
 * section.
 */
extern char __moray_start;
extern char __moray_end;

/** Gives the right write function for the type of value.
*/
#define _MORAY_WRITE_EVENT(value)                                              \
  _Generic((value),                                                            \
      uint8_t: _moray_write_uint8_t,                                           \
      uint16_t: _moray_write_uint16_t,                                         \
      uint32_t: _moray_write_uint32_t,                                         \
      uint64_t: _moray_write_uint64_t,                                         \
      int8_t: _moray_write_int8_t,                                             \
      int16_t: _moray_write_int16_t,                                           \
      int32_t: _moray_write_int32_t,                                           \
      int64_t: _moray_write_int64_t,                                           \
      float: _moray_write_float,                                               \
      double: _moray_write_double,                                             \
      bool: _moray_write_bool)((value));

/* Returns the identifier byte for the type of value */
#define _MORAY_TYPE_ID(value)                                                  \
  _Generic((value),                                                            \
      uint8_t: 0x01,                                                           \
      uint16_t: 0x02,                                                          \
      uint32_t: 0x03,                                                          \
      uint64_t: 0x04,                                                          \
      int8_t: 0x05,                                                            \
      int16_t: 0x06,                                                           \
      int32_t: 0x07,                                                           \
      int64_t: 0x08,                                                           \
      float: 0x09,                                                             \
      double: 0x0A,                                                            \
      bool: 0x0B)

#define _MORAY_SYMBOL_INTERN(ptr, symbol_name, type_id)                        \
  do {                                                                         \
    const static uint8_t symbol _MORAY_KEEP _MORAY_SECTION _MORAY_ALIGN =      \
        type_id;                                                               \
    const static char str[] _MORAY_KEEP _MORAY_SECTION _MORAY_ALIGN =          \
        symbol_name;                                                           \
                                                                               \
    *(ptr) = (uint16_t)((uintptr_t)(&symbol) - (uintptr_t)(&__moray_start));   \
  } while (0)

/* Note that this macro must be called with a string literal as a field name.
 * Writing the data has to be run inside a critical section so we keep the
 * correct order of writes in the telem data buffer.
 */
#define MORAY_LOG(field_name, value)                                           \
  do {                                                                         \
    uint16_t id;                                                               \
    _MORAY_SYMBOL_INTERN(&id, field_name, _MORAY_TYPE_ID(value));              \
                                                                               \
    uint32_t size = sizeof(value);                                             \
    moray_disable_interupts();                                                 \
    if (_moray_write_event_header(moray_us_timestamp(), id, size) ==           \
        MORAY_OK) {                                                            \
      _MORAY_WRITE_EVENT(value);                                               \
    }                                                                          \
    moray_enable_interupts();                                                  \
    printf("Name: %s, ID: %u \n\r", field_name, id);                           \
  } while (0)

moray_status moray_initialize_radio(uint8_t robot_id);

uint32_t moray_calc_crc32(uint8_t* buf, size_t len);
uint32_t moray_us_timestamp();

void moray_disable_interupts();
void moray_enable_interupts();

moray_status moray_transmit(const uint8_t* data, uint16_t size);
moray_status moray_receive(uint8_t* data, uint16_t size);
moray_status moray_transmit_receive(const uint8_t* tx_data, uint8_t* rx_data, uint16_t size);

moray_status moray_communication_callback();

moray_status moray_print_tx_buffer();
moray_status moray_print_field_ids();

#endif
#define MORAY_MORAY
