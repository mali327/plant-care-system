// Plant Care System - CMP5010
// Physical Computing

#include <LiquidCrystal.h>
#include <DHT.h>

// ================== Calibrated numbers ==================
#define PLANT_NAME       "Mint"
#define DRY_SOIL         205      // below this = too dry
#define WET_SOIL         265      // above this = too wet
#define PUMP_MS          500
#define TANK_BUDGET_MS   4000
#define WAIT_MIN         60
#define COLD_WARNING_C   10
#define ENC_STEPS        1
// ========================================================

// ---------- Safety limits ----------
#define MAX_PUMP_MS      10000
#define MAX_TRIES        6
#define SETTLE_SEC       10
#define SENSOR_MIN       30       
#define SENSOR_MAX       850      
#define IDLE_RETURN_MS   30000UL

// ---------- Pins ----------
#define GREEN_LED        11
#define YELLOW_LED       12
#define RED_LED          13
#define SENSOR_PIN       A0
#define CTRL_SENSOR_PIN  A1
#define RELAY_PIN        22
#define DHT_PIN          26
#define ENC_CLK          18
#define ENC_DT           31
#define ENC_SW           24

LiquidCrystal lcd(7, 6, 5, 4, 3, 2);
DHT dht(DHT_PIN, DHT11);

// ---------- Pages ----------
enum Page { P_OVERVIEW, P_SOIL, P_CONTROL, P_TEMP, P_PUMP, NUM_PAGES };

int page = P_OVERVIEW;
bool needRedraw = true;
unsigned long lastInput = 0;
volatile int encDelta = 0;

// ---------- State ----------
int moisture = 0;
int ctrlMoisture = 0;
bool pumpOn = false;
bool cooling = false;
bool hasWatered = false;
int tries = 0;
unsigned int totalRuns = 0;
unsigned long totalPumpMs = 0;   
bool refillNeeded = false;
unsigned long pumpStart = 0;
unsigned long lastWaterEnd = 0;
unsigned long lastRead = 0;
char statusText[17] = "Starting...";

float tempC = 0;
float humidity = 0;
bool tempValid = false;
bool tooCold = false;
bool firstTempDone = false;
unsigned long lastTemp = 0;

// ---------- CSV logging ----------
int readingCount = 0;
unsigned long lastCsvReading = 0;
bool csvStarted = false;

// ---------- Helpers ----------
void showLine(byte row, const char* text) {
  char buf[17];
  snprintf(buf, sizeof(buf), "%-16s", text);
  lcd.setCursor(0, row);
  lcd.print(buf);
}

void setLeds(bool g, bool y, bool r) {
  digitalWrite(GREEN_LED, g);
  digitalWrite(YELLOW_LED, y);
  digitalWrite(RED_LED, r);
}

void pumpSet(bool on) {
  digitalWrite(RELAY_PIN, on ? LOW : HIGH);
  pumpOn = on;
}

int readMoistureOn(int pin) {
  long total = 0;
  for (int i = 0; i < 10; i++) {
    total += analogRead(pin);
  }
  return total / 10;
}

void readTemperature() {
  float t = dht.readTemperature();
  float h = dht.readHumidity();

  if (isnan(t) || isnan(h)) {
    tempValid = false;
    tooCold = false;
    return;
  }

  tempC = t;
  humidity = h;
  tempValid = true;
  tooCold = tempC < COLD_WARNING_C;
}
void logCsv() {

  if (!csvStarted) {
    Serial.println("reading,test_moisture,control_moisture");
    csvStarted = true;
    lastCsvReading = millis();
  }

  if (readingCount < 3 &&
      millis() - lastCsvReading >= 5000UL) {

    lastCsvReading = millis();

    Serial.print(readingCount + 1);
    Serial.print(",");
    Serial.print(moisture);
    Serial.print(",");
    Serial.println(ctrlMoisture);

    readingCount++;

    if (readingCount == 3) {
      Serial.println("3 readings completed.");
    }
  }
}

// ---------- Encoder ----------
void onEncoder() {
  static unsigned long last = 0;
  unsigned long now = micros();

  if (now - last < 3000) return;

  last = now;

  if (digitalRead(ENC_CLK) == digitalRead(ENC_DT)) {
    encDelta--;
  } else {
    encDelta++;
  }
}

