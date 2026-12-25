#include "MPR121Keyboard.h"

MPR121Keyboard::MPR121Keyboard(std::function<void(SpecKeys, bool)> keyCallback) 
    : onKeyChange(keyCallback), irqPin(0), irqEnabled(false) {
    for (int i = 0; i < 4; i++) {
        lastState[i] = 0;
    }
}

void MPR121Keyboard::begin() {
    Wire.begin(21, 22);
    
    initMPR121_Touch(0x5A);
    initMPR121_Touch(0x5D);
    initMPR121_Hybrid_5C();
    initMPR121_Hybrid_5B();
}

void MPR121Keyboard::attachIRQ(uint8_t pin) {
    irqPin = pin;
    irqEnabled = true;
    pinMode(irqPin, INPUT_PULLUP);
}


void MPR121Keyboard::initMPR121_Touch(uint8_t addr) {
    // 1. Stop
    Wire.beginTransmission(addr);
    Wire.write(0x5E); Wire.write(0x00);
    Wire.endTransmission();
    delay(1);

    // 2. Progi dotyku i zwolnienia (dobre wartości domyślne)
    Wire.beginTransmission(addr);
    Wire.write(0x41); Wire.write(0x10); // Touch threshold
    Wire.write(0x42); Wire.write(0x0A); // Release threshold
    Wire.endTransmission();

    // 3. Start: Tryb pracy (Run), 12 elektrod
    Wire.beginTransmission(addr);
    Wire.write(0x5E); Wire.write(0x8C); // Bit 7 = 1 (Run), Bity 0-3 = 12 (0x0C)
    Wire.endTransmission();
    delay(1);
}

void MPR121Keyboard::initMPR121_Hybrid_5C() {
    uint8_t addr = 0x5C;
    // 1. Stop
    Wire.beginTransmission(addr);
    Wire.write(0x5E); Wire.write(0x00);
    Wire.endTransmission();
    delay(1);

    // 2. GPIO Control 1: Włączenie trybu GPIO dla ELE8, ELE9, ELE10, ELE11 (bity 0,1,2,3)
    Wire.beginTransmission(addr);
    Wire.write(0x74); Wire.write(0x0F); 
    Wire.endTransmission();

    // 3. GPIO Pull-up Enable: Włączenie wewnętrznych rezystorów pull-up dla ELE8..11
    Wire.beginTransmission(addr);
    Wire.write(0x75); Wire.write(0x0F); 
    Wire.endTransmission();

    // 4. GPIO Direction: Ustawienie ELE8..11 jako WEJŚCIA (0 = input)
    Wire.beginTransmission(addr);
    Wire.write(0x77); Wire.write(0x00); 
    Wire.endTransmission();

    // 5. Start: Tryb pracy (Run), ale skanowanie TYLKO 8 elektrod (ELE0-ELE7).
    // ELE8-ELE11 są obsłużone przez GPIO i pominięte w skanowaniu pojemnościowym.
    Wire.beginTransmission(addr);
    Wire.write(0x5E); Wire.write(0x88); // Bit 7 = 1 (Run), Bity 0-3 = 8
    Wire.endTransmission();
    delay(1);
}

void MPR121Keyboard::initMPR121_Hybrid_5B() {
    uint8_t addr = 0x5B;
    // 1. Stop
    Wire.beginTransmission(addr);
    Wire.write(0x5E); Wire.write(0x00);
    Wire.endTransmission();
    delay(1);

    // 2. GPIO Control 1: Włączenie trybu GPIO dla ELE8, ELE9, ELE10, ELE11
    //    bity 0, 1, 2, 3 = 0000 1111 = 0x0F
    Wire.beginTransmission(addr);
    Wire.write(0x74); Wire.write(0x0F); 
    Wire.endTransmission();

    // 3. GPIO Pull-up Enable: Włączenie pull-up dla ELE8..ELE11
    Wire.beginTransmission(addr);
    Wire.write(0x75); Wire.write(0x0F); 
    Wire.endTransmission();

    // 4. GPIO Direction: Ustawienie jako WEJŚCIA
    Wire.beginTransmission(addr);
    Wire.write(0x77); Wire.write(0x00); 
    Wire.endTransmission();

    // 5. Start: Tryb pracy (Run), 12 elektrod.
    //    Rejestry GPIO nadpisują zachowanie pinów 8-11.
    Wire.beginTransmission(addr);
    Wire.write(0x5E); Wire.write(0x8C); // Bit 7 = 1 (Run), Bity 0-3 = 12 (0x0C)
    Wire.endTransmission();
    delay(1);
}

uint16_t MPR121Keyboard::readTouchStatus(uint8_t addr) {
    Wire.beginTransmission(addr);
    Wire.write(0x00); // Rejestr Touch Status LSB
    Wire.endTransmission(false);
    Wire.requestFrom(addr, (uint8_t)2);
    if (Wire.available() >= 2) {
        uint16_t status = Wire.read();
        status |= (Wire.read() << 8);
        return status;
    }
    return 0;
}

