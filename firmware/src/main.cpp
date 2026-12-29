/*=====================================================================
 * Open Vega+ Emulator. Handheld ESP32 based hardware with
 * ZX Spectrum emulation
 *
 * (C) 2019 Alvaro Alea Fernandez
 *
 * This program is free software; redistributable under the terms of
 * the GNU General Public License Version 2
 *
 * Based on the Aspectrum emulator Copyright (c) 2000 Santiago Romero Iglesias
 * Use Adafruit's IL9341 and GFX libraries.
 * Compile as ESP32 Wrover Module
 *======================================================================
 */
#include "Serial.h"
#include <esp_err.h>
#include <map>
#include <vector>
#include <sstream>
#include "SPI.h"
#include "AudioOutput/I2SOutput.h"
#include "AudioOutput/PDMOutput.h"
#include "AudioOutput/DACOutput.h"
#include "AudioOutput/BuzzerOutput.h"
#include "Emulator/snaps.h"
#include "Emulator/spectrum.h"
#include "Files/Files.h"
#include "Files/Settings.h"
#include "Screens/NavigationStack.h"
#include "Screens/MainMenuScreen.h"
#include "Input/SerialKeyboard.h"
#include "Input/Nunchuck.h"
#include "Input/AdafruitSeeSaw.h"
#include "Input/TDeckKeyboard.h"
#include "TFT/TFTDisplay.h"
#include "TFT/ST7789.h"
#include "TFT/ILI9341.h"
#include "TFT/HDMIDisplay.h"
#ifdef TOUCH_KEYBOARD
#include "Input/TouchKeyboard.h"
#endif
#ifdef TOUCH_KEYBOARD_V2
#include "Input/TouchKeyboardV2.h"
#endif
#include "SerialInterface/PacketHandler.h"
#include "SerialInterface/SerialTransport.h"
#include "SerialInterface/Messages/GetVersion.h"
#include "SerialInterface/Messages/ListFolder.h"
#include "SerialInterface/Messages/WriteFile.h"
#include "SerialInterface/Messages/ReadFile.h"
#include "SerialInterface/Messages/DeleteFile.h"
#include "SerialInterface/Messages/MakeDirectory.h"
#include "SerialInterface/Messages/RenameFile.h"
#include "Input/MPR121Keyboard.h"
// --- Zmienne do sterowania podświetleniem ---
#ifdef BRIGHTNESS_POT
#include "driver/ledc.h"

// Kanał LEDC dla podświetlenia TFT - MUSI być inny niż kanał buzera (kanał 0),
// inaczej BuzzerOutput::start() przełącza ten sam kanał na pin buzera i ekran gaśnie.
#define TFT_BL_LEDC_CHANNEL 1

// Minimalna jasność po przeliczeniu z ADC potencjometru.
// Chroni przed wygaszeniem podświetlenia, gdy wskaznik potencjometru jest
// blisko masy lub pin ADC wisie w powietrzu i odczytuje ~0.
#define MIN_BRIGHTNESS 40
// Maksymalna dopuszczalna zmiana jasnosci na jedno okno pomiaru (plynne rampa).
// Zabezpiecza przed skokiem 200 -> 0 przy zaklóceniu/szarpnieciu potencjometru.
#define MAX_BRIGHTNESS_STEP 8

int currentBrightness = 200; // Domyślnie 3/4 jasność
unsigned long lastBrightnessUpdate = 0;
#endif

// --- UART2 i GPIO dla portów Z80 ---
#ifdef UART2_RX
#include "HardwareSerial.h"

// Tabela baud rate dla portu 0x20
const long baudRates[] = {19200, 9600, 4800, 2400, 1200, 600, 300};
uint8_t currentBaudIndex = 0; // Domyślnie 19200 (index 0)

void initUART2() {
  Serial2.begin(baudRates[currentBaudIndex], SERIAL_8N1, UART2_RX, UART2_TX);
  Serial.printf("UART2 initialized at %ld baud\n", baudRates[currentBaudIndex]);
}

