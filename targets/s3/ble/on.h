/* The one switch of a product with Bluetooth. S3_BLE_ON 1 turns on everything
 * that only works together:
 *
 *   S3_BLE        the task, the interrupt, the Keyboard app's way to the radio
 *   S3_BLE_SHOWN  the rows of the shell, so that Bluetooth can be switched off
 *   S3_BLE_TX     the driver that sends, peripheral.c
 *   BLE_TRANSMIT  the link layer's side of it, ll.c
 *
 * It needs S3_WIFI_ON as well, whose switch brings the PHY's transmit set-up.
 *
 * With Espressif's closed controller (S3_VENDOR_BLE, vendor/on.h) the task, the
 * rows and the host are the same, and vendor/ble_radio.h stands in the place of
 * our radio.
 *
 * Off, an image holds no Bluetooth code at all. sources.sh takes the value
 * from the line below, or from S3_BLE_ON in its environment. With 1 it
 * includes this file before every file of the board and compiles this
 * folder. ll.h and peripheral.h include it too: a part alone is an error in a
 * build for the chip. Host tests turn on single parts. */
#pragma once
#ifndef S3_BLE_ON
#define S3_BLE_ON 0
#endif

/* 2 when nobody has named the part. */
#ifdef S3_BLE_TX
#define ON_DRIVER S3_BLE_TX
#else
#define ON_DRIVER 2
#endif
#ifdef BLE_TRANSMIT
#define ON_LINK BLE_TRANSMIT
#else
#define ON_LINK 2
#endif

#if S3_BLE_ON
#if !ON_DRIVER || !ON_LINK
#error "S3_BLE_ON needs S3_BLE_TX and BLE_TRANSMIT: do not turn one off"
#endif
#undef S3_BLE
#undef S3_BLE_SHOWN
#undef S3_BLE_TX
#undef BLE_TRANSMIT
#define S3_BLE 1
#define S3_BLE_SHOWN 1
#define S3_BLE_TX 1
#define BLE_TRANSMIT 1
#elif defined S3_VENDOR_BLE && S3_VENDOR_BLE
#if ON_DRIVER != 2 || ON_LINK != 2
#error "S3_VENDOR_BLE takes no part of our own radio"
#endif
#undef S3_BLE
#undef S3_BLE_SHOWN
#define S3_BLE 1
#define S3_BLE_SHOWN 1
#elif defined __XTENSA__
#if ON_DRIVER == 1 || ON_LINK == 1 || defined S3_BLE || defined S3_BLE_SHOWN
#error "only a part of Bluetooth is on: build with S3_BLE_ON=1 instead"
#endif
#endif

#undef ON_DRIVER
#undef ON_LINK