int takeEncoder() {
  static int accum = 0;

  noInterrupts();
  int d = encDelta;
  encDelta = 0;
  interrupts();

  accum += d;

  int steps = accum / ENC_STEPS;
  accum -= steps * ENC_STEPS;

  return steps;
}

bool buttonPressed() {
  static bool last = HIGH;
  static unsigned long t = 0;

  bool now = digitalRead(ENC_SW);

  if (now != last && millis() - t > 50) {
    t = millis();
    last = now;

    if (now == LOW) return true;
  }

  return false;
}

// ---------- Display ----------
void draw() {
  char l0[17] = "";
  char l1[17] = "";

  switch (page) {

    case P_OVERVIEW:
      snprintf(l0, sizeof(l0), "%-9s %4d",
               PLANT_NAME, moisture);
      strncpy(l1, statusText, 16);
      break;

    case P_SOIL:
      snprintf(l0, sizeof(l0), "Soil now: %d", moisture);
      snprintf(l1, sizeof(l1), "D<%d W>%d",
               DRY_SOIL, WET_SOIL);
      break;

    case P_PUMP:
      snprintf(l0, sizeof(l0), "Pump: %s %d.%ds",
               pumpOn ? "ON" : "OFF",
               PUMP_MS / 1000, (PUMP_MS % 1000) / 100);

      if (hasWatered) {
        snprintf(l1, sizeof(l1), "Last:%lum Run:%u",
                 (millis() - lastWaterEnd) / 60000UL,
                 totalRuns);
      } else {
        snprintf(l1, sizeof(l1), "Not watered yet");
      }
      break;

    case P_TEMP:
      if (tempValid) {
        snprintf(l0, sizeof(l0), "Temp: %d C",
                 (int)tempC);
        snprintf(l1, sizeof(l1), "Humidity: %d%%",
                 (int)humidity);
      } else {
        snprintf(l0, sizeof(l0), "Temperature");
        snprintf(l1, sizeof(l1), "No reading");
      }
      break;

    case P_CONTROL:
      snprintf(l0, sizeof(l0), "Control Plant");
      snprintf(l1, sizeof(l1), "Soil: %d", ctrlMoisture);
      break;
  }

  showLine(0, l0);
  showLine(1, l1);
}

// ---------- Setup ----------
void setup() {

  digitalWrite(RELAY_PIN, HIGH);
  pinMode(RELAY_PIN, OUTPUT);

  Serial.begin(9600);

  dht.begin();

  pinMode(GREEN_LED, OUTPUT);
  pinMode(YELLOW_LED, OUTPUT);
  pinMode(RED_LED, OUTPUT);

  setLeds(false, false, false);

  pinMode(ENC_CLK, INPUT_PULLUP);
  pinMode(ENC_DT, INPUT_PULLUP);
  pinMode(ENC_SW, INPUT_PULLUP);

  attachInterrupt(
    digitalPinToInterrupt(ENC_CLK),
    onEncoder,
    RISING
  );


  // LCD startup
  delay(500);

  lcd.begin(16, 2);

  lcd.print("Plant Care");
  lcd.setCursor(0, 1);

  lcd.print("System");

  delay(2000);

  lcd.clear();

  lastInput = millis();

  // Start CSV logging
  Serial.println("Plant monitoring started.");
}

