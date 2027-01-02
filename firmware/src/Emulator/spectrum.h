#ifndef SPECTRUM_H
#define SPECTRUM_H

//needed for z80 OUT IN operations on esp32 pins
#include <Arduino.h>
#include "HardwareSerial.h"

#include <stdint.h>
#include <stdlib.h>
#include <new>
#include <esp_heap_caps.h>
#include "z80/z80.h"
#include "keyboard_defs.h"
#include <string.h>
#include "../AYSound/AySound.h"

extern uint8_t speckey[8];

extern const uint16_t specpal565[16];

enum models_enum
{
  SPECMDL_UNKNOWN = 0,
  SPECMDL_16K = 1,
  SPECMDL_48K,
  // SPECMDL_INVES,
  SPECMDL_128K,
  // SPECMDL_PLUS2,
  // SPECMDL_PLUS3,
  // SPECMDL_48KIF1,
  // SPECMDL_48KTRANSTAPE
};

enum inttypes_enum
{
  NORMAL = 1,
  INVES
};

typedef struct
{
  int ts_lebo;   // left border t states
  int ts_grap;   // graphic zone t states
  int ts_ribo;   // right border t states
  int ts_hore;   // horizontal retrace t states
  int ts_line;   // to speed the calc, the sum of 4 abobe
  int line_poin; // lines in retraze post interrup
  int line_upbo; // lines of upper border
  int line_grap; // lines of graphic zone = 192
  int line_bobo; // lines of bottom border
  int line_retr; // lines of the retrace
  int TSTATES_PER_LINE;
  int TOP_BORDER_LINES;
  int SCANLINES;
  int BOTTOM_BORDER_LINES;
  int tstate_border_left;
  int tstate_graphic_zone;
  int tstate_border_right;
  models_enum hw_model;
  int int_type;
  int emulate_FF;
  uint8_t BorderColor;
  uint8_t portFF;
  uint8_t SoundBits;
} tipo_hwopt;

class MemoryPage {
public:
  bool isDirty = false;
  uint8_t *data = nullptr;
  MemoryPage() {
  }
  ~MemoryPage() {
    free(data);
  }
  bool allocate() {
    if (data) {
      return true;
    }
    data = (uint8_t *) ps_malloc(0x4000);
    if (!data) {
      return false;
    }
    memset(data, 0, 0x4000);
    return true;
  }
  void release() {
    free(data);
    data = nullptr;
    isDirty = false;
  }
};

