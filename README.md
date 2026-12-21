# ESP32 Modbus + SSD1306 native firmware

Firmware MicroPython para **ESP32-WROOM-32 (ESP32 clásico)**, basado en el flujo de compilación del proyecto `cyd-st7789-firmware`, pero sin LVGL ni periféricos específicos del CYD.

## Objetivo

Exponer dos módulos compilados dentro del firmware:

- `modbus`: comunicación Modbus RTU/TCP y acceso desde MicroPython.
- `oled`: controlador SSD1306 I2C, 128x64, con SDA/SCL y dirección configurables.

No se incluyen módulos Python externos para estas funciones.

## Estado

Este repositorio está en fase de portabilidad inicial. El primer hito es construir MicroPython para `ESP32_GENERIC` con el sistema de módulos C nativos. Las APIs completas de Modbus y OLED se incorporarán después de validar la base de compilación.

Las bibliotecas de referencia son proyectos Arduino. No se compilan directamente en MicroPython: sus capas de transporte (`Stream`, `HardwareSerial`, `WiFiClient`, `WiFiServer`, `Wire`) deben sustituirse por ESP-IDF/MicroPython. Se conservarán sus protocolos y comportamiento donde sea técnicamente compatible.

## Hardware objetivo

- ESP32-WROOM-32 clásico.
- Flash: configuración genérica de 4 MB; debe ajustarse si el módulo tiene otra capacidad.
- OLED: SSD1306 I2C 128x64, dirección por defecto 0x3C (0x3D configurable).
- Pines I2C configurables desde Python.

## Compilar

El workflow de GitHub Actions compila MicroPython para `ESP32_GENERIC` en ESP-IDF 5.4.2. Ejecutar desde **Actions → Build ESP32 firmware**.

## Referencias

- https://github.com/Andreeu3000/cyd-st7789-firmware
- https://github.com/emelianov/modbus-esp8266
- https://github.com/ThingPulse/esp8266-oled-ssd1306

Los proyectos originales conservan sus respectivas licencias. Este firmware no implica que sus APIs Arduino sean compatibles sin adaptación.
