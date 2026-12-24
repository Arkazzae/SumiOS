/* The switches of a product with Espressif's closed radio drivers. They stand
 * apart from those of our own radio, S3_WIFI_ON and S3_BLE_ON: an image has one
 * radio or the other, never both.
 *
 * S3_VENDOR_PRODUCT below is what a release has, and the only place that says
 * so. sources.sh gives it to every file of the product as S3_VENDOR_ON.
 * With S3_VENDOR_ON set to 0 in its environment a build has no Wi-Fi. The image
 * holds nothing of this folder and of the libraries, and its build needs neither
 * the network nor ESP-IDF. The images for the emulator are built so
 * (boot/build.sh). build.sh here compiles and links the driver alone.
 *
 * S3_VENDOR_BLE_PRODUCT says the same of the Bluetooth controller, which comes
 * only beside the Wi-Fi driver, as S3_VENDOR_BLE. It stays 0 until a keyboard
 * has worked over it on a Cardputer. */
#pragma once
#define S3_VENDOR_PRODUCT 1
#define S3_VENDOR_BLE_PRODUCT 0

/* A file that is compiled for anything else, such as a probe or a host test,
 * has no driver beside it. */
#ifndef S3_VENDOR_ON
#define S3_VENDOR_ON 0
#endif
#ifndef S3_VENDOR_BLE
#define S3_VENDOR_BLE 0
#endif
#if S3_VENDOR_ON && ((defined S3_WIFI_ON && S3_WIFI_ON) || (defined S3_BLE_ON && S3_BLE_ON))
#error "S3_VENDOR_ON and the switches of our own radio exclude each other"
#endif
#if S3_VENDOR_BLE && !S3_VENDOR_ON
#error "S3_VENDOR_BLE needs S3_VENDOR_ON"
#endif