void setUART2Baud(uint8_t index) {
  if (index < 7) {
    currentBaudIndex = index;
    Serial2.updateBaudRate(baudRates[currentBaudIndex]);
    Serial.printf("UART2 baud rate changed to %ld\n", baudRates[currentBaudIndex]);
  }
}
#endif

#ifdef GPIO_OUT_BIT0
void initGPIO4Bit() {
  pinMode(GPIO_OUT_BIT0, OUTPUT);
  pinMode(GPIO_OUT_BIT1, OUTPUT);
  pinMode(GPIO_IN_BIT0, INPUT);
  pinMode(GPIO_IN_BIT1, INPUT);
  digitalWrite(GPIO_OUT_BIT0, LOW);
  digitalWrite(GPIO_OUT_BIT1, LOW);
  Serial.println("GPIO 4-bit port initialized (D25,D26 OUT, D35,D36 IN)");
}
#endif

MPR121Keyboard* mpr121Keyboard = nullptr;

// --- Obsługa trybów joysticka ---
enum class JoystickMode {
    KEMPSTON,
    SINCLAIR_1,
    SINCLAIR_2,
    CURSOR,
    KEYBOARD_QAOP
};

JoystickMode currentJoyMode = JoystickMode::KEMPSTON;
bool menuKeyPressed = false; // Do wykrywania skrótu klawiszowego

// Funkcja tłumacząca kody JOYK_* na odpowiednie klawisze Spectrum w zależności od trybu
SpecKeys translateJoystickKey(SpecKeys key) {
    // Jeśli to nie jest klawisz joysticka, zwróć go bez zmian
    if (key < JOYK_UP || key > JOYK_FIRE) {
        return key;
    }

    switch (currentJoyMode) {
        case JoystickMode::KEMPSTON:
            return key; // Emulator obsługuje JOYK_* natywnie przez port 0x1F

        case JoystickMode::SINCLAIR_1: // Klawisze 6, 7, 8, 9, 0
            if (key == JOYK_UP) return SPECKEY_7;
            if (key == JOYK_DOWN) return SPECKEY_8;
            if (key == JOYK_LEFT) return SPECKEY_6;
            if (key == JOYK_RIGHT) return SPECKEY_9;
            if (key == JOYK_FIRE) return SPECKEY_0;
            break;

        case JoystickMode::SINCLAIR_2: // Klawisze 1, 2, 3, 4, 5
            if (key == JOYK_UP) return SPECKEY_2;
            if (key == JOYK_DOWN) return SPECKEY_3;
            if (key == JOYK_LEFT) return SPECKEY_1;
            if (key == JOYK_RIGHT) return SPECKEY_4;
            if (key == JOYK_FIRE) return SPECKEY_5;
            break;

        case JoystickMode::CURSOR: // Klawisze 5, 6, 7, 8, 0
            if (key == JOYK_UP) return SPECKEY_7;
            if (key == JOYK_DOWN) return SPECKEY_8;
            if (key == JOYK_LEFT) return SPECKEY_5;
            if (key == JOYK_RIGHT) return SPECKEY_6;
            if (key == JOYK_FIRE) return SPECKEY_0;
            break;

        case JoystickMode::KEYBOARD_QAOP: // Popularny układ Q, A, O, P, Spacja
            if (key == JOYK_UP) return SPECKEY_Q;
            if (key == JOYK_DOWN) return SPECKEY_A;
            if (key == JOYK_LEFT) return SPECKEY_P;
            if (key == JOYK_RIGHT) return SPECKEY_O;
            if (key == JOYK_FIRE) return SPECKEY_SPACE;
            break;
    }
    return key;
}

// Funkcja przełączająca tryb (do wywołania z menu lub skrótu)
void cycleJoystickMode() {
    int current = static_cast<int>(currentJoyMode);
    current = (current + 1) % 5; // Cykliczne przejście przez 5 trybów
    currentJoyMode = static_cast<JoystickMode>(current);
    
    const char* names[] = {"KEMPSTON", "SINCLAIR 1", "SINCLAIR 2", "CURSOR", "KEYBOARD (Q,A,O,P)"};
    Serial.printf(">>> Joystick mode changed to: %s <<<\n", names[current]);
    
    // TODO: Tutaj w przyszłości można dodać wyświetlenie napisu na ekranie TFT (OSD)
}


