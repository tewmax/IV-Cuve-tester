/*
 * เฟิร์มแวร์ F/W 2.0.6 (AB LED on PCF8574_0x26_P0)
 * - AD9833 + OLED + PCF8574 (0x27, 0x26)
 * - VR กลับด้าน: หมุนตามเข็ม = สลับเร็วขึ้น
 * - บันทึกค่าโหมด, ความถี่ และรีเลย์ล่าสุด
 * - ปรับปรุงการแสดงผล OLED ให้ไม่ใช้ String Class
 * - เพิ่ม LED A/B Output ที่ PCF8574 (0x26) Pin P0
 */

#include <SPI.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Preferences.h>
#include "AD9833.h"
#include <PCF8574.h>

// ---------- Preferences ----------
Preferences preferences;
const char* PREF_NAMESPACE = "ad9833_settings";
const char* KEY_MODE = "mode";
const char* KEY_VAR_FREQ = "var_freq";
const char* KEY_FIXED_IDX = "fixed_idx";
const char* KEY_SEQ_IDX = "seq_idx";

// ---------- AD9833 ----------
SPIClass mySPI(VSPI);
AD9833 gen(5, &mySPI); // CS = 5

// ---------- OLED ----------
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1
#define OLED_SDA 21
#define OLED_SCL 22
#define OLED_I2C_ADDRESS 0x3C
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

// ---------- PCF8574 (0x27) - LEDs ----------
#define PCF8574_ADDR 0x27
PCF8574 pcfLED(PCF8574_ADDR); // ใช้ไลบรารี PCF8574
#define BIT_AB_TOGGLE 0
#define BIT_VR_MODE 1
#define BIT_50HZ 7
#define BIT_200HZ 6
#define BIT_2KHZ 5
#define BIT_20KHZ 4
uint8_t pcf_led_state = 0xFF; // Active LOW: 0xFF คือสถานะ LED OFF ทั้งหมด

// ---------- PCF8574 (0x26) - Relay/Load LEDs ----------
#define PCF8574_ADDR_RELAY_LED 0x26
PCF8574 pcfRelayLED(PCF8574_ADDR_RELAY_LED);
uint8_t relay_led_state = 0xFF; // Active LOW: 0xFF คือสถานะ LED OFF ทั้งหมด

// 🛠️ แก้ไขตามคำขอ: เพิ่ม P0 เข้าไป
const uint8_t RELAY_LED_PINS[6] = {7, 6, 5, 4, 1, 0}; // P7-P6-P5-P4-P1-P0
const uint8_t AB_LED_PIN = 0; // P0 ใช้สำหรับ A/B LED
const uint8_t NUM_RELAY_PINS = 5; // จำนวนรีเลย์/โหลด (P7-P6-P5-P4-P1)

// ---------- ฟังก์ชัน PCF8574 0x26 (Relay/Load) ----------
void initRelayLEDs() {
  pcfRelayLED.begin();
  pcfRelayLED.write8(0xFF); // ปิดทุก LED
}

// 🛠️ ปรับปรุง: ให้ฟังก์ชันนี้ควบคุมเฉพาะ Relay/Load (P1, P4-P7) โดยคงสถานะ P0 เดิม
void updateRelayLEDs(int index) {
  // 1. คัดลอกสถานะปัจจุบัน (รวมถึงสถานะ P0)
  uint8_t new_state = relay_led_state;

  // 2. ปิด Pins โหลดทั้งหมด (ตั้งเป็น 1) โดยคงสถานะ P0 (บิต 0)
  // สร้าง Mask ที่มี 0 เฉพาะ P0 และ 1 ที่ P1, P4-P7
  // (1 << 1) | (1 << 4) | (1 << 5) | (1 << 6) | (1 << 7)
  uint8_t load_pins_mask = 0b11110010; // Mask สำหรับ Pins โหลด (บิต P0 เป็น 0)
  new_state |= load_pins_mask; // ตั้งค่า Pins โหลดทั้งหมดเป็น 1 (OFF)

  // 3. เปิด (0) เฉพาะ Pin โหลดที่ถูกเลือก
  if (index >= 0 && index < NUM_RELAY_PINS) {
    uint8_t pin = RELAY_LED_PINS[index]; // P7, P6, P5, P4, หรือ P1
    new_state &= ~(1 << pin); // Active LOW = ON
  }

  // 4. อัปเดตตัวแปร global และเขียนออกไป
  relay_led_state = new_state;
  pcfRelayLED.write8(relay_led_state);
}

