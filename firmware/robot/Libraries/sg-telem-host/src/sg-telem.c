#include "sg-telem.h"
#include "write_fns.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define STX 0x02
#define ETX 0x03

#define PROTO_VERSION 0x01, 0x00

// | STX (0x02)| Message id (1 byte) | length (2 bytes) |
// | payload (variable) |
// | crc (4 bytes) | ETX (0x03) |
// The max allowed length for a message
#define MAX_MESSAGE_LEN 1438
// Required bytes in the message that are not the payload
#define FORMAT_OVERHEAD (1 + 1 + 2 + 4 + 1)
// Max allowed payload length
#define MAX_PAYLOAD_LENGTH (MAX_MESSAGE_LEN - FORMAT_OVERHEAD)

uintptr_t get_start_prt() { return (uintptr_t)&__sg_telem_start; }
uintptr_t get_end_prt() { return (uintptr_t)&__sg_telem_end; }

/* Buffer for data transmited from the host. */
static uint8_t tx_buffer[1500];

/* Buffer for data received by the host. */
static uint8_t rx_buffer[1500];

/* Indicates whether we are currently transmitting something */
static bool transmitting = false;

sg_telem_status sg_telem_compose_message(uint8_t msg_id, uint8_t* payload, uint16_t payload_len)
{
    // Check if payload can fit
    if (payload_len > MAX_PAYLOAD_LENGTH) {
        return SG_TELEM_PAYLOAD_TOO_LARGE;
    }

    // Add STX
    tx_buffer[0] = 0x02;

    // Add message id
    tx_buffer[1] = msg_id;

    // Add payload length
    tx_buffer[2] = payload_len & 0xFF;          // Lower bytes
    tx_buffer[3] = (payload_len & 0xFF00) >> 8; // Upper bytes

    // Add payload
    memcpy(tx_buffer + 4, payload, payload_len);

    // Calculate and add crc
    uint32_t crc = sg_telem_calc_crc32(tx_buffer, payload_len + 4);
    tx_buffer[payload_len + 4] = crc & 0xFF;
    tx_buffer[payload_len + 4 + 1] = (crc & 0xFF00) >> 8;
    tx_buffer[payload_len + 4 + 2] = (crc & 0xFF0000) >> 16;
    tx_buffer[payload_len + 4 + 3] = (crc & 0xFF000000) >> 24;

    // Add ETX
    tx_buffer[payload_len + 8] = 0x03;

    return SG_TELEM_OK;
}

sg_telem_status sg_telem_proto_initcomms(uint8_t robot_id, uint16_t* size)
{
    // Payload: | Protocol version (2B) | Robot ID (1B) |
    uint8_t payload[3] = {PROTO_VERSION, robot_id};

    sg_telem_compose_message(0x00, payload, 3);
    *size = FORMAT_OVERHEAD;

    return SG_TELEM_OK;
}

sg_telem_status sg_telem_proto_field_ids(uint8_t index)
{
    uintptr_t start = get_start_prt();
    uintptr_t end = get_end_prt();
    uint32_t len = (uint32_t)end - start;
    // printf("Field ID len: %u\n", len);
    uint8_t* field_ids_ptr;
    uint16_t write_length;

#define MAX_FIELD_IDS_LEN (MAX_PAYLOAD_LENGTH - 1)

    if (MAX_FIELD_IDS_LEN * index > len) {
        // If we are trying to index out of bounds send nothing
        printf("1\n");
        field_ids_ptr = (uint8_t*)get_start_prt();
        write_length = 0;
    } else if (MAX_FIELD_IDS_LEN * (index + 1) < len) {
        printf("2\n");
        field_ids_ptr = (uint8_t*)(get_start_prt() + (MAX_FIELD_IDS_LEN * index));
        write_length = MAX_FIELD_IDS_LEN;
    } else {
        printf("3\n");
        field_ids_ptr = (uint8_t*)(get_start_prt() + (MAX_FIELD_IDS_LEN * index));
        write_length = len - (MAX_FIELD_IDS_LEN * index);
    }

    static uint8_t payload_buffer[MAX_PAYLOAD_LENGTH] = {0};
    // Add index field
    payload_buffer[0] = index;

    // Move data into buffer, TODO: This can probably be done more eficiently so
    // we don't have to do two memcpy:s
    memcpy(&payload_buffer[1], field_ids_ptr, write_length);

    sg_telem_status status = sg_telem_compose_message(0x03, payload_buffer, write_length + 1);
    if (status != SG_TELEM_OK) {
        return status;
    }

    return SG_TELEM_OK;
}

