ESP32 ZXSpectrum emulator is a hobby project forked from esp32-rainbow project.
Main reason was poor performance touch keyboard made with CD4026 ICs so I decided to use dedicated MPR121 touch modules instead which was great improvement.
My first attempt was with regular Esp32-WROOM module since it has enough computing power yet it lacks memory (no PSRAM) - it was poor choice since base RAM is barely enough for 48k ZXSpectrum emulation.
Even that required hard maneuvers to make it work. 
So I went after Esp32-S3-N8R2 - because i got one already :P.
This also required me to scrap TimeTravel feature - which was huge memory eater - it can only run on R8 esp.

My additions:
- 4 x MPR121 touch modules for keyboard.
- micro-joystick on my board + emulation switching between KEMPSTON, SINCLAIR1, SINCLAIR2, CURSOR and Q_A_O_P_SPACE KEYBOARD (many games don't have KEMPSTON).
- emulator memory allocation changes to use PSRAM instead of regular RAM because it is hard to find enough continuous chunks to allocate.
- SPI remapping so now TFT uses FSPI and SDCard reader uses HSPI.
- LM386 audio amplifier (unfortunately esp32-s3 doesn't have DAC on board like esp32-WROOM had)
- Extension port which can be used from z80 code - it has UART and 10 IO signals with 5V TTL levels. Used with four IN/OUT ports - this actually can be used to drive ancient devices, emulate LPT or COM ports.
- USB Charger module and step-up supply module with two 18650 Li-ion batteries.
- and maybe some more...

My thanks to atomic14 and his crew for inspiration and codebase.
