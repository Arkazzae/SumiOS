/* How strong the closed drivers may send, in dBm at the antenna's connection.
 * This is the only place. For Wi-Fi the PHY's table (idf/sdkconfig.h), the
 * country and the library's own limit (station.c) all take it from here.
 *
 * Europe allows 20 dBm in this band with the antenna's gain in it (EN 300 328).
 * The gain of the board's antenna is not published, so 3 dB are left for it.
 * The library knows steps and takes 16.5 dBm for this one.
 *
 * Bluetooth LE puts all of it into 1 MHz, where the same rule allows 10 dBm, so
 * with the antenna's 3 dB it is 6. bluetooth.c hands it to the controller, whose
 * steps are 3 dB, and hci.c reads it back before anything is sent. */
#pragma once
#define VENDOR_DBM 17
#define VENDOR_BLE_DBM 6
