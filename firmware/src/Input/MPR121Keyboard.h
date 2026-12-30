#pragma once
#include <Arduino.h>
#include <Wire.h>
#include <functional>
#include "Emulator/keyboard_defs.h"

#define MPR121_SDA_PIN 21
#define MPR121_SCL_PIN 22
#define MPR121_IRQ_PIN 34 // Wymaga zewnętrznego rezystora pull-up 4.7k-10k do 3.3V

// Progi czułości dobrane pod papier + folię 200 µm (ok. 0.3 mm izolacji)
#define MPR121_TOUCH_THRESHOLD   18
#define MPR121_RELEASE_THRESHOLD 9

class MPR121Keyboard {
public:
    MPR121Keyboard(std::function<void(SpecKeys, bool)> keyCallback);
    void begin();
    void loop();
    void attachIRQ(uint8_t pin = MPR121_IRQ_PIN);

private:
    std::function<void(SpecKeys, bool)> onKeyChange;
    uint16_t lastState[4] = {0, 0, 0, 0};
    const uint8_t addresses[4] = {0x5A, 0x5B, 0x5C, 0x5D};

    uint8_t irqPin = MPR121_IRQ_PIN;
    bool irqEnabled = false;
    unsigned long lastPollTime = 0;

    void configureModule(uint8_t addr, uint8_t touchCount, uint8_t gpioMask8bit);
    void writeRegister(uint8_t addr, uint8_t reg, uint8_t value);
    uint16_t readTouchStatus(uint8_t addr);
    uint8_t readGPIOStatus(uint8_t addr);

    SpecKeys getKeyFromPin(uint8_t module, uint8_t pin);
    void checkAllModules();
};
