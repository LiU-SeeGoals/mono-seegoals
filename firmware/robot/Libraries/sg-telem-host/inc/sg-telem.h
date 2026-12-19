/* This is the host library for the sg-telem telemetry protocol.
 *
 * Logging telemetry data once the library is set up only requires calling:
 * `SG_TELEM_LOG(name, value)`
 * Where name is a string literal with the name of the telemetry field and the
 * value is the variable that you want to log at that point.
 *
 * The library does require some setup as well as calling a maintinance function
 * regularly. For setup call the `sg_telem_initialize_radio(robot_id)` function.
 * In order for the telemetry data to be sent the `sg_telem_flush_block()` TODO:
 * Change this to a purpouse build function.
 *
 * The user of the library has to implement the following functions to provide
 * device/architecture specific functionality.
 * - uint32_t sg_telem_calc_crc32(uint8_t* buf, size_t len);
 * - uint32_t sg_telem_us_timestamp();
 * - void sg_telem_disable_interupts();
 * - void sg_telem_enable_interupts();
 * - sg_telem_status sg_telem_transmit(const uint8_t* data, uint16_t size);
 * - sg_telem_status sg_telem_receive(uint8_t* data, uint16_t size);
 * - sg_telem_status sg_telem_transmit_receive(const uint8_t* tx_data, uint8_t* rx_data, uint16_t size);
 * - sg_telem_status sg_telem_communication_callback();
 */

#ifndef SG_TELEM_SG_TELEM
#include <stdbool.h>
#include <stdint.h>

#include "write_fns.h"
#include "types.h"

#define _SG_TELEM_KEEP __attribute__((used))

#define _SG_TELEM_SECTION __attribute__((section(".sg_telem")))

/* This attribute is to guarantee that the data in the .sg_telem section is as
 * Packed as possible. Without this the compiler likes to 8 byte align the
 * strings.
 */
#define _SG_TELEM_ALIGN __attribute__((aligned(1)))

/* External values positioned at the start and end of the .sg_telem linker
 * section.
 */
extern char __sg_telem_start;
extern char __sg_telem_end;

/** Gives the right write function for the type of value.
*/
#define _SG_TELEM_WRITE_EVENT(value)                                           \
  _Generic((value),                                                            \
      uint8_t: _sg_telem_write_uint8_t,                                        \
      uint16_t: _sg_telem_write_uint16_t,                                      \
      uint32_t: _sg_telem_write_uint32_t,                                      \
      uint64_t: _sg_telem_write_uint64_t,                                      \
      int8_t: _sg_telem_write_int8_t,                                          \
      int16_t: _sg_telem_write_int16_t,                                        \
      int32_t: _sg_telem_write_int32_t,                                        \
      int64_t: _sg_telem_write_int64_t,                                        \
      float: _sg_telem_write_float,                                            \
      double: _sg_telem_write_double,                                          \
      bool: _sg_telem_write_bool)((value));

/* Returns the identifier byte for the type of value */
#define _SG_TELEM_TYPE_ID(value)                                               \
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

#define _SG_TELEM_SYMBOL_INTERN(ptr, symbol_name, type_id)                     \
  do {                                                                         \
    const static uint8_t symbol _SG_TELEM_KEEP _SG_TELEM_SECTION _SG_TELEM_ALIGN =\
        type_id;                                                               \
    const static char str[] _SG_TELEM_KEEP _SG_TELEM_SECTION _SG_TELEM_ALIGN = \
        symbol_name;                                                           \
                                                                               \
    *(ptr) = (uint16_t)((uintptr_t)(&symbol) - (uintptr_t)(&__sg_telem_start));\
  } while (0)

/* Note that this macro must be called with a string literal as a field name */
#define SG_TELEM_LOG(field_name, value)                                        \
  do {                                                                         \
    uint16_t id;                                                               \
    _SG_TELEM_SYMBOL_INTERN(&id, field_name, _SG_TELEM_TYPE_ID(value));        \
                                                                               \
    uint32_t size = sizeof(value);                                             \
    if (_sg_telem_write_event_header(sg_telem_us_timestamp(), id, size) ==     \
        SG_TELEM_OK) {                                                         \
      _SG_TELEM_WRITE_EVENT(value);                                            \
    }                                                                          \
  } while (0)

/** Initializes the radio.
 *
 * This has to be run in order to make the library work.
 */
sg_telem_status sg_telem_initialize_radio(uint8_t robot_id);

/** Returns the crc32 of the provided buffer. */
uint32_t sg_telem_calc_crc32(uint8_t* buf, uint16_t len);

/** Microsecond timestamp source for timing information for telemetry messages.
 *
 * The startpoint of the timestamp is not relevant however it sould be continous
 * after being started. On overflow the timestamp should wrap to 0.
 */
uint32_t sg_telem_us_timestamp();

/** Disable system interupts.
 *
 * sg_telem does not necessarily require disabling all interupts however all
 * interupts that call functions in the library have to be masked.
 */
void sg_telem_disable_interupts();

/** Enable system interupts. */
void sg_telem_enable_interupts();

/** Transmit the provided data.
 *
 * This is expected to be a non blocking function, and
 * `sg_telem_communication_callback()` should be be called when the transfer is
 * finnished.
 */
sg_telem_status sg_telem_transmit(const uint8_t* data, uint16_t size);

/** Recieve data into the provided buffer.
 *
 * This is expected to be a non blocking function, and
 * `sg_telem_communication_callback()` should be be called when the transfer is
 * finnished.
 */
sg_telem_status sg_telem_receive(uint8_t* data, uint16_t size);

/** Transmit data from tx_data and receive data in rx_data.
 *
 * This is expected to be a non blocking function, and
 * `sg_telem_communication_callback()` should be be called when the transfer is
 * finnished.
 */
sg_telem_status sg_telem_transmit_receive(const uint8_t* tx_data, uint8_t* rx_data, uint16_t size);

/* TODO: Implement callback. */
sg_telem_status sg_telem_communication_callback();


#endif
#define SG_TELEM_SG_TELEM
