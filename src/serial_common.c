#include "serial.h"

#include <stdlib.h>

PtxSerialBaud ptx_serial_baud_from_string(const char *text) {
    if (!text) return 0;
    long value = strtol(text, NULL, 10);
    switch (value) {
    case 9600:   return PTX_SERIAL_BAUD_9600;
    case 19200:  return PTX_SERIAL_BAUD_19200;
    case 38400:  return PTX_SERIAL_BAUD_38400;
    case 57600:  return PTX_SERIAL_BAUD_57600;
    case 115200: return PTX_SERIAL_BAUD_115200;
    case 230400: return PTX_SERIAL_BAUD_230400;
    case 460800: return PTX_SERIAL_BAUD_460800;
    case 921600: return PTX_SERIAL_BAUD_921600;
    case 1000000: return PTX_SERIAL_BAUD_1000000;
    case 2000000: return PTX_SERIAL_BAUD_2000000;
    default:     return 0;
    }
}