sg_telem_status sg_telem_send_field_ids()
{
    uintptr_t start = get_start_prt();
    uintptr_t end = get_end_prt();
    uint32_t len = (uint32_t)end - start;

    // + 1 - 1 to round up
    uint32_t n_messages = ((len + (MAX_PAYLOAD_LENGTH - 1 + 1)) / (MAX_PAYLOAD_LENGTH - 1)) + 1;

    uint32_t i;
    for (i = 0; i < n_messages; i++) {
        sg_telem_status status = sg_telem_proto_field_ids(i);
        if (status != SG_TELEM_OK) {
            return status;
        }

        // TODO: handle sending the correct length
        status = sg_telem_transmit(tx_buffer, MAX_MESSAGE_LEN);
        if (status != SG_TELEM_OK) {
            return status;
        }
    }

    return SG_TELEM_OK;
}

sg_telem_status sg_telem_handle_message(uint8_t* buf, uint32_t length, sg_telem_message* return_message)
{
    // Message format is:
    // | STX 0x02 | Msgid (1B) | len (2B) | payload (var) | crc (4B) | ETX (0x03) |

    // Check ETX and truncate the length to it
    uint32_t i;
    for (i = length - 1; i >= 1; i -= 1) {
        if (i == 1) {
            // We have looped through the entire message and not found any ETX
            // so it does not exist
            return SG_TELEM_NO_ETX;
        }

        if (buf[i] == 0x03) {
            // We have found ETX so that should be the length of the message
            length = i + 1;
            break;
        }
    }

    // Check if message length is plausible
    if (length < FORMAT_OVERHEAD) {
        return SG_TELEM_MESSAGE_TOO_SHORT;
    }
    if (length > MAX_MESSAGE_LEN) {
        return SG_TELEM_MESSAGE_TOO_LONG;
    }

    // Check STX
    if (buf[0] != 0x02) {
        return SG_TELEM_NO_STX;
    }

    // Check if payload length is correct
    uint16_t payload_len = (uint16_t)buf[2] | ((uint16_t)buf[3] << 8);
    if (payload_len != length - FORMAT_OVERHEAD) {
        return SG_TELEM_INCORECT_PAYLOAD_LENGTH;
    }

    // Check crc
    // length -5 too acount for crc and ETX at the end of the message
    uint32_t calc_crc = sg_telem_calc_crc32(buf, length - 5);
    uint32_t crc = (uint32_t)buf[length - 5] | (uint32_t)buf[length - 4] << 8 | (uint32_t)buf[length - 3] << 16 | (uint32_t)buf[length - 2] << 24;

    if (crc != calc_crc) {
        return SG_TELEM_INCORECT_CRC;
    }

    return_message->msg_id = (sg_telem_msg_id)buf[1];
    return_message->payload = &buf[4];
    return_message->length = length - FORMAT_OVERHEAD;

    return SG_TELEM_OK;
}

sg_telem_status sg_telem_initialize_radio(uint8_t robot_id)
{
    // If we are already transmitting we don't want to send another message.
    if (transmitting) {
        return SG_TELEM_ALREADY_TRANSMITTING;
    }
    transmitting = true;

    uint16_t size;
    /* Send initcomms */
    sg_telem_status status = sg_telem_proto_initcomms(robot_id, &size);
    if (status != SG_TELEM_OK) {
        return status;
    }

    status = sg_telem_transmit(tx_buffer, size);
    if (status != SG_TELEM_OK) {
        return status;
    }

    /* Read ack */
    status = sg_telem_receive(rx_buffer, FORMAT_OVERHEAD + 1);
    if (status != SG_TELEM_OK) {
        return status;
    }

    sg_telem_message message;
    status = sg_telem_handle_message(rx_buffer, FORMAT_OVERHEAD + 1, &message);
    if (status != SG_TELEM_OK) {
        return status;
    }

    /* Send field identifiers */
    status = sg_telem_send_field_ids();
    if (status != SG_TELEM_OK) {
        return status;
    }

    transmitting = false;
    return SG_TELEM_OK;
}

sg_telem_status sg_telem_print_tx_buffer()
{
    printf("tx_buffer = [ ");
    int i;
    for (i = 0; i < 64; i++) {
        if ((i % 16) == 0) {
            printf("\n  ");
        }
        printf("0x%02x, ", tx_buffer[i]);
    }
    printf("\n]\n");

    return SG_TELEM_OK;
}

sg_telem_status sg_telem_print_field_ids()
{
    uintptr_t start = get_start_prt();
    uintptr_t end = get_end_prt();
    uint32_t len = (uint32_t)end - start;

    printf("field_ids = [ ");
    int i;
    for (i = 0; i < len; i++) {
        if ((i % 16) == 0) {
            printf("\n  ");
        }
        printf("%02x, ", *(uint8_t*)(get_start_prt() + i));
    }
    printf("\n]\n");

    return SG_TELEM_OK;
}
