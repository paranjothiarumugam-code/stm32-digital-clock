/*
 * STM32F103C8T6 Digital Clock
 * DS3231 RTC + DHT11 Temp/Humidity + 20x4 I2C LCD + Rotary Encoder Alarm
 *
 * Board: Generic STM32F1 series -> BluePill F103C8
 * Upload method: STLink
 *
 * Libraries required (Library Manager):
 *   - RTClib (Adafruit)
 *   - LiquidCrystal_I2C (Frank de Brabander or similar, 0x27 addr)
 *   - DHT sensor library (Adafruit) + Adafruit Unified Sensor (dependency)
 *
 * I2C pins (I2C1): PB6 = SCL, PB7 = SDA  (DS3231 + LCD only)
 * DHT11 data pin: PA4 (single-wire digital, not I2C)
 * Encoder: PA0 = CLK, PA1 = DT, PA2 = SW (button)
 * Buzzer: PA3
 */

#include <Wire.h>
#include <RTClib.h>
#include <LiquidCrystal_I2C.h>
#include <DHT.h>

// ---------- Pin definitions ----------
#define ENC_CLK   PA0
#define ENC_DT    PA1
#define ENC_SW    PA2
#define BUZZER    PA3
#define DHT_PIN   PA4
#define DHT_TYPE  DHT11

// ---------- Peripherals ----------
RTC_DS3231 rtc;
LiquidCrystal_I2C lcd(0x27, 20, 4);
DHT dht(DHT_PIN, DHT_TYPE);

// ---------- State ----------
enum Mode { RUN, SET_HOUR, SET_MIN, SET_DAY, SET_MONTH, SET_YEAR, SET_ALARM_HOUR, SET_ALARM_MIN, SET_ALARM_TOGGLE };
Mode mode = RUN;

int alarmHour = 7;
int alarmMin = 0;
bool alarmEnabled = false;
bool alarmRinging = false;

volatile int encDelta = 0;

unsigned long lastSensorRead = 0;
float lastTemp = 0.0;
float lastHum = 0.0;

unsigned long lastButtonPress = 0;
const unsigned long DEBOUNCE_MS = 200;
unsigned long modeEnteredAt = 0;
const unsigned long MODE_TIMEOUT_MS = 8000; // auto-return to RUN if idle

// ---------- Encoder interrupt (state-machine quadrature decode) ----------
// Based on Ben Buxton's robust rotary encoder algorithm - tracks full
// transition sequence instead of relying on precise edge timing, so it
// tolerates bounce and near-simultaneous CLK/DT changes.

#define ENC_R_START     0x0
#define ENC_R_CW_FINAL  0x1
#define ENC_R_CW_BEGIN  0x2
#define ENC_R_CW_NEXT   0x3
#define ENC_R_CCW_BEGIN 0x4
#define ENC_R_CCW_FINAL 0x5
#define ENC_R_CCW_NEXT  0x6
#define ENC_DIR_CW      0x10
#define ENC_DIR_CCW     0x20

const unsigned char encStateTable[7][4] = {
  {ENC_R_START, ENC_R_CW_BEGIN, ENC_R_CCW_BEGIN, ENC_R_START},
  {ENC_R_CW_NEXT, ENC_R_START, ENC_R_CW_FINAL, ENC_R_START | ENC_DIR_CW},
  {ENC_R_CW_NEXT, ENC_R_CW_BEGIN, ENC_R_START, ENC_R_START},
  {ENC_R_CW_NEXT, ENC_R_CW_BEGIN, ENC_R_CW_FINAL, ENC_R_START},
  {ENC_R_CCW_NEXT, ENC_R_START, ENC_R_CCW_BEGIN, ENC_R_START},
  {ENC_R_CCW_NEXT, ENC_R_CCW_FINAL, ENC_R_START, ENC_R_START | ENC_DIR_CCW},
  {ENC_R_CCW_NEXT, ENC_R_CCW_FINAL, ENC_R_CCW_BEGIN, ENC_R_START}
};

volatile unsigned char encState = ENC_R_START;

void readEncoder() {
  unsigned char pinState = (digitalRead(ENC_CLK) << 1) | digitalRead(ENC_DT);
  encState = encStateTable[encState & 0xf][pinState];
  unsigned char dir = encState & 0x30;
  if (dir == ENC_DIR_CW) {
    encDelta++;
  } else if (dir == ENC_DIR_CCW) {
    encDelta--;
  }
}

void setup() {
  Wire.begin();

  pinMode(ENC_CLK, INPUT_PULLUP);
  pinMode(ENC_DT, INPUT_PULLUP);
  pinMode(ENC_SW, INPUT_PULLUP);
  pinMode(BUZZER, OUTPUT);
  digitalWrite(BUZZER, LOW);

  attachInterrupt(digitalPinToInterrupt(ENC_CLK), readEncoder, CHANGE);
  attachInterrupt(digitalPinToInterrupt(ENC_DT), readEncoder, CHANGE);

  lcd.init();
  lcd.backlight();

  if (!rtc.begin()) {
    lcd.setCursor(0, 0);
    lcd.print("RTC NOT FOUND");
    while (1) delay(1000);
  }

  if (rtc.lostPower()) {
    // Only runs if backup battery was also dead; otherwise DS3231 keeps time
    rtc.adjust(DateTime(F(__DATE__), F(__TIME__)));
  }

  dht.begin();

  lcd.clear();
}