// --- Obsługa przycisków funkcyjnych FX1 i FX2 ---
void handleFunctionKey(SpecKeys key, bool down) {
    if (!down) return; // Reagujemy tylko na naciśnięcie, nie zwolnienie
    
    switch (key) {
        case SPECKEY_FX1:
            Serial.println(">>> FX1 pressed <<<");
            // TODO: Tutaj dodaj logikę dla FX1
            // np. zapis snapshotu, zmiana modelu Spectrum, itp.
            break;
            
        case SPECKEY_FX2:
            Serial.println(">>> FX2 pressed <<<");
            // TODO: Tutaj dodaj logikę dla FX2
            // np. reset gry, szybki load, itp.
            break;
            
        default:
            break;
    }
}


void SerialInterfaceTask(void *arg) {
  PacketHandler *packetHandler = (PacketHandler *) arg;
  while(true) {
    packetHandler->loop();
    vTaskDelay(1);
  }
}

void setup(void)
{
  #ifdef BOARD_POWERON
  pinMode(BOARD_POWERON, OUTPUT);
  digitalWrite(BOARD_POWERON, HIGH);
  #endif
  Serial.begin(115200);

   // Inicjalizacja UART2 i GPIO
  #ifdef UART2_RX
  initUART2();
  #endif
  
  #ifdef GPIO_OUT_BIT0
  initGPIO4Bit();
  #endif
  
  Serial.printf("Free heap: %d\n", ESP.getFreeHeap());
  Serial.printf("Free PSRAM: %d\n", ESP.getFreePsram());
  #ifdef POWER_PIN
  pinMode(POWER_PIN, OUTPUT);
  digitalWrite(POWER_PIN, POWER_PIN_ON);
  vTaskDelay(100);
  #endif
  Serial.println("Starting up");
  #ifdef TFT_MOSI
  Serial.println("Starting up SPI");
  
  // Inicjalizacja VSPI (SPI3_HOST) dla TFT
  spi_bus_config_t vspi_buscfg = {
      .mosi_io_num = TFT_MOSI,
      .miso_io_num = TFT_MISO,
      .sclk_io_num = TFT_SCLK,
      .quadwp_io_num = -1,
      .quadhd_io_num = -1,
      .data4_io_num = -1,
      .data5_io_num = -1,
      .data6_io_num = -1,
      .data7_io_num = -1,
      .max_transfer_sz = 65535,
      .flags = SPICOMMON_BUSFLAG_MASTER,
      .intr_flags = 0,
  };
  ESP_ERROR_CHECK(spi_bus_initialize(TFT_SPI_HOST, &vspi_buscfg, SPI_DMA_CH_AUTO));
  
  // Inicjalizacja HSPI (SPI2_HOST) dla SD Card
  // Tylko gdy SD karta ma wydzielone piny SPI i osobny kontroler (HSPI/SPI3).
  // Na ESP32-S3 istnieją tylko SPI2_HOST i SPI3_HOST = USB Serial/JTAG,
  // więc tam SD musi dzielić magistralę VSPI z TFT (bez tej inicjalizacji).
  #if defined(SD_CARD_MOSI) && defined(SD_CARD_SPI_HOST) && (SD_CARD_SPI_HOST == HSPI_HOST)
  spi_bus_config_t hspi_buscfg = {
      .mosi_io_num = SD_CARD_MOSI,
      .miso_io_num = SD_CARD_MISO,
      .sclk_io_num = SD_CARD_CLK,
      .quadwp_io_num = -1,
      .quadhd_io_num = -1,
      .data4_io_num = -1,
      .data5_io_num = -1,
      .data6_io_num = -1,
      .data7_io_num = -1,
      .max_transfer_sz = 65535,
      .flags = SPICOMMON_BUSFLAG_MASTER,
      .intr_flags = 0,
  };
  ESP_ERROR_CHECK(spi_bus_initialize(SD_CARD_SPI_HOST, &hspi_buscfg, SPI_DMA_CH_AUTO));
  #endif
  
  Serial.println("SPI initialized");
#endif
  // Files
  SDCard *sdFileSystem = nullptr;
  #ifdef USE_SDCARD
    #ifdef USE_SDIO
      sdFileSystem = new SDCard(SDCard::DEFAULT_MOUNT_POINT, SD_CARD_CLK, SD_CARD_CMD, SD_CARD_D0, SD_CARD_D1, SD_CARD_D2, SD_CARD_D3);
      // TODO setupUSB(fileSystem);
    #else
      #ifdef SD_CARD_MISO
        sdFileSystem = new SDCard(SDCard::DEFAULT_MOUNT_POINT, SD_CARD_MISO, SD_CARD_MOSI, SD_CARD_CLK, SD_CARD_CS);
      #else
        // SD Card shares the SPI bus with the TFT
        sdFileSystem = new SDCard(SDCard::DEFAULT_MOUNT_POINT, SD_CARD_CS);
      #endif
    #endif
  #endif
  FilesImplementation<SDCard> *sdFiles = new FilesImplementation<SDCard>(sdFileSystem);
  FlashLittleFS *spiffsFileSystem = new FlashLittleFS(FlashLittleFS::DEFAULT_MOUNT_POINT);
  FilesImplementation<FlashLittleFS> *spiffsFiles = new FilesImplementation<FlashLittleFS>(spiffsFileSystem);

  IFiles *files = new UnifiedStorage(spiffsFiles, sdFiles);
  
  ISettings *settings = new Settings(spiffsFiles);

  #ifdef TFT_ST7789
  Display *tft = new ST7789(TFT_CS, TFT_DC, TFT_RST, TFT_BL, TFT_WIDTH, TFT_HEIGHT);
  #endif
  #ifdef TFT_ILI9341
  Display *tft = new ILI9341(TFT_CS, TFT_DC, TFT_RST, TFT_BL, TFT_WIDTH, TFT_HEIGHT);
  #endif
  HDMIDisplay *hdmiDisplay = nullptr; // new HDMIDisplay(GPIO_NUM_7);
  
  #ifdef TFT_ST7789
  // Stabilizacja podświetlenia po inicjalizacji kontrolera ST7789 (PRZED LEDC!):
  // ponowne SLPOUT + DISPON oraz wyłączenie autonomicznego ściemniania CABC
  // (0x51=0x00, 0x53=0x24 PWM always-on, 0x55=0xFF). Bez tego niektóre klony
  // ST7789 gaszą podświetlenie ~1s po starcie niezależnie od pinu BL.
  {
    // Zmienna tft jest zadeklarowana jako Display*, a writeCommand()
    // istnieje w bazowej klasie TFTDisplay - potrzebny rzut w dół.
    TFTDisplay *panel = static_cast<TFTDisplay *>(tft);
    //const uint8_t zero = 0x00, alwaysOn = 0x24, full = 0xFF;
    panel->writeCommand(0x11);                 // SLPOUT
    delay(120);
    panel->writeCommand(0x29);                 // DISPON
    delay(120);

    const uint8_t max_brightness = 0xFF;
    const uint8_t cabc_and_dd_off = 0x00; // 0x00 wyłącza zarówno CABC, jak i Display Dimming (DD)

    panel->writeCommand(0x51, &max_brightness, 1);     // Wewnętrzna jasność kontrolera na maksimum
    panel->writeCommand(0x53, &cabc_and_dd_off, 1);    // Wyłącz CABC i Display Dimming (naprawia "zjadanie" krawędzi tekstu)
    panel->writeCommand(0x55, &max_brightness, 1);     // Minimalna jasność CABC na max (dodatkowe zabezpieczenie)
 
    //panel->writeCommand(0x51, &zero, 1);       // CTL1: CABC off
    //panel->writeCommand(0x53, &alwaysOn, 1);   // CTL2: backlight PWM always on
    //panel->writeCommand(0x55, &full, 1);       // LVL:  maksymalna jasność
    Serial.println("Backlight stabilized (SLPOUT/DISPON/CABC-off)");
    // Obrót ekranu o 180 stopni (0=0°, 1=90°, 2=180°, 3=270°)
    const uint8_t madctl_180 = 0xA0; // TFT_MAD_MY | TFT_MAD_MV | TFT_MAD_RGB
    panel->writeCommand(0x36, &madctl_180, 1); // 0x36 to adres rejestru TFT_MADCTL
    Serial.println("Screen rotated 180 degrees (MADCTL = 0xA0)");
  }
  #endif
   

  #ifdef BRIGHTNESS_POT
  // Inicjalizacja ADC dla potencjometru
  analogReadResolution(12);           // 12-bit ADC (0-4095)
  analogSetAttenuation(ADC_11db);     // Pełny zakres 0-3.3V
  analogSetPinAttenuation(BRIGHTNESS_POT, ADC_11db);
  
  // Inicjalizacja PWM dla podświetlenia TFT
  // Uwaga: kanał 0 jest zajęty przez BuzzerOutput (PWM audio) - używamy kanału 1,
  // inaczej start audio odłącza pin podświetlenia od PWM i ekran gaśnie.
  ledcSetup(TFT_BL_LEDC_CHANNEL, 5000, 8);   // 5kHz, 8-bit (0-255)
  ledcAttachPin(TFT_BL, TFT_BL_LEDC_CHANNEL);
  ledcWrite(TFT_BL_LEDC_CHANNEL, currentBrightness); // Start z ok. 3/4 jasności
  
  Serial.println("Brightness control initialized (pot on D39, PWM on D32)");
#endif
  
  
  
  
  // navigation stack
  NavigationStack *navigationStack = new NavigationStack(tft, hdmiDisplay);
  // Audio output
  AudioOutput *audioOutput = nullptr;
#ifdef USE_DAC_AUDIO
  audioOutput = new DACOutput(I2S_NUM_0, settings);
#endif
#ifdef BUZZER_GPIO_NUM
  audioOutput = new BuzzerOutput(BUZZER_GPIO_NUM, settings);
#endif
#ifdef PDM_GPIO_NUM
  // i2s speaker pins
  i2s_pin_config_t i2s_speaker_pins = {
      .bck_io_num = I2S_PIN_NO_CHANGE,
      .ws_io_num = GPIO_NUM_0,
      .data_out_num = BUZZER_GPIO_NUM,
      .data_in_num = I2S_PIN_NO_CHANGE};
  audioOutput = new PDMOutput(I2S_NUM_0, i2s_speaker_pins, settings);
#endif
#ifdef I2S_SPEAKER_SERIAL_CLOCK
#ifdef SPK_MODE
  pinMode(SPK_MODE, OUTPUT);
  digitalWrite(SPK_MODE, HIGH);
#endif
  // i2s speaker pins
  i2s_pin_config_t i2s_speaker_pins = {
      .bck_io_num = I2S_SPEAKER_SERIAL_CLOCK,
      .ws_io_num = I2S_SPEAKER_LEFT_RIGHT_CLOCK,
      .data_out_num = I2S_SPEAKER_SERIAL_DATA,
      .data_in_num = I2S_PIN_NO_CHANGE};
  audioOutput = new I2SOutput(I2S_NUM_1, i2s_speaker_pins, settings);
#endif
#ifdef TOUCH_KEYBOARD
  TouchKeyboard *touchKeyboard = new TouchKeyboard(
      [&](SpecKeys key, bool down)
      {
        {
          navigationStack->updateKey(key, down);
        }
      });
  touchKeyboard->calibrate();
  touchKeyboard->start();
#endif
#ifdef TOUCH_KEYBOARD_V2
  TouchKeyboardV2 *touchKeyboard = new TouchKeyboardV2(
      [&](SpecKeys key, bool down) 
      { navigationStack->updateKey(key, down); },
      [&](SpecKeys key)
      { navigationStack->pressKey(key); });
  touchKeyboard->start();
#endif
#ifdef LILYGO_T_KEYBOARD
  TDeckKeyboard *tDeckKeyboard = new TDeckKeyboard([&](SpecKeys key, bool down)
                                                { navigationStack->updateKey(key, down); },
                                                [&](SpecKeys key)
                                                { navigationStack->pressKey(key); });
  tDeckKeyboard->start();
#endif
  if (audioOutput) {
    audioOutput->start(15625);
  }

  // Inicjalizacja klawiatury 4x MPR121 z translacją joysticka
  mpr121Keyboard = new MPR121Keyboard(
      [&navigationStack](SpecKeys key, bool down) {
          
          // Śledzenie stanu przycisku MENU (BOOT_EM) dla skrótu klawiszowego
          if (key == SPECKEY_MENU) {
              menuKeyPressed = down;
          }
          
          // Skrót: MENU + FIRE = zmiana trybu joysticka
          if (menuKeyPressed && key == JOYK_FIRE && down) {
              cycleJoystickMode();
              return; // Nie wysyłaj FIRE do emulatora, gdy używamy go jako skrótu
          }
           // Obsługa przycisków funkcyjnych
        if (key == SPECKEY_FX1 || key == SPECKEY_FX2) {
            handleFunctionKey(key, down);
            return; // Nie przekazuj do emulatora
        }
          // Translacja klawiszy joysticka zgodnie z wybranym trybem
          SpecKeys finalKey = translateJoystickKey(key);
          
          // Przekazanie przetłumaczonego klawisza do emulatora
          navigationStack->updateKey(finalKey, down);
          if (down) {
              navigationStack->pressKey(finalKey);
          }
      });
      
  mpr121Keyboard->begin();
  mpr121Keyboard->attachIRQ(34);  // Zgodnie z setup.txt: D34 jako wspólne IRQ


  // create the directory structure
  if (!files->createDirectory("/snapshots"))
  {
    Serial.println("Failed to create /snapshots directory");
  }
  MainMenuScreen menuPicker(*tft, hdmiDisplay, audioOutput, files);
  navigationStack->push(&menuPicker);
  // start off the keyboard and feed keys into the active scene
  // SerialKeyboard *keyboard = new SerialKeyboard([&](SpecKeys key, bool down)
  //                                               { navigationStack->updateKey(key, down); if (down) { navigationStack->pressKey(key); } });

// start up the nunchuk controller and feed events into the active screen
#ifdef NUNCHUK_CLOCK
   Nunchuck *nunchuck = new Nunchuck([&](SpecKeys key, bool down)
                                    { navigationStack->updateKey(key, down); },
                                    [&](SpecKeys key)
                                    { navigationStack->pressKey(key); },
                                    NUNCHUK_CLOCK, NUNCHUK_DATA);
#endif
#ifdef SEESAW_CLOCK
  // TODO - this seems to hang the system
  // AdafruitSeeSaw *seeSaw = new AdafruitSeeSaw([&](SpecKeys key, bool down)
  //                                   { navigationStack->updateKey(key, down); },
  //                                   [&](SpecKeys key)
  //                                   { navigationStack->pressKey(key); });
  // seeSaw->begin(SEESAW_DATA, SEESAW_CLOCK);
#endif
  SerialTransport *serialTransport = new SerialTransport();
  PacketHandler *packetHandler = new PacketHandler(*serialTransport);
  packetHandler->registerMessageHandler(new GetVersionMessageReciever(spiffsFiles, sdFiles, packetHandler), MessageId::GetVersionRequest);
  packetHandler->registerMessageHandler(new ListFolderMessageReceiver(spiffsFiles, sdFiles, packetHandler), MessageId::ListFolderRequest);
  packetHandler->registerMessageHandler(new WriteFileStartMessageReceiver(spiffsFiles, sdFiles, packetHandler), MessageId::WriteFileStartRequest);
  packetHandler->registerMessageHandler(new WriteFileDataMessageReceiver(spiffsFiles, sdFiles, packetHandler), MessageId::WriteFileDataRequest);
  packetHandler->registerMessageHandler(new WriteFileEndMessageReceiver(spiffsFiles, sdFiles, packetHandler), MessageId::WriteFileEndRequest);
  packetHandler->registerMessageHandler(new ReadFileMessageReceiver(spiffsFiles, sdFiles, packetHandler), MessageId::ReadFileRequest);
  packetHandler->registerMessageHandler(new DeleteFileMessageReceiver(spiffsFiles, sdFiles, packetHandler), MessageId::DeleteFileRequest);
  packetHandler->registerMessageHandler(new MakeDirectoryMessageReceiver(spiffsFiles, sdFiles, packetHandler), MessageId::MakeDirectoryRequest);
  packetHandler->registerMessageHandler(new RenameFileMessageReceiver(spiffsFiles, sdFiles, packetHandler), MessageId::RenameFileRequest);

  xTaskCreatePinnedToCore(
    SerialInterfaceTask,
    "SerialInterface",
    16384,
    packetHandler,
    1,
    nullptr,
    1
  );

  Serial.println("Running on core: " + String(xPortGetCoreID()));
  // use the boot pin to open the emulator menu
  pinMode(0, INPUT_PULLUP);
  // just keep running
  bool bootButtonWasPressed = false;
  while (true)
  {
    // --- bywała logika z loop() -- wykonywana teraz tutaj, loop() nie istnieje ---
    if (mpr121Keyboard) {
      mpr121Keyboard->loop();
    }

#ifdef BRIGHTNESS_POT
    // Regulacja podświetlenia co 100ms (nie obciąża CPU)
    if (millis() - lastBrightnessUpdate > 100) {
      lastBrightnessUpdate = millis();

      // Odczyt ADC (0-4095) - srednia z kilku probek, eliminuje szumy/skok
      int potValue = 0;
      for (int i = 0; i < 4; i++) {
        potValue += analogRead(BRIGHTNESS_POT);
      }
      potValue /= 4;

//tu testowo bypass potencjometru
potValue = 4000; 



      // Mapowanie na zakres PWM: od MIN_BRIGHTNESS do 255.
      // Nigdy nie ustawiamy podswietlenia ponizej MIN_BRIGHTNESS -
      // to zapobiega calkowitemu wygaszeniu ekranu, gdy wskaznik potencjometru
      // jest blisko masy albo pin ADC odczytuje ~0 (np. wisiacy/luzny kabel).
      int newBrightness = map(potValue, 0, 4095, MIN_BRIGHTNESS, 255);

      // Rampa - zmianamaxymalnie o MAX_BRIGHTNESS_STEP na okno pomiaru.
      // Chroni przed naglym skokiem jasnosci (np. 200 -> 0) przy zaklóceniu ADC.
      if (newBrightness > currentBrightness + MAX_BRIGHTNESS_STEP) {
        newBrightness = currentBrightness + MAX_BRIGHTNESS_STEP;
      } else if (newBrightness < currentBrightness - MAX_BRIGHTNESS_STEP) {
        newBrightness = currentBrightness - MAX_BRIGHTNESS_STEP;
      }

      // Histereza - zmiana tylko jeśli różnica > 2 (eliminuje drgania)
      if (abs(newBrightness - currentBrightness) > 2) {
        currentBrightness = newBrightness;
        ledcWrite(TFT_BL_LEDC_CHANNEL, currentBrightness);
      }
    }
#endif

    // --- obsługa przycisku BOOT ---
    vTaskDelay(20);
    if (digitalRead(0) == LOW)
    {
      navigationStack->updateKey(SPECKEY_MENU, true);
      bootButtonWasPressed = true;
    }
    else if (bootButtonWasPressed)
    {
      navigationStack->updateKey(SPECKEY_MENU, false);
      navigationStack->pressKey(SPECKEY_MENU);
      bootButtonWasPressed = false;
    }
  }
}

// Puste loop() - framework Arduino ESP32 wymaga symbolu o C++'owej nazwie "loop()"
// (linker zgłasza: undefined reference to `loop()' z main.cpp frameworka).
// Nie wolno dawać tego przed setup() ani w bloku #ifdef, ani jako "static" -
// musi to być globalna definicja dokładnie tej sygnatury.
// Cała logika pętli głównej znajduje się w setup() (while(true)).
void loop()
{
}
