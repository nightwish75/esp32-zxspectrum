#include "MPR121Keyboard.h"

MPR121Keyboard::MPR121Keyboard(std::function<void(SpecKeys, bool)> keyCallback)
    : onKeyChange(keyCallback) {
    for (int i = 0; i < 4; i++) {
        lastState[i] = 0;
    }
}

void MPR121Keyboard::begin() {
    Wire.begin(MPR121_SDA_PIN, MPR121_SCL_PIN);
    Wire.setClock(400000);

    configureModule(0x5A, 12, 0x00); // 12x Touch
    configureModule(0x5B, 8,  0xF0); // 8x Touch + 4x GPIO (ELE8-11: FIRE, FX1, FX2, MENU)
    configureModule(0x5C, 8,  0xF0); // 8x Touch + 4x GPIO (ELE8-11: LEFT, RIGHT, UP, DOWN)
    configureModule(0x5D, 12, 0x00); // 12x Touch
}

void MPR121Keyboard::attachIRQ(uint8_t pin) {
    irqPin = pin;
    irqEnabled = true;
    pinMode(irqPin, INPUT); // GPIO 34 nie ma wewnętrznego pull-upa
}

void MPR121Keyboard::writeRegister(uint8_t addr, uint8_t reg, uint8_t value) {
    Wire.beginTransmission(addr);
    Wire.write(reg);
    Wire.write(value);
    Wire.endTransmission();
}

void MPR121Keyboard::configureModule(uint8_t addr, uint8_t touchCount, uint8_t gpioMask8bit) {
    // 1. Zatrzymaj układ przed zmianą rejestrów
    writeRegister(addr, 0x5E, 0x00);
    delay(1);

    // 2. Stabilne filtry baseline (zapobiegają "gubieniu" trzymanego SHIFT/SYMBOL)
    Wire.beginTransmission(addr);
    Wire.write(0x2B);
    Wire.write(0x01); // MHDR
    Wire.write(0x01); // NHDR
    Wire.write(0x0E); // NCLR
    Wire.write(0x00); // FDLR
    Wire.write(0x01); // MHDF
    Wire.write(0x01); // NHDF
    Wire.write(0xFF); // NCLF
    Wire.write(0x02); // FDLF
    Wire.endTransmission();

    // 3. Auto-Config na starcie (ACE=1, ARE=0) pod pady 8 mm
    Wire.beginTransmission(addr);
    Wire.write(0x7B); Wire.write(0x09); // AUTOCONFIG0
    Wire.write(0x7D); Wire.write(180);  // UPLIMIT
    Wire.write(0x7E); Wire.write(115);  // LOWLIMIT
    Wire.write(0x7F); Wire.write(155);  // TARGETLIMIT
    Wire.endTransmission();

    // 4. Progi dotyku i zwolnienia dla wszystkich 12 kanałów (0x41 - 0x58)
    Wire.beginTransmission(addr);
    Wire.write(0x41);
    for (int i = 0; i < 12; i++) {
        Wire.write(MPR121_TOUCH_THRESHOLD);
        Wire.write(MPR121_RELEASE_THRESHOLD);
    }
    Wire.endTransmission();

    // 5. Konfiguracja GPIO (zgodnie z datasheetem NXP MPR121: 0x73-0x78)
    if (gpioMask8bit > 0) {
        writeRegister(addr, 0x73, gpioMask8bit); // GPIO_CTL0: włącz pull-up/down
        writeRegister(addr, 0x74, gpioMask8bit); // GPIO_CTL1: 1 = pull-up do 3.3V
        writeRegister(addr, 0x77, gpioMask8bit); // GPIO_EN: włącz funkcję GPIO (ELE4-ELE11)
        writeRegister(addr, 0x78, 0x00);         // GPIO_DIR: 0 = wejście (Input)
    } else {
        writeRegister(addr, 0x77, 0x00);
    }

    // 6. Uruchom elektrody dotykowe z natychmiastowym załadowaniem baseline (0xC0)
    writeRegister(addr, 0x5E, 0xC0 | (touchCount & 0x0F));
    delay(20);
}

