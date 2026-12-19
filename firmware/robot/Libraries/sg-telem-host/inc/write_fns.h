#ifndef SG_TELEM_WRITE_FNS
#include <stdbool.h>
#include <stdint.h>

#include "types.h"


/** Flushes an availible block.
 *
 * Will return SG_TELEM_OK on succesfull flush, if no blocks are availible to
 * flush it will return SG_TELEM_NO_BLOCKS_AVAILIB.
 */
sg_telem_status sg_telem_flush_block();


/** INTERNAL LIBRARY FUNCTION DO NOT USE
 * Enable sending telemetry data after the initialization is been done with
 * the radio. This makes write_fns.c take ownership over the communication so it
 * must not be used after calling this function.
 */
void _sg_telem_enable_telem();

/** INTERNAL LIBRARY FUNCTION DO NOT USE
 * Writes an event header to the current buffer, this also currently preforms
 * bounds checking, this means that it should allways be run before writing
 * the item value.
 *
 * Item header: | timestamp (4 bytes) | id (2 bytes) |
 **/
sg_telem_status _sg_telem_write_event_header(uint32_t timestamp, uint16_t id,
                                       uint32_t size);

/* #### Write functions for all suported data types. ####*/

/** INTERNAL LIBRARY FUNCTION DO NOT USE */
sg_telem_status _sg_telem_write_uint8_t(uint8_t value);

/** INTERNAL LIBRARY FUNCTION DO NOT USE */
sg_telem_status _sg_telem_write_uint16_t(uint16_t value);

/** INTERNAL LIBRARY FUNCTION DO NOT USE */
sg_telem_status _sg_telem_write_uint32_t(uint32_t value);

/** INTERNAL LIBRARY FUNCTION DO NOT USE */
sg_telem_status _sg_telem_write_uint64_t(uint64_t value);

/** INTERNAL LIBRARY FUNCTION DO NOT USE */
sg_telem_status _sg_telem_write_int8_t(int8_t value);

/** INTERNAL LIBRARY FUNCTION DO NOT USE */
sg_telem_status _sg_telem_write_int16_t(int16_t value);

/** INTERNAL LIBRARY FUNCTION DO NOT USE */
sg_telem_status _sg_telem_write_int32_t(int32_t value);

/** INTERNAL LIBRARY FUNCTION DO NOT USE */
sg_telem_status _sg_telem_write_int64_t(int64_t value);

/** INTERNAL LIBRARY FUNCTION DO NOT USE */
sg_telem_status _sg_telem_write_float(float value);

/** INTERNAL LIBRARY FUNCTION DO NOT USE */
sg_telem_status _sg_telem_write_double(double value);

/** INTERNAL LIBRARY FUNCTION DO NOT USE */
sg_telem_status _sg_telem_write_bool(bool value);

#endif
#define SG_TELEM_WRITE_FNS