// ---------- ขาอินพุต/เอาต์พุต ----------
const int CYCLE_FREQ_SW = 36;
const int CYCLE_OUTPUT_SW = 39;
const int ENCODER_CLK_PIN = 25;
const int ENCODER_DT_PIN = 26;
const int MODE_TOGGLE_SW = 27;
const int AB_TOGGLE_SW = 35;
const int OLED_TOGGLE_SW = 34;
const int AB_RATE_VR = 14;
const int AB_OUTPUT_PIN = 4;
const int SEQUENTIAL_PINS[] = {19, 12, 13, 17, 16};
const int NUM_SEQUENTIAL_PINS = 5;
int sequential_pin_index = 0;
const char* RESISTANCE_LABELS[] = {"50R", "100R", "1K", "10K", "100K"};

// ---------- ความถี่ ----------
// ... (โค้ดส่วนความถี่เดิม)
const int NUM_FREQS = 4;
const float FREQS[NUM_FREQS] = {50.0, 200.0, 2000.0, 20000.0};
const long MIN_FREQ = 20; //ความถี่ต่ำสุด
const long MAX_FREQ = 50000;//ความถี่สูงสุด

// ---------- สถานะ ----------
// ... (โค้ดส่วนสถานะเดิม)
int current_mode = 0; // 0: Fixed, 1: Variable
int freq_index = 0;
int last_fixed_index = 0;
float current_frequency = FREQS[0];
float saved_var_frequency = FREQS[0];
bool ab_toggle_enabled = false;
bool ab_output_state = LOW;

// ---------- สวิตช์ ----------
// ... (โค้ดส่วนสวิตช์เดิม)
const int SW_PINS[] = {CYCLE_FREQ_SW, CYCLE_OUTPUT_SW, MODE_TOGGLE_SW, AB_TOGGLE_SW, OLED_TOGGLE_SW};
enum { SW1_FREQ, SW5_OUTPUT, SW2_MODE, SW3_AB, SW4_OLED };

// ---------- Timing ----------
// ... (โค้ดส่วน Timing เดิม)
const long debounce_delay = 250;
unsigned long last_press_time[5] = {0, 0, 0, 0, 0};
unsigned long last_ab_toggle_time = 0;
const long AB_DELAY_MAX = 3000; // สลับช้าสุด (3.0 วินาที)
const long AB_DELAY_MIN = 50;  // สลับเร็วสุด (50 มิลลิวินาที)
const unsigned long AUTO_OFF_TIMEOUT = 10UL * 60UL * 1000UL;
unsigned long last_activity_time = 0;
bool is_display_on = true;

// ---------- Encoder ----------
// ... (โค้ดส่วน Encoder เดิม)
volatile int encoder_delta = 0;
unsigned long last_encoder_process_time = 0;
const long ENCODER_DEBOUNCE = 50;

// ---------- Preferences ----------
// ... (โค้ดส่วน saveSettings/loadSettings เดิม)
void saveSettings() {
  preferences.begin(PREF_NAMESPACE, false);
  preferences.putInt(KEY_MODE, current_mode);
  preferences.putFloat(KEY_VAR_FREQ, saved_var_frequency);
  preferences.putInt(KEY_FIXED_IDX, last_fixed_index);
  preferences.putInt(KEY_SEQ_IDX, sequential_pin_index);
  preferences.end();
}

void loadSettings() {
  preferences.begin(PREF_NAMESPACE, true);
  current_mode = preferences.getInt(KEY_MODE, 0);
  last_fixed_index = preferences.getInt(KEY_FIXED_IDX, 0);
  saved_var_frequency = preferences.getFloat(KEY_VAR_FREQ, FREQS[0]);
  sequential_pin_index = preferences.getInt(KEY_SEQ_IDX, 0);
  preferences.end();

  if (saved_var_frequency < MIN_FREQ || saved_var_frequency > MAX_FREQ) saved_var_frequency = FREQS[0];
  if (last_fixed_index < 0 || last_fixed_index >= NUM_FREQS) last_fixed_index = 0;
  if (sequential_pin_index < 0 || sequential_pin_index >= NUM_SEQUENTIAL_PINS) sequential_pin_index = 0;

  freq_index = last_fixed_index;
  current_frequency = (current_mode == 0) ? FREQS[last_fixed_index] : saved_var_frequency;
}