uint16_t MPR121Keyboard::readTouchStatus(uint8_t addr) {
    Wire.beginTransmission(addr);
    Wire.write(0x00); // Rejestr Touch Status (odczyt kasuje flagę IRQ)
    Wire.endTransmission(false);
    Wire.requestFrom(addr, (uint8_t)2);
    if (Wire.available() >= 2) {
        uint16_t status = Wire.read();
        status |= (Wire.read() << 8);
        return status & 0x0FFF;
    }
    return 0;
}

uint8_t MPR121Keyboard::readGPIOStatus(uint8_t addr) {
    Wire.beginTransmission(addr);
    Wire.write(0x75); // Rejestr GPIO_DATA (odczyt stanu pinów ELE4-ELE11)
    Wire.endTransmission(false);
    Wire.requestFrom(addr, (uint8_t)1);
    if (Wire.available() >= 1) {
        return Wire.read();
    }
    return 0xFF;
}

SpecKeys MPR121Keyboard::getKeyFromPin(uint8_t module, uint8_t pin) {
    if (module == 0) {
        const SpecKeys map[] = {
            SPECKEY_SHIFT, SPECKEY_A, SPECKEY_Q, SPECKEY_1,
            SPECKEY_Z, SPECKEY_S, SPECKEY_W, SPECKEY_2,
            SPECKEY_X, SPECKEY_D, SPECKEY_E, SPECKEY_3
        };
        return map[pin];
    }
    if (module == 1) {
        const SpecKeys map[] = {
            SPECKEY_C, SPECKEY_F, SPECKEY_R, SPECKEY_4,
            SPECKEY_V, SPECKEY_G, SPECKEY_T, SPECKEY_5,
            JOYK_FIRE, SPECKEY_FX1, SPECKEY_FX2, SPECKEY_MENU
        };
        return map[pin];
    }
    if (module == 2) {
        const SpecKeys map[] = {
            SPECKEY_B, SPECKEY_H, SPECKEY_Y, SPECKEY_6,
            SPECKEY_N, SPECKEY_J, SPECKEY_U, SPECKEY_7,
            JOYK_LEFT, JOYK_RIGHT, JOYK_UP, JOYK_DOWN
        };
        return map[pin];
    }
    if (module == 3) {
        const SpecKeys map[] = {
            SPECKEY_M, SPECKEY_K, SPECKEY_I, SPECKEY_8,
            SPECKEY_SYMB, SPECKEY_L, SPECKEY_O, SPECKEY_9,
            SPECKEY_SPACE, SPECKEY_ENTER, SPECKEY_P, SPECKEY_0
        };
        return map[pin];
    }
    return SPECKEY_NONE;
}

void MPR121Keyboard::loop() {
    bool timerElapsed = (millis() - lastPollTime >= 10);
    bool irqTriggered = (irqEnabled && digitalRead(irqPin) == LOW);

    if (irqTriggered || timerElapsed) {
        if (timerElapsed) {
            lastPollTime = millis();
        }
        checkAllModules();
    }
}

void MPR121Keyboard::checkAllModules() {
    for (int i = 0; i < 4; i++) {
        uint8_t addr = addresses[i];
        bool hasGPIO = (addr == 0x5B || addr == 0x5C);

        uint16_t currentTouch = readTouchStatus(addr);
        uint8_t currentGPIO = hasGPIO ? readGPIOStatus(addr) : 0xFF;

        for (int pin = 0; pin < 12; pin++) {
            bool isPressed = false;

            if (hasGPIO && pin >= 8) {
                uint8_t gpioBit = pin - 4; // ELE8..11 -> bity 4..7
                isPressed = ((currentGPIO & (1 << gpioBit)) == 0);
            } else {
                isPressed = ((currentTouch & (1 << pin)) != 0);
            }

            bool prevPressed = ((lastState[i] & (1 << pin)) != 0);

            if (isPressed != prevPressed) {
                SpecKeys key = getKeyFromPin(i, pin);
                if (key != SPECKEY_NONE && onKeyChange) {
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