class Memory {
  public:
    uint8_t hwBank = 0;
    models_enum model = SPECMDL_UNKNOWN;
    MemoryPage *rom[2] = {0};
    MemoryPage *banks[8] = {0};
    // track is a memory bank is dirty
    MemoryPage *currentScreen = nullptr;
    MemoryPage *mappedMemory[4] = {0};
    Memory() {
      // Allocate page metadata now; allocate page contents after the model is known.
      for (int i = 0; i < 2; i++) {
        rom[i] = new (std::nothrow) MemoryPage();
      }
      for (int i = 0; i < 8; i++) {
        banks[i] = new (std::nothrow) MemoryPage();
      }
    }
    ~Memory() {
      for (MemoryPage *page : rom) {
        delete page;
      }
      for (MemoryPage *page : banks) {
        delete page;
      }
    }
    bool initialize(models_enum model) {
      bool newlyAllocatedRom[2] = {false, false};
      bool newlyAllocatedBanks[8] = {false};
      auto allocatePage = [](MemoryPage *page, bool &newlyAllocated, const char *kind, int index) {
        if (!page) {
          Serial.printf("Failed to allocate Spectrum %s metadata %d\n", kind, index);
          return false;
        }
        newlyAllocated = page->data == nullptr;
        if (!page->allocate()) {
          Serial.printf(
              "Failed to allocate Spectrum %s %d (free PSRAM=%u, largest PSRAM block=%u)\n",
              kind,
              index,
              static_cast<unsigned>(ESP.getFreePsram()),
              static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM)));
          return false;
        }
        return true;
      };

      bool allocated = allocatePage(rom[0], newlyAllocatedRom[0], "ROM", 0);
      if (model == SPECMDL_128K) {
        if (allocated) {
          allocated = allocatePage(rom[1], newlyAllocatedRom[1], "ROM", 1);
        }
        for (int i = 0; allocated && i < 8; i++) {
          allocated = allocatePage(banks[i], newlyAllocatedBanks[i], "RAM bank", i);
        }
      } else {
        const int requiredBanks[] = {0, 2, 5};
        for (int bank : requiredBanks) {
          if (allocated) {
            allocated = allocatePage(banks[bank], newlyAllocatedBanks[bank], "RAM bank", bank);
          }
        }
      }
      if (!allocated) {
        printf("Failed to allocate Spectrum memory\n");
        for (int i = 0; i < 2; i++) {
          if (newlyAllocatedRom[i] && rom[i]) rom[i]->release();
        }
        for (int i = 0; i < 8; i++) {
          if (newlyAllocatedBanks[i] && banks[i]) banks[i]->release();
        }
        return false;
      }

      this->model = model;
      hwBank = 0;
      mappedMemory[0] = rom[0];
      mappedMemory[1] = banks[5];
      mappedMemory[2] = banks[2];
      mappedMemory[3] = banks[0];
      currentScreen = banks[5];
      return true;
    }
    // handle the 128k paging
    void page(uint8_t newHwBank, bool force = false) {
      if (model != SPECMDL_128K) {
        return;
      }
      // check to see if paging has been disabled
      if ((hwBank & 32) && !force) {
        return;
      }
      hwBank = newHwBank;
      // the lower 3 bits of the bank register determine which ram bank is paged in to the top 16K
      mappedMemory[3] = banks[hwBank & 0x07];
      // bit 3 controls the video page - but this is just for the ULA, the CPU always sees the same memory
      currentScreen = banks[hwBank & 0x08 ? 7 : 5];
      // bit 4 of the bank register determines which rom bank is paged in
      mappedMemory[0] = rom[hwBank & 0x10 ? 1 : 0];      
    }
    inline uint8_t peek(int address) {
      int memoryBank = address >> 14;
      int bankAddress = address & 0x3fff;
      return mappedMemory[memoryBank]->data[bankAddress];
    }
    inline void poke(int address, uint8_t value) {
      int memoryBank = address >> 14;
      int bankAddress = address & 0x3fff;
      if (memoryBank == 0) {
        // ignore writes to rom
      } else {
        mappedMemory[memoryBank]->data[bankAddress] = value;
        mappedMemory[memoryBank]->isDirty = true;
      }
    }
    void loadRom(const uint8_t *rom_data, int rom_len) {
      printf("Loading ROM %d\n", rom_len);
      int romCount = rom_len / 0x4000;
      for (int i = 0; i < romCount; i++) {
        if (!rom[i] || !rom[i]->data) {
          printf("ROM memory is unavailable\n");
          return;
        }
        printf("Copying ROM %d\n", i);
        memcpy(rom[i]->data, rom_data + (i * 0x4000), 0x4000);
      }
    }
};

class AudioOutput;

class ZXSpectrum
{
public:
  Z80Regs *z80Regs;
  Memory mem;
  tipo_hwopt hwopt = {};
  uint8_t kempston_port = 0x0;
  uint8_t ulaport_FF = 0xFF;
  bool micLevel = false;
  uint8_t borderColors[312] = {0};
  // indicates that the ROM loading routine is active
  bool romLoadingRoutineHit = false;

  ZXSpectrum();
  ~ZXSpectrum();
  void reset();
  int runForFrame(AudioOutput *audioOutput, FILE *audioFile);
  inline int runForCycles(int cycles)
  {
    return Z80Run(z80Regs, cycles);
  }