// ---------- ISR ----------
void IRAM_ATTR handleEncoderCLK() {
  if (digitalRead(ENCODER_CLK_PIN) == digitalRead(ENCODER_DT_PIN)) encoder_delta--;
  else encoder_delta++;
}

// ---------- Helper ----------

void updateAllLEDs() {
  uint8_t temp_state = 0xFF;
  if (ab_toggle_enabled) temp_state &= ~(1 << BIT_AB_TOGGLE);

  // LED บอกโหมด VR/Fixed
  if (current_mode == 1) temp_state &= ~(1 << BIT_VR_MODE);
  else {
    temp_state |= (1 << BIT_VR_MODE); // ถ้าไม่เป็น VR Mode (Fixed Mode)
    switch (freq_index) {
      case 0: temp_state &= ~(1 << BIT_50HZ); break;
      case 1: temp_state &= ~(1 << BIT_200HZ); break;
      case 2: temp_state &= ~(1 << BIT_2KHZ); break;
      case 3: temp_state &= ~(1 << BIT_20KHZ); break;
    }
  }
  pcf_led_state = temp_state;
  pcfLED.write8(pcf_led_state); // ใช้ pcfLED ที่ประกาศใหม่
}

void cycleSequentialOutputs() {
  for (int i = 0; i < NUM_SEQUENTIAL_PINS; i++) digitalWrite(SEQUENTIAL_PINS[i], LOW);
  sequential_pin_index = (sequential_pin_index + 1) % NUM_SEQUENTIAL_PINS;
  digitalWrite(SEQUENTIAL_PINS[sequential_pin_index], HIGH);
  updateRelayLEDs(sequential_pin_index);
}

void displayFrequency(float freq, int mode) {
  if (!is_display_on) return;

  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  // Header
  // 🛠️ อัปเดตเวอร์ชัน F/W เป็น 2.0.6
  display.setCursor(37, 0);
  display.print("F/W 2.0.6");

  // Mode Info
  display.setCursor(0, 10);
  display.print("MODE: ");
  display.print(mode == 0 ? "Fixed Freq" : "Variable Freq");

  // A/B Info
  display.setCursor(0, 20);
  display.print("A/B: ");
  display.print(ab_toggle_enabled ? "ON (ALT)" : "OFF");

  // Resistance Info
  display.setCursor(0, 30);
  display.print("RANGE: ");
  display.print(RESISTANCE_LABELS[sequential_pin_index]);
  display.print(" ON");

  // --- Frequency Display (Refactored to avoid String class) ---
  char freq_buffer[10];
  const char* unit_text;
  int decimal_places = (mode == 1) ? 2 : 0; // 2 decimal places for variable mode

  if (freq < 1000.0) {
    unit_text = "Hz";
    // สำหรับ Hz ไม่ต้องมีทศนิยม (ปัดเศษ)
    dtostrf(freq, 0, 0, freq_buffer);
  }
  else if (freq < 1000000.0) {
    unit_text = "kHz";
    dtostrf(freq / 1000.0, 0, decimal_places, freq_buffer);
  }
  else {
    unit_text = "MHz";
    dtostrf(freq / 1000000.0, 0, 2, freq_buffer); // ใช้ 2 ตำแหน่งสำหรับ MHz
  }

  // Calculate position to center the text
  int16_t x1, y1; uint16_t w, h;
  display.setTextSize(3);
  display.getTextBounds(freq_buffer, 0, 0, &x1, &y1, &w, &h);

  int unit_width = (strlen(unit_text) * 6) + 2; // Approx width (6px per char + spacing)
  int total_width = w + unit_width;
  int start_x = (SCREEN_WIDTH - total_width) / 2;

  // Print Frequency value
  display.setCursor(start_x, 40);
  display.print(freq_buffer);

  // Print Unit
  display.setTextSize(1);
  int x_cursor = display.getCursorX();
  int y_cursor = 40 + (24 / 2) - 3; // Center unit text vertically
  display.setCursor(x_cursor, y_cursor);
  display.print(unit_text);

  display.display();
}

