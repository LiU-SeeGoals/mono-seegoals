#ifndef SG_TELEM_WRITE_FNS
#include <stdbool.h>
#include <stdint.h>

#include "types.h"

sg_telem_status flush_block();

/** Prints the contents of the current block **/
void print_block();

/** Writes an event header to the current buffer, this also currently preforms
 * bounds checking, this means that it should allways be run before writing
 * the item value.
 *
 * Item header: | timestamp (4 bytes) | id (2 bytes) |
 **/
sg_telem_status _sg_telem_write_event_header(uint32_t timestamp, uint16_t id,
                                       uint32_t size);

/* #### Write functions for all suported data types. ####*/

sg_telem_status _sg_telem_write_uint8_t(uint8_t value);

sg_telem_status _sg_telem_write_uint16_t(uint16_t value);

sg_telem_status _sg_telem_write_uint32_t(uint32_t value);

sg_telem_status _sg_telem_write_uint64_t(uint64_t value);

sg_telem_status _sg_telem_write_int8_t(int8_t value);

sg_telem_status _sg_telem_write_int16_t(int16_t value);

sg_telem_status _sg_telem_write_int32_t(int32_t value);

sg_telem_status _sg_telem_write_int64_t(int64_t value);

sg_telem_status _sg_telem_write_float(float value);

sg_telem_status _sg_telem_write_double(double value);

sg_telem_status _sg_telem_write_bool(bool value);
#endif
#define SG_TELEM_WRITE_FNS