// ---------- Loop ----------
void loop() {

  // Stop pump on time
  if (pumpOn) {

    unsigned long ms = PUMP_MS < MAX_PUMP_MS
                       ? PUMP_MS : MAX_PUMP_MS;

    if (millis() - pumpStart >= ms) {

      pumpSet(false);
      cooling = true;
      hasWatered = true;
      lastWaterEnd = millis();
      needRedraw = true;
    }
  }

  // Rotary encoder
  int turns = takeEncoder();
  bool pressed = buttonPressed();

  if (turns != 0) {

    page = (page + (turns > 0 ? 1 : -1)
            + NUM_PAGES) % NUM_PAGES;

    lastInput = millis();
    needRedraw = true;
  }

  if (pressed) {

    if (refillNeeded) {
        totalRuns = 0;
        totalPumpMs = 0;      // tank refilled: reset water budget
        refillNeeded = false;
        tries = 0;
        cooling = false;
    }

    page = P_OVERVIEW;
    lastInput = millis();
    needRedraw = true;
  }

  if (page != P_OVERVIEW &&
      millis() - lastInput > IDLE_RETURN_MS) {

    page = P_OVERVIEW;
    needRedraw = true;
  }

  // Sensors and watering: once per second
  if (millis() - lastRead >= 1000) {

    lastRead = millis();
    needRedraw = true;

    // Temperature
    if (!firstTempDone ||
        millis() - lastTemp >= 30000UL) {

      firstTempDone = true;
      lastTemp = millis();
      readTemperature();
    }

    // Moisture sensors
    moisture = readMoistureOn(SENSOR_PIN);
    ctrlMoisture = readMoistureOn(CTRL_SENSOR_PIN);

    // Test plant sensor safety
    if (moisture < SENSOR_MIN ||
        moisture > SENSOR_MAX) {

      pumpSet(false);
      setLeds(false, false, true);
      strcpy(statusText, "SENSOR ERROR");

    } else {

    static bool tooWetState = false;
    static bool tooDryState = false;

    if (!tooWetState && moisture > WET_SOIL) {
        tooWetState = true;
    }
    else if (tooWetState && moisture < WET_SOIL - 20) {
        tooWetState = false;
    }

    if (!tooDryState && moisture < DRY_SOIL) {
        tooDryState = true;
    }
    else if (tooDryState && moisture > DRY_SOIL + 20) {
        tooDryState = false;
    }

    bool tooWet = tooWetState;
    bool tooDry = tooDryState;

      unsigned long waitMs =
        (unsigned long)WAIT_MIN * 60000UL;

      if (!tooDry && !pumpOn) {
        tries = 0;
      }

      if (cooling &&
          millis() - lastWaterEnd >= waitMs) {

        cooling = false;
      }

      bool alarm = tooDry && !pumpOn &&
                   !cooling && tries >= MAX_TRIES;

      // Start watering
      if (tooDry && !pumpOn && !cooling &&
          !alarm && !refillNeeded &&
          millis() > SETTLE_SEC * 1000UL) {

          pumpSet(true);
          pumpStart = millis();
          tries++;
          totalRuns++;
          totalPumpMs += PUMP_MS;

          // Tank warning is based on total pump time, so it stays
          // correct if PUMP_MS is changed
          if (totalPumpMs >= TANK_BUDGET_MS) {
            refillNeeded = true;
          }
      }

      // LEDs
      if (alarm) {
        setLeds(false, false, true);
      }
      else if (tooWet || tooDry || pumpOn || tooCold) {
        setLeds(false, true, false);
      }
      else {
        setLeds(true, false, false);
      }

      // Status text
        if (pumpOn) {
            strcpy(statusText, "WATERING...");
        }
        else if (refillNeeded) {
            strcpy(statusText, "TOP UP WATER!");
        }
        else if (alarm) {
          strcpy(statusText, "CHECK WATER TANK");
        }
        else if (tooDry && cooling) {

        unsigned long left =
          (waitMs - (millis() - lastWaterEnd))
          / 60000UL + 1;

        snprintf(statusText, sizeof(statusText),
                 "Dry, wait %lum", left);
      }
      else if (tooDry) {
        strcpy(statusText, "Status: TOO DRY");
      }
      else if (tooWet) {
        strcpy(statusText, "Status: TOO WET");
      }
      else if (tooCold) {
        snprintf(statusText, sizeof(statusText),
                 "COLD WARN: %dC", (int)tempC);
      }
      else if (tempValid) {
        snprintf(statusText, sizeof(statusText),
                 "Ideal %dC %d%%",
                 (int)tempC, (int)humidity);
      }
      else {
        strcpy(statusText, "Status: IDEAL");
      }
    }
  }

  // Take three CSV readings, five seconds apart
  if (readingCount < 3) {
    logCsv();
  }

  // Redraw LCD when something changes
  if (needRedraw) {
    needRedraw = false;
    draw();
  }
}