// ---------- SETUP ----------
void setup() {
  Serial.begin(115200);
  // 🛠️ อัปเดตเวอร์ชัน F/W เป็น 2.0.6
  Serial.println("=== System Boot F/W 2.0.6 (AB LED on PCF8574_0x26_P0) ===");
  loadSettings();

  Wire.begin(OLED_SDA, OLED_SCL);
  display.begin(SSD1306_SWITCHCAPVCC, OLED_I2C_ADDRESS);
  display.clearDisplay();
  display.setTextSize(2);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 20);
  display.println("BOOTING...");
  display.display();

  // Initialize PCF8574 modules
  pcfLED.begin();
  pcfLED.write8(pcf_led_state); // Set initial state
  initRelayLEDs();
  updateRelayLEDs(sequential_pin_index);

  mySPI.begin(18, 19, 23);
  gen.begin();
  gen.reset();
  gen.setWave(AD9833_SINE);
  gen.setFrequency(current_frequency, 0);

  // Pin setup
  for (int pin : SW_PINS) pinMode(pin, INPUT_PULLUP);
  for (int pin : SEQUENTIAL_PINS) { pinMode(pin, OUTPUT); digitalWrite(pin, LOW); }
  digitalWrite(SEQUENTIAL_PINS[sequential_pin_index], HIGH);
  pinMode(AB_OUTPUT_PIN, OUTPUT);
  digitalWrite(AB_OUTPUT_PIN, LOW);
  pinMode(ENCODER_CLK_PIN, INPUT_PULLUP);
  pinMode(ENCODER_DT_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(ENCODER_CLK_PIN), handleEncoderCLK, CHANGE);

  updateAllLEDs();
  displayFrequency(current_frequency, current_mode);
  last_activity_time = millis();
  Serial.println("System Ready");
}

