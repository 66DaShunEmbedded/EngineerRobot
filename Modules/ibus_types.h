//
// Created by lhhlu on 18/10/2026.
//

#ifndef ER_IBUS_TYPES_H
#define ER_IBUS_TYPES_H

#define IBUS_CHANNELS         14U
#define IBUS_SENSOR_COUNT     10U

/* iBUS sensor types (2-byte values) */
#define IBUS_SENS_TYPE_INTV   0x00U   /* internal voltage, 0.01 V  */
#define IBUS_SENS_TYPE_TEMP   0x01U   /* temperature, (degC*10)+400 */
#define IBUS_SENS_TYPE_RPM    0x02U   /* RPM                        */
#define IBUS_SENS_TYPE_EXTV   0x03U   /* external voltage, 0.01 V  */

typedef struct
{
    /* SERVO port: channels received from the receiver */
    uint16_t channel[IBUS_CHANNELS];  /* typically 1000..2000 */
    uint8_t  servo_link;              /* 1 = valid frames arriving */
    uint32_t servo_frames;            /* good frames */
    uint32_t servo_bad_checksum;
    uint32_t servo_uart_errors;
    uint32_t servo_last_tick;

    /* SENS port: values reported to the transmitter, sensor address = index + 1 */
    uint16_t sensor_value[IBUS_SENSOR_COUNT];
    uint32_t sens_polls;              /* valid requests from the receiver */
    uint32_t sens_replies;            /* replies sent */
    uint32_t sens_bad_checksum;
    uint32_t sens_uart_errors;
    uint8_t  sens_last_cmd;           /* last command byte (cmd | address) */
    uint16_t sens_discovered;         /* bit n set = address n discovered */
} IBUSData;

#endif //ER_IBUS_TYPES_H