  void interrupt();
  void updateKey(SpecKeys key, uint8_t state);

  inline uint8_t z80_peek(uint16_t address)
  {
    return mem.peek(address);
  }

  inline void z80_poke(uint16_t address, uint8_t value)
  {
    mem.poke(address, value);
  }

inline uint8_t z80_in(uint16_t port)
{
  // Read from the ULA - basically keyboard
  if ((port & 0x01) == 0)
  {
    uint8_t data = 0xFF;
    if (!(port & 0x0100))
      data &= speckey[0]; // keys shift,z-v
    if (!(port & 0x0200))
      data &= speckey[1]; // keys a-g
    if (!(port & 0x0400))
      data &= speckey[2]; // keys q-t
    if (!(port & 0x0800))
      data &= speckey[3]; // keys 1-5
    if (!(port & 0x1000))
      data &= speckey[4]; // keys 6-0
    if (!(port & 0x2000))
      data &= speckey[5]; // keys y-p
    if (!(port & 0x4000))
      data &= speckey[6]; // keys h-l,enter
    if (!(port & 0x8000))
      data &= speckey[7]; // keys b-m,symb,space

    // set bit 6 if the MIC is active
    if (micLevel)
    {
      data |= 0x40;
    }
    else
    {
      data &= 0xBF;
    }
    return data;
  }
  // kempston joystick
  if ((port & 0x01F) == 0x1F)
  {
    return kempston_port;
  }
  if (hwopt.hw_model == SPECMDL_128K) {
    if ((port & 0xC002) == 0xC000) {
      return AySound::getRegisterData();
    }
  }
  // emulacion port FF
  if ((port & 0xFF) == 0xFF)
  {
    if (!hwopt.emulate_FF)
      return 0xFF;
    else
    {
      return hwopt.portFF;
    }
  }

   // --- PORT 0x20 (32): Odczyt baud rate UART2 ---
  #ifdef UART2_RX
  if ((port & 0xFF) == 0x20) {
    extern uint8_t currentBaudIndex;
    return currentBaudIndex;
  }
  
  // --- PORT 0x21 (33): Odczyt bajtu z UART2 RX ---
  if ((port & 0xFF) == 0x21) {
    if (Serial2.available()) {
      return Serial2.read();
    }
    return 0xFF; // Brak danych
  }
  #endif
  
  // --- PORT 0x22 (34): Odczyt 8-bitowego GPIO ---
  #ifdef GPIO1_BIT0
  if ((port & 0xFF) == 0x22) {
    pinMode(GPIO1_BIT0, INPUT);
    pinMode(GPIO1_BIT1, INPUT);
    pinMode(GPIO1_BIT2, INPUT);
    pinMode(GPIO1_BIT3, INPUT);
    pinMode(GPIO1_BIT4, INPUT);
    pinMode(GPIO1_BIT5, INPUT);
    pinMode(GPIO1_BIT6, INPUT);
    pinMode(GPIO1_BIT7, INPUT);
    uint8_t data = 0;
    if (digitalRead(GPIO1_BIT0)) data |= 0x01;
    if (digitalRead(GPIO1_BIT1)) data |= 0x02;
    if (digitalRead(GPIO1_BIT2)) data |= 0x04;
    if (digitalRead(GPIO1_BIT3)) data |= 0x08;
    if (digitalRead(GPIO1_BIT4)) data |= 0x10;
    if (digitalRead(GPIO1_BIT5)) data |= 0x20;
    if (digitalRead(GPIO1_BIT6)) data |= 0x40;
    if (digitalRead(GPIO1_BIT7)) data |= 0x80;
    return data;
  }
  #elif defined(GPIO_OUT_BIT0)
  if ((port & 0xFF) == 0x22) {
    pinMode(GPIO_OUT_BIT0, INPUT);
    pinMode(GPIO_OUT_BIT1, INPUT);
    uint8_t data = 0;
    if (digitalRead(GPIO_OUT_BIT0)) data |= 0x01;
    if (digitalRead(GPIO_OUT_BIT1)) data |= 0x02;
    #ifdef GPIO_OUT_BIT7
    pinMode(GPIO_OUT_BIT2, INPUT);
    pinMode(GPIO_OUT_BIT3, INPUT);
    pinMode(GPIO_OUT_BIT4, INPUT);
    pinMode(GPIO_OUT_BIT5, INPUT);
    pinMode(GPIO_OUT_BIT6, INPUT);
    pinMode(GPIO_OUT_BIT7, INPUT);
    if (digitalRead(GPIO_OUT_BIT2)) data |= 0x04;
    if (digitalRead(GPIO_OUT_BIT3)) data |= 0x08;
    if (digitalRead(GPIO_OUT_BIT4)) data |= 0x10;
    if (digitalRead(GPIO_OUT_BIT5)) data |= 0x20;
    if (digitalRead(GPIO_OUT_BIT6)) data |= 0x40;
    if (digitalRead(GPIO_OUT_BIT7)) data |= 0x80;
    #endif
    return data;
  }
  #endif

  // --- PORT 0x23 (35): Odczyt 2-bitowego GPIO ---
  #ifdef GPIO2_BIT0
  if ((port & 0xFF) == 0x23) {
    pinMode(GPIO2_BIT0, INPUT);
    pinMode(GPIO2_BIT1, INPUT);
    uint8_t data = 0;
    if (digitalRead(GPIO2_BIT0)) data |= 0x01;
    if (digitalRead(GPIO2_BIT1)) data |= 0x02;
    return data;
  }
  #elif defined(GPIO_IN_BIT0)
  if ((port & 0xFF) == 0x23) {
    pinMode(GPIO_IN_BIT0, INPUT);
    pinMode(GPIO_IN_BIT1, INPUT);
    uint8_t data = 0;
    if (digitalRead(GPIO_IN_BIT0)) data |= 0x01;
    if (digitalRead(GPIO_IN_BIT1)) data |= 0x02;
    return data;
  }
  #endif

  return 0xFF;
}

inline void z80_out(uint16_t port, uint8_t data)
{
  if (!(port & 0x01))
  {
    hwopt.BorderColor = (data & 0x07);
    hwopt.SoundBits = (data & 0b00010000);
  }
  else
  {
    // check for AY chip
    if ((port & 0x8002) == 0x8000)
    {
      if (hwopt.hw_model == SPECMDL_128K) {
        if ((port & 0x4000) != 0) {
            AySound::selectRegister(data);
        } else {
            AySound::setRegisterData(data);
        }
      }
    }
    if ((port & 0x8002) == 0)
    {
      // paging
      mem.page(data);
    }
  }

  // --- PORT 0x20 (32): Ustawienie baud rate UART2 ---
  #ifdef UART2_RX
  if ((port & 0xFF) == 0x20) {
    extern void setUART2Baud(uint8_t index);
    setUART2Baud(data & 0x07); // Tylko 3 bity (0-6)
  }
  
  // --- PORT 0x21 (33): Wysłanie bajtu do UART2 TX ---
  if ((port & 0xFF) == 0x21) {
    Serial2.write(data);
  }
  #endif
  
  // --- PORT 0x22 (34): Zapis 8-bitowego GPIO ---
  #ifdef GPIO1_BIT0
  if ((port & 0xFF) == 0x22) {
    pinMode(GPIO1_BIT0, OUTPUT);
    pinMode(GPIO1_BIT1, OUTPUT);
    pinMode(GPIO1_BIT2, OUTPUT);
    pinMode(GPIO1_BIT3, OUTPUT);
    pinMode(GPIO1_BIT4, OUTPUT);
    pinMode(GPIO1_BIT5, OUTPUT);
    pinMode(GPIO1_BIT6, OUTPUT);
    pinMode(GPIO1_BIT7, OUTPUT);
    digitalWrite(GPIO1_BIT0, (data & 0x01) ? HIGH : LOW);
    digitalWrite(GPIO1_BIT1, (data & 0x02) ? HIGH : LOW);
    digitalWrite(GPIO1_BIT2, (data & 0x04) ? HIGH : LOW);
    digitalWrite(GPIO1_BIT3, (data & 0x08) ? HIGH : LOW);
    digitalWrite(GPIO1_BIT4, (data & 0x10) ? HIGH : LOW);
    digitalWrite(GPIO1_BIT5, (data & 0x20) ? HIGH : LOW);
    digitalWrite(GPIO1_BIT6, (data & 0x40) ? HIGH : LOW);
    digitalWrite(GPIO1_BIT7, (data & 0x80) ? HIGH : LOW);
  }
  #elif defined(GPIO_OUT_BIT0)
  if ((port & 0xFF) == 0x22) {
    pinMode(GPIO_OUT_BIT0, OUTPUT);
    pinMode(GPIO_OUT_BIT1, OUTPUT);
    digitalWrite(GPIO_OUT_BIT0, (data & 0x01) ? HIGH : LOW);
    digitalWrite(GPIO_OUT_BIT1, (data & 0x02) ? HIGH : LOW);
    #ifdef GPIO_OUT_BIT7
    pinMode(GPIO_OUT_BIT2, OUTPUT);
    pinMode(GPIO_OUT_BIT3, OUTPUT);
    pinMode(GPIO_OUT_BIT4, OUTPUT);
    pinMode(GPIO_OUT_BIT5, OUTPUT);
    pinMode(GPIO_OUT_BIT6, OUTPUT);
    pinMode(GPIO_OUT_BIT7, OUTPUT);
    digitalWrite(GPIO_OUT_BIT2, (data & 0x04) ? HIGH : LOW);
    digitalWrite(GPIO_OUT_BIT3, (data & 0x08) ? HIGH : LOW);
    digitalWrite(GPIO_OUT_BIT4, (data & 0x10) ? HIGH : LOW);
    digitalWrite(GPIO_OUT_BIT5, (data & 0x20) ? HIGH : LOW);
    digitalWrite(GPIO_OUT_BIT6, (data & 0x40) ? HIGH : LOW);
    digitalWrite(GPIO_OUT_BIT7, (data & 0x80) ? HIGH : LOW);
    #endif
  }
  #endif

  // --- PORT 0x23 (35): Zapis 2-bitowego GPIO ---
  #ifdef GPIO2_BIT0
  if ((port & 0xFF) == 0x23) {
    pinMode(GPIO2_BIT0, OUTPUT);
    pinMode(GPIO2_BIT1, OUTPUT);
    digitalWrite(GPIO2_BIT0, (data & 0x01) ? HIGH : LOW);
    digitalWrite(GPIO2_BIT1, (data & 0x02) ? HIGH : LOW);
  }
  #elif defined(GPIO_IN_BIT0)
  if ((port & 0xFF) == 0x23) {
    pinMode(GPIO_IN_BIT0, OUTPUT);
    pinMode(GPIO_IN_BIT1, OUTPUT);
    digitalWrite(GPIO_IN_BIT0, (data & 0x01) ? HIGH : LOW);
    digitalWrite(GPIO_IN_BIT1, (data & 0x02) ? HIGH : LOW);
  }
  #endif
}

  inline void toggleMicLevel() {
    if (micLevel) {
      micLevel = false;
    } else {
      micLevel = true;
    }
  }

  inline void setMicValue(bool value) {
    micLevel = value;
  }

  inline void setMicLow() {
    micLevel = false;
  }

  inline void setMicHigh() {
    micLevel = true;
  }

  bool init_spectrum(int model);
  void reset_spectrum(Z80Regs *);

  bool init_48k();
  bool init_16k();
  bool init_128k(void);
  void reset_128k(void);
};

#endif // #ifdef SPECTRUM_H