// ---------- Helpers ----------
void printTwoDigits(int val) {
  if (val < 10) lcd.print('0');
  lcd.print(val);
}

void checkButton() {
  if (digitalRead(ENC_SW) == LOW && millis() - lastButtonPress > DEBOUNCE_MS) {
    lastButtonPress = millis();
    modeEnteredAt = millis();
    switch (mode) {
      case RUN:               mode = SET_HOUR; break;
      case SET_HOUR:          mode = SET_MIN; break;
      case SET_MIN:           mode = SET_DAY; break;
      case SET_DAY:           mode = SET_MONTH; break;
      case SET_MONTH:         mode = SET_YEAR; break;
      case SET_YEAR:          mode = SET_ALARM_HOUR; break;
      case SET_ALARM_HOUR:    mode = SET_ALARM_MIN; break;
      case SET_ALARM_MIN:     mode = SET_ALARM_TOGGLE; break;
      case SET_ALARM_TOGGLE:  mode = RUN; break;
    }
    if (alarmRinging) {
      alarmRinging = false;
      digitalWrite(BUZZER, LOW);
    }
  }
}

void applyEncoder() {
  if (encDelta == 0) return;
  noInterrupts();
  int delta = encDelta;
  encDelta = 0;
  interrupts();
  modeEnteredAt = millis();

  DateTime now = rtc.now();
  int h = now.hour();
  int m = now.minute();
  int s = now.second();
  int d = now.day();
  int mo = now.month();
  int y = now.year();

  switch (mode) {
    case SET_HOUR:
      h = (h + delta + 24) % 24;
      rtc.adjust(DateTime(y, mo, d, h, m, s));
      break;
    case SET_MIN:
      m = (m + delta + 60) % 60;
      rtc.adjust(DateTime(y, mo, d, h, m, 0));
      break;
    case SET_DAY:
      d = ((d - 1 + delta + 31) % 31) + 1; // simple wrap 1-31, doesn't validate month length
      rtc.adjust(DateTime(y, mo, d, h, m, s));
      break;
    case SET_MONTH:
      mo = ((mo - 1 + delta + 12) % 12) + 1;
      rtc.adjust(DateTime(y, mo, d, h, m, s));
      break;
    case SET_YEAR:
      y = y + delta; // no wrap, just increments/decrements from current year
      rtc.adjust(DateTime(y, mo, d, h, m, s));
      break;
    case SET_ALARM_HOUR:
      alarmHour = (alarmHour + delta + 24) % 24;
      break;
    case SET_ALARM_MIN:
      alarmMin = (alarmMin + delta + 60) % 60;
      break;
    case SET_ALARM_TOGGLE:
      if (delta != 0) alarmEnabled = !alarmEnabled;
      break;
    default:
      break;
  }
}

void checkModeTimeout() {
  if (mode != RUN && millis() - modeEnteredAt > MODE_TIMEOUT_MS) {
    mode = RUN;
  }
}

void checkAlarm(DateTime now) {
  if (alarmEnabled && !alarmRinging &&
      now.hour() == alarmHour && now.minute() == alarmMin && now.second() == 0) {
    alarmRinging = true;
  }

  if (alarmRinging) {
    // simple toggling beep
    digitalWrite(BUZZER, (now.second() % 2 == 0) ? HIGH : LOW);
  }
}

void updateDisplay(DateTime now) {
  lcd.setCursor(0, 0);
  printTwoDigits(now.hour());
  lcd.print(':');
  printTwoDigits(now.minute());
  lcd.print(':');
  printTwoDigits(now.second());
  lcd.print(mode == SET_HOUR ? " <SET H" : (mode == SET_MIN ? " <SET M" : "       "));

  lcd.setCursor(0, 1);
  printTwoDigits(now.day());
  lcd.print('/');
  printTwoDigits(now.month());
  lcd.print('/');
  lcd.print(now.year());
  lcd.print(mode == SET_DAY ? " <D" : (mode == SET_MONTH ? " <M" : (mode == SET_YEAR ? " <Y" : "   ")));
  lcd.print("     ");

  lcd.setCursor(0, 2);
  lcd.print("T:");
  lcd.print(lastTemp, 1);
  lcd.print("C H:");
  lcd.print(lastHum, 0);
  lcd.print("%      ");

  lcd.setCursor(0, 3);
  lcd.print("Alarm ");
  printTwoDigits(alarmHour);
  lcd.print(':');
  printTwoDigits(alarmMin);
  lcd.print(alarmEnabled ? " ON " : " OFF");
  lcd.print(mode == SET_ALARM_HOUR ? "<H" :
             mode == SET_ALARM_MIN ? "<M" :
             mode == SET_ALARM_TOGGLE ? "<E" : "  ");
}

void loop() {
  checkButton();
  applyEncoder();
  checkModeTimeout();

  DateTime now = rtc.now();

  if (millis() - lastSensorRead > 2500) {
    lastSensorRead = millis();
    float t = dht.readTemperature();
    float h = dht.readHumidity();
    // DHT11 occasionally returns NaN on a bad read; keep last good value
    if (!isnan(t)) lastTemp = t;
    if (!isnan(h)) lastHum = h;
  }

  checkAlarm(now);
  updateDisplay(now);

  delay(150); // display refresh throttle, encoder still serviced via interrupt
}
