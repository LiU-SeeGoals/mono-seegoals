#include <stdio.h>

#include "write_fns.h"
#include "sg-telem.h"

/* Number of bytes in the block array*/
/* TODO: link this to the other constant */
#define BLOCK_SIZE 1438

/* The size of a event header
 * 4 bytes - Timestamp
 * 2 bytes - Id
 */
#define HEADER_SIZE 4 + 2

/* The size of the end of the message
 * 4 bytes - 32-bit crc
 * 1 Byte  - 8-bit ETX
 */
#define END_SIZE 4 + 1

/* This is the start bytes of the spi message.
 * STX: 0x02
 * Message id: 1 byte (0x04)
 * Length: 2 byte
 */
#define START_BYTES {0x02, 0x04, 0x00, 0x00}
#define START_CURSOR 4

/* Struct representing a block of telemetry data.
 * The cursor points to the first byte that can be written to.
 */
typedef struct block {
  uint8_t *array;
  uint32_t cursor;
  bool locked;
} block;

/*#### Internal variables ####*/

static uint8_t blk1_array[BLOCK_SIZE] = START_BYTES;

static block blk1 = {
    .array = blk1_array, .cursor = START_CURSOR, .locked = false};

static uint8_t blk2_array[BLOCK_SIZE] = START_BYTES;

static block blk2 = {
    .array = blk1_array, .cursor = START_CURSOR, .locked = false};

static block *blk_array[] = {&blk1, &blk2};

static block *blk_ptr = &blk1;

/*#### Private functions ####*/

sg_telem_status flush_block() {
  /* Memmory safety: In order for this function to work correctly old_blk and
   * switch_block have to be run before any more of the write functions can be
   * used. Because of this it's probably best if the entire fuction is run in a
   * critical section.
   */
  block *old_blk = blk_ptr;

  /* Switch the blocks: */
  int i;
  for (i = 0; i < (sizeof(blk_array) / sizeof(block *)); i++) {
    if ((old_blk != blk_array[i]) && (blk_array[i]->locked == false)) {
      blk_ptr = blk_array[i];
    }
  }

  /* Lock the block as we don't want to write to it while reading from it */
  old_blk->locked = true;

  /* Set message length: */
  uint16_t length = old_blk->cursor - START_CURSOR;

  union {
    uint16_t i;
    uint8_t bytes[2];
  } dest;
  dest.i = length;
  old_blk->array[2] = dest.bytes[0];
  old_blk->array[3] = dest.bytes[1];

  /* Set crc: */
  union {
    uint32_t i;
    uint8_t bytes[4];
  } crc;
  crc.i = sg_telem_calc_crc32(old_blk->array, old_blk->cursor);

  old_blk->array[old_blk->cursor] = crc.bytes[0];
  old_blk->array[old_blk->cursor + 1] = crc.bytes[1];
  old_blk->array[old_blk->cursor + 2] = crc.bytes[2];
  old_blk->array[old_blk->cursor + 3] = crc.bytes[3];
  old_blk->cursor += 4;

  /* Set ETX: */
  old_blk->array[old_blk->cursor] = 0x03;
  old_blk->cursor += 1;

  /* Send old_blk */
  sg_telem_transmit(old_blk->array, old_blk->cursor);


  /* If the pointer is still the same we don't have any availible blocks and
   * have to wait until we do.
   */
  if (blk_ptr == old_blk) {
    return SG_TELEM_NO_BLOCKS_AVAILIBLE;
  }

  return SG_TELEM_OK;
}

/** Resets the cursor and unlocks the block */
void clear_block(block *blk) {
  // As we will write over all values before the cursor we don't have to
  // write over the array with zeros.
  blk->cursor = START_CURSOR;
  blk->locked = false;
}

/*#### Public functions ####*/

void print_block() {
  printf("block = [ ");
  int i;
  for (i = 0; i < blk1.cursor; i++) {
    if ((i % 16) == 0) {
      printf("\n  ");
    }
    printf("%02x, ", blk1.array[i]);
  }
  printf("\n]\n");
}

sg_telem_status _sg_telem_write_event_header(uint32_t timestamp, uint16_t id,
                                       uint32_t size) {
  /* Bounds checking:
   * We don't want to over fill the array, this means leaving space for a 32-bit
   * CRC and 8-bit ETX. If we don't have enough space we want to flush the
   * current block and request a new one.
   */
  if ((BLOCK_SIZE - blk_ptr->cursor) < HEADER_SIZE + size + END_SIZE) {
    sg_telem_status result = flush_block();
    if (result != SG_TELEM_OK) {
      return result;
    }
  }

  /* If the current block is locked something has gone horribly wrong and we
   * want to abort.
   */
  if (blk_ptr->locked == true) {
    return SG_TELEM_BLOCK_LOCKED;
  }

  /* Write timestamp */
  _sg_telem_write_uint32_t(timestamp);

  /* Write id */
  _sg_telem_write_uint16_t(id);

  return SG_TELEM_OK;
}

sg_telem_status _sg_telem_write_uint8_t(uint8_t value) {
  blk_ptr->array[blk_ptr->cursor] = value;
  blk_ptr->cursor += 1;

  return SG_TELEM_OK;
};

sg_telem_status _sg_telem_write_uint16_t(uint16_t value) {
  union {
    uint16_t i;
    uint8_t bytes[2];
  } dest;
  dest.i = value;

  blk_ptr->array[blk_ptr->cursor] = dest.bytes[0];
  blk_ptr->array[blk_ptr->cursor + 1] = dest.bytes[1];
  blk_ptr->cursor += 2;

  return SG_TELEM_OK;
};

