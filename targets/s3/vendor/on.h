/* The one switch of a product with Espressif's closed radio drivers. It
 * stands apart from those of our own radio, S3_WIFI_ON and S3_BLE_ON: an
 * image has one radio or the other, never both.
 *
 * Off, an image holds nothing of this folder and nothing of the libraries,
 * and its build needs neither the network nor ESP-IDF. On is not joined with
 * the system yet, so sources.sh refuses it. build.sh here compiles and links
 * the driver alone. */
#pragma once
#ifndef S3_VENDOR_ON
#define S3_VENDOR_ON 0
#endif
#if S3_VENDOR_ON && ((defined S3_WIFI_ON && S3_WIFI_ON) || (defined S3_BLE_ON && S3_BLE_ON))
#error "S3_VENDOR_ON and the switches of our own radio exclude each other"
#endif
