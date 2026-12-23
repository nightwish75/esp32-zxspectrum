#pragma once
#include <Wire.h>
#include <functional>
#include "Emulator/keyboard_defs.h"

class MPR121Keyboard {
public:
    MPR121Keyboard(std::function<void(SpecKeys, bool)> keyCallback);
    void begin();
    void loop();
    void attachIRQ(uint8_t irqPin);  // Ustawia pin IRQ do monitorowania w pętli

private:
    std::function<void(SpecKeys, bool)> onKeyChange;
    
    // Znormalizowany stan klawiszy (1 = wciśnięty, 0 = zwolniony)
    uint16_t lastState[4] = {0, 0, 0, 0};
    uint8_t addresses[4] = {0x5A, 0x5B, 0x5C, 0x5D};
    
    uint8_t irqPin = 0;      // Numer pinu IRQ (np. 34)
    bool irqEnabled = false; // Flaga włączająca monitorowanie pinu IRQ

    void initMPR121_Touch(uint8_t addr);
    void initMPR121_Hybrid_5C();
    void initMPR121_Hybrid_5B();
    
    uint16_t readTouchStatus(uint8_t addr);
    uint8_t readGPIOStatus(uint8_t addr);
    SpecKeys getKeyFromPin(uint8_t module, uint8_t pin);
    
    void checkAllModules();  // Odczytuje wszystkie moduły i czyści ich rejestry IRQ
};