sg_telem_status _sg_telem_write_uint32_t(uint32_t value) {
  union {
    uint32_t i;
    uint8_t bytes[4];
  } dest;
  dest.i = value;

  blk_ptr->array[blk_ptr->cursor] = dest.bytes[0];
  blk_ptr->array[blk_ptr->cursor + 1] = dest.bytes[1];
  blk_ptr->array[blk_ptr->cursor + 2] = dest.bytes[2];
  blk_ptr->array[blk_ptr->cursor + 3] = dest.bytes[3];
  blk_ptr->cursor += 4;

  return SG_TELEM_OK;
};

sg_telem_status _sg_telem_write_uint64_t(uint64_t value) {
  union {
    uint64_t i;
    uint8_t bytes[8];
  } dest;
  dest.i = value;

  blk_ptr->array[blk_ptr->cursor] = dest.bytes[0];
  blk_ptr->array[blk_ptr->cursor + 1] = dest.bytes[1];
  blk_ptr->array[blk_ptr->cursor + 2] = dest.bytes[2];
  blk_ptr->array[blk_ptr->cursor + 3] = dest.bytes[3];
  blk_ptr->array[blk_ptr->cursor + 4] = dest.bytes[4];
  blk_ptr->array[blk_ptr->cursor + 5] = dest.bytes[5];
  blk_ptr->array[blk_ptr->cursor + 6] = dest.bytes[6];
  blk_ptr->array[blk_ptr->cursor + 7] = dest.bytes[7];
  blk_ptr->cursor += 8;

  return SG_TELEM_OK;
};

sg_telem_status _sg_telem_write_int8_t(int8_t value) {
  blk_ptr->array[blk_ptr->cursor] = value;
  blk_ptr->cursor += 1;

  return SG_TELEM_OK;
};

sg_telem_status _sg_telem_write_int16_t(int16_t value) {
  union {
    int16_t i;
    uint8_t bytes[2];
  } dest;
  dest.i = value;

  blk_ptr->array[blk_ptr->cursor] = dest.bytes[0];
  blk_ptr->array[blk_ptr->cursor + 1] = dest.bytes[1];
  blk_ptr->cursor += 2;

  return SG_TELEM_OK;
};

sg_telem_status _sg_telem_write_int32_t(int32_t value) {
  union {
    int32_t i;
    uint8_t bytes[4];
  } dest;
  dest.i = value;

  blk_ptr->array[blk_ptr->cursor] = dest.bytes[0];
  blk_ptr->array[blk_ptr->cursor + 1] = dest.bytes[1];
  blk_ptr->array[blk_ptr->cursor + 2] = dest.bytes[2];
  blk_ptr->array[blk_ptr->cursor + 3] = dest.bytes[3];
  blk_ptr->cursor += 4;

  return SG_TELEM_OK;
};

sg_telem_status _sg_telem_write_int64_t(int64_t value) {
  union {
    int64_t i;
    uint8_t bytes[8];
  } dest;
  dest.i = value;

  blk_ptr->array[blk_ptr->cursor] = dest.bytes[0];
  blk_ptr->array[blk_ptr->cursor + 1] = dest.bytes[1];
  blk_ptr->array[blk_ptr->cursor + 2] = dest.bytes[2];
  blk_ptr->array[blk_ptr->cursor + 3] = dest.bytes[3];
  blk_ptr->array[blk_ptr->cursor + 4] = dest.bytes[4];
  blk_ptr->array[blk_ptr->cursor + 5] = dest.bytes[5];
  blk_ptr->array[blk_ptr->cursor + 6] = dest.bytes[6];
  blk_ptr->array[blk_ptr->cursor + 7] = dest.bytes[7];
  blk_ptr->cursor += 8;

  return SG_TELEM_OK;
};

sg_telem_status _sg_telem_write_float_t(float value) {
  union {
    float i;
    uint8_t bytes[4];
  } dest;
  dest.i = value;

  blk_ptr->array[blk_ptr->cursor] = dest.bytes[0];
  blk_ptr->array[blk_ptr->cursor + 1] = dest.bytes[1];
  blk_ptr->array[blk_ptr->cursor + 2] = dest.bytes[2];
  blk_ptr->array[blk_ptr->cursor + 3] = dest.bytes[3];
  blk_ptr->cursor += 4;

  return SG_TELEM_OK;
};

sg_telem_status _sg_telem_write_double_t(double value) {
  union {
    double i;
    uint8_t bytes[8];
  } dest;
  dest.i = value;

  blk_ptr->array[blk_ptr->cursor] = dest.bytes[0];
  blk_ptr->array[blk_ptr->cursor + 1] = dest.bytes[1];
  blk_ptr->array[blk_ptr->cursor + 2] = dest.bytes[2];
  blk_ptr->array[blk_ptr->cursor + 3] = dest.bytes[3];
  blk_ptr->array[blk_ptr->cursor + 4] = dest.bytes[4];
  blk_ptr->array[blk_ptr->cursor + 5] = dest.bytes[5];
  blk_ptr->array[blk_ptr->cursor + 6] = dest.bytes[6];
  blk_ptr->array[blk_ptr->cursor + 7] = dest.bytes[7];
  blk_ptr->cursor += 8;

  return SG_TELEM_OK;
};

sg_telem_status _sg_telem_write_bool(bool value) {
  blk_ptr->array[blk_ptr->cursor] = (uint8_t)value;
  blk_ptr->cursor += 1;

  return SG_TELEM_OK;
};