uint8_t MPR121Keyboard::readGPIOStatus(uint8_t addr) {
    Wire.beginTransmission(addr);
    Wire.write(0x76); // Rejestr GPIO Data
    Wire.endTransmission(false);
    Wire.requestFrom(addr, (uint8_t)1);
    if (Wire.available() >= 1) {
        return Wire.read();
    }
    return 0xFF; // Domyślnie wysoki (nie wciśnięty, dzięki pull-up)
}

SpecKeys MPR121Keyboard::getKeyFromPin(uint8_t module, uint8_t pin) {
    // Moduł 1 (0x5A) - czysty dotyk
    if (module == 0) {
        const SpecKeys map[] = {SPECKEY_SHIFT, SPECKEY_A, SPECKEY_Q, SPECKEY_1, SPECKEY_Z, SPECKEY_S, SPECKEY_W, SPECKEY_2, SPECKEY_X, SPECKEY_D, SPECKEY_E, SPECKEY_3};
        return map[pin];
    }
    // Moduł 2 (0x5B) - hybryda (piny 8-11 to GPIO)
if (module == 1) {
    const SpecKeys map[] = {
        SPECKEY_C,      // pin 0
        SPECKEY_F,      // pin 1
        SPECKEY_R,      // pin 2
        SPECKEY_4,      // pin 3
        SPECKEY_V,      // pin 4
        SPECKEY_G,      // pin 5
        SPECKEY_T,      // pin 6
        SPECKEY_5,      // pin 7
        JOYK_FIRE,      // pin 8  - GPIO
        SPECKEY_FX1,    // pin 9  - GPIO (NOWY)
        SPECKEY_FX2,    // pin 10 - GPIO (NOWY)
        SPECKEY_MENU    // pin 11 - GPIO (BOOT_EM)
    };
    return map[pin];
}
    // Moduł 3 (0x5C) - hybryda (piny 8-11 to GPIO)
    if (module == 2) {
        const SpecKeys map[] = {SPECKEY_B, SPECKEY_H, SPECKEY_Y, SPECKEY_6, SPECKEY_N, SPECKEY_J, SPECKEY_U, SPECKEY_7, JOYK_LEFT, JOYK_RIGHT, JOYK_UP, JOYK_DOWN};
        return map[pin];
    }
    // Moduł 4 (0x5D) - czysty dotyk
    if (module == 3) {
        const SpecKeys map[] = {SPECKEY_M, SPECKEY_K, SPECKEY_I, SPECKEY_8, SPECKEY_SYMB, SPECKEY_L, SPECKEY_O, SPECKEY_9, SPECKEY_SPACE, SPECKEY_ENTER, SPECKEY_P, SPECKEY_0};
        return map[pin];
    }
    return SPECKEY_NONE;
}

void MPR121Keyboard::loop() {
    // Sprawdź czy IRQ jest aktywne (LOW)
    if (irqEnabled) {
        // Odczytuj tak długo, aż IRQ wróci do HIGH
        while (digitalRead(irqPin) == LOW) {
            checkAllModules();
        }
    } else {
        // Fallback: polling bez IRQ (np. co 10ms)
        static unsigned long lastPoll = 0;
        if (millis() - lastPoll > 10) {
            lastPoll = millis();
            checkAllModules();
        }
    }
}

void MPR121Keyboard::checkAllModules() {
    for (int i = 0; i < 4; i++) {
        uint8_t addr = addresses[i];
        
        // Odczyt rejestru statusu dotyku (0x00) - to czyści IRQ w danym module
        uint16_t currentTouch = readTouchStatus(addr);
        uint8_t currentGPIO = readGPIOStatus(addr);

        for (int pin = 0; pin < 12; pin++) {
            bool isPressed = false;
            bool isGPIOPin = false;
            
            if (addr == 0x5C && pin >= 8) isGPIOPin = true;
            if (addr == 0x5B && pin >= 8) isGPIOPin = true;  // Piny 8, 9, 10, 11 to GPIO

            if (isGPIOPin) {
                isPressed = ((currentGPIO & (1 << (pin - 8))) == 0);
            } else {
                isPressed = ((currentTouch & (1 << pin)) != 0);
            }

            bool prevPressed = ((lastState[i] & (1 << pin)) != 0);

            if (isPressed != prevPressed) {
                SpecKeys key = getKeyFromPin(i, pin);
                if (key != SPECKEY_NONE) {
                    onKeyChange(key, isPressed);
                }
                
                if (isPressed) {
                    lastState[i] |= (1 << pin);
                } else {
                    lastState[i] &= ~(1 << pin);
                }
            }
        }
    }
}