// ---------- LOOP ----------
void loop() {
  unsigned long now = millis();

// --- ตรวจจับการหมุน Encoder ---
if (encoder_delta != 0 && now - last_encoder_process_time > ENCODER_DEBOUNCE) {
  last_encoder_process_time = now;
  last_activity_time = now;
  if (current_mode == 1) {
    float step_size;

    // 1. กำหนด Step Size ตามช่วงความถี่ปัจจุบัน
    if (saved_var_frequency > 1900.0) { // > 2 kHz
      step_size = 1000.0; // 1 kHz
    } else if (saved_var_frequency > 190.0) { // 200 Hz - 2 kHz
      step_size = 100.0; // 100 Hz
    } else { // 20 Hz - 200 Hz
      step_size = 10.0; // 10 Hz
    }

    // 2. ปรับความถี่ตาม Step Size และทิศทาง Encoder
    saved_var_frequency += encoder_delta * step_size;

    // 3. ตรวจสอบขีดจำกัดความถี่ (Min/Max)
    if (saved_var_frequency < MIN_FREQ) saved_var_frequency = MIN_FREQ;
    if (saved_var_frequency > MAX_FREQ) saved_var_frequency = MAX_FREQ;

    current_frequency = saved_var_frequency;
    gen.setFrequency(current_frequency, 0);
    displayFrequency(current_frequency, current_mode);
    saveSettings();
  }
  encoder_delta = 0;
}

  // --- ตรวจจับสวิตช์ ---
  for (int i = 0; i < 5; i++) {
    if (digitalRead(SW_PINS[i]) == LOW && now - last_press_time[i] > debounce_delay) {
      last_press_time[i] = now;
      last_activity_time = now;

      switch (i) {
        case SW1_FREQ:
           if (!is_display_on) {
            // ถ้าจอดับ ให้เปิดจอและแสดงผลทันที
          is_display_on = true;
          updateAllLEDs(); // อัปเดต LED ที่อาจจะเปลี่ยนไปตอนจอจอดับ
          updateRelayLEDs(sequential_pin_index);
          displayFrequency(current_frequency, current_mode);
        break; // จบการทำงานของสวิตช์นี้ (ไม่เปลี่ยนความถี่ในการกดครั้งแรก)
    }

          if (current_mode == 0) {
            // 📍 ใน Fixed Mode: ทำการหมุนเวียนความถี่
            freq_index = (freq_index + 1) % NUM_FREQS;
            current_frequency = FREQS[freq_index];
            last_fixed_index = freq_index;
          } else {
            // 🎯 ใน Variable Mode: สลับกลับไป Fixed Mode
            current_mode = 0; // เปลี่ยนเป็น Fixed Mode
            freq_index = last_fixed_index;
            current_frequency = FREQS[freq_index];
          }
          // โค้ดที่ต้องทำร่วมกัน
          gen.setFrequency(current_frequency, 0);
          updateAllLEDs();
          displayFrequency(current_frequency, current_mode);
          saveSettings();
          break;

        case SW5_OUTPUT:
          cycleSequentialOutputs();
          displayFrequency(current_frequency, current_mode);
          saveSettings();
          break;

        case SW2_MODE:
          if (!is_display_on) {
            // ถ้าจอดับ ให้เปิดจอและอัปเดต LED/Relay แต่ **ไม่เปลี่ยนโหมด**
            is_display_on = true;
            updateAllLEDs();
            updateRelayLEDs(sequential_pin_index);
            displayFrequency(current_frequency, current_mode);
          } else {
            // โค้ดสำหรับเปลี่ยนโหมด
            int next_mode = !current_mode;
            current_mode = next_mode;
            current_frequency = (current_mode == 0) ? FREQS[freq_index] : saved_var_frequency;
            gen.setFrequency(current_frequency, 0);
            updateAllLEDs();
            displayFrequency(current_frequency, current_mode);
            saveSettings();
          }
          break;

        case SW3_AB:
          ab_toggle_enabled = !ab_toggle_enabled;
          updateAllLEDs();
          displayFrequency(current_frequency, current_mode);
          break;

        case SW4_OLED:
          is_display_on = !is_display_on;
          if (!is_display_on) {
            display.clearDisplay(); display.display();
          }
          else {
            displayFrequency(current_frequency, current_mode);
          }
          break;
      }
    }
  }

  // --- สลับ A/B Output (VR Reverse Fixed Logic) และควบคุม P0 ---
  if (ab_toggle_enabled) {
    int vrValue = analogRead(AB_RATE_VR);
    long abDelay = map(vrValue, 0, 4095, AB_DELAY_MAX, AB_DELAY_MIN);

    if (now - last_ab_toggle_time > abDelay) {
      last_ab_toggle_time = now;
      ab_output_state = !ab_output_state;
      digitalWrite(AB_OUTPUT_PIN, ab_output_state);

      // 🛠️ ควบคุม LED P0 (Active LOW: LOW = ON)
      if (ab_output_state == LOW) { // ถ้าขา 4 (AB_OUTPUT_PIN) เป็น LOW
        relay_led_state &= ~(1 << AB_LED_PIN); // P0 = LOW (LED ON)
      } else { // ถ้าขา 4 เป็น HIGH
        relay_led_state |= (1 << AB_LED_PIN); // P0 = HIGH (LED OFF)
      }
      pcfRelayLED.write8(relay_led_state); // เขียนสถานะใหม่ทั้งหมด
    }
  } else {
    digitalWrite(AB_OUTPUT_PIN, LOW);

    // 🛠️ ควบคุม LED P0 เมื่อ A/B ปิด (ต้องปิด P0 ด้วย)
    if ((relay_led_state & (1 << AB_LED_PIN)) == 0) { // ตรวจสอบว่า P0 ยังเปิดอยู่หรือไม่
        relay_led_state |= (1 << AB_LED_PIN); // P0 = HIGH (LED OFF)
        pcfRelayLED.write8(relay_led_state); // เขียนสถานะใหม่ทั้งหมด
    }
  }

  // --- Auto OLED Off ---
  if (is_display_on && now - last_activity_time > AUTO_OFF_TIMEOUT) {
    is_display_on = false;
    display.clearDisplay();
    display.display();
  }
}