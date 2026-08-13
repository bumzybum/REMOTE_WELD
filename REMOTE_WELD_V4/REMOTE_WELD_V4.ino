#define TX2_SIM A2
#define RX2_SIM A3
// SDA = PB7, SCL = PB6

#define VSET V0
#define VMAX V1
#define V_DAC_MAX V2

#define BLYNK_TEMPLATE_ID "T"
#define BLYNK_TEMPLATE_NAME "C"

// Địa chỉ Flash và Offset
#define FLASH_STORAGE_ADDR 0x0800FC00
#define FLASH_AUTH_ADDR    (FLASH_STORAGE_ADDR)
#define FLASH_ID_ADDR      (FLASH_STORAGE_ADDR + 64) // Ghi myID tại offset +64 byte

// ID Mặc định cho tất cả các thiết bị xuất xưởng
const char DEFAULT_ID[] = "device_default";

// ====== Chọn modem ======
#define TINY_GSM_MODEM_SIM7600  // dùng cho A7680C
#define TINY_GSM_RX_BUFFER 1024

#include <TinyGsmClient.h>
#include <BlynkSimpleTinyGSM.h>
#include <Adafruit_MCP4725.h>
#include <IWatchdog.h>
#include <stm32f1xx_hal.h>  // Thư viện HAL cho STM32F1

// Khai báo hàm trước để tránh lỗi biên dịch
void saveToFlash(const char *auth, const char *id);
void readFromFlash(char *auth, int authLen, char *id, int idLen);
void sendAT(const char *command, int timeout);
void updateStatus();
bool syncBlynkConfigFromFirebase();
void start();
void reconnect();
int calculator();
void setDac(int input);
void sendBlynk(int V, float dat);

Adafruit_MCP4725 dac;
HardwareSerial SerialAT(RX2_SIM, TX2_SIM);

TinyGsm modem(SerialAT);
TinyGsmClient client(modem);

const float Vmin = 10.0;
int dacMax = 4095, lastDacMax;
unsigned long testTimeStart = 0;
unsigned long setTimeStart = 0;

float Vset = 30.0, lastVset, Vmax = 44.0, lastVmax;
bool testEnable = false;
bool setEnable = false;

char blynk_auth[35];
char myID[32]; // Mặc định ban đầu dùng "device_default"

const char server[] = "remote-f229c-default-rtdb.asia-southeast1.firebasedatabase.app";
const char apn[] = "v-internet";
const char user[] = "";
const char pass[] = "";

void setup() {
  Wire.begin();
  dac.begin(0x60);
  SerialAT.begin(115200);
  delay(1000);

  // Đọc blynk_auth và myID từ Flash
  readFromFlash(blynk_auth, sizeof(blynk_auth), myID, sizeof(myID));
  delay(100);

  IWatchdog.begin(50000000);
  delay(10000);

  // Đồng bộ cấu hình & Kiểm tra đổi ID từ Firebase
  syncBlynkConfigFromFirebase();

  start();
}

void loop() {
  static int dacInput = 0;
  IWatchdog.reload();
  if (!Blynk.connected()) {
    reconnect();
  }
  Blynk.run();
  bool VsetChange = fabs(Vset - lastVset) > 0.01;
  bool VmaxChange = fabs(Vmax - lastVmax) > 0.01;
  bool dacMaxChange = (dacMax != lastDacMax);
  if (VsetChange || VmaxChange || dacMaxChange) {
    dacInput = calculator();
    lastVset = Vset;
    lastVmax = Vmax;
    lastDacMax = dacMax;
    setEnable = true;
  }
  setDac(dacInput);
}

BLYNK_CONNECTED() {
  Blynk.syncVirtual(VMAX, VSET, V_DAC_MAX);
}

BLYNK_WRITE(VSET) {
  Vset = param.asFloat();
  if (Vset > Vmax) {
    Vset = Vmax;
    sendBlynk(VSET, Vmax);
  }
  if (Vset < Vmin) {
    Vset = Vmin;
    sendBlynk(VSET, Vmin);
  }
}

BLYNK_WRITE(VMAX) {
  Vmax = param.asFloat();
  if (Vset > Vmax) {
    Vset = Vmax;
    sendBlynk(VSET, Vmax);
  }
}

BLYNK_WRITE(V_DAC_MAX) {
  dacMax = param.asInt();
}

void setDac(int input) {
  static uint8_t setNumber = 0;
  if (setEnable && millis() - setTimeStart > 200) {
    if (setNumber > 15) {
      setNumber = 0;
      setEnable = false;
      return;
    }
    dac.setVoltage(input, false);
    setTimeStart = millis();
    setNumber++;
  }
}

void sendBlynk(int V, float dat) {
  char buf[12];
  dtostrf(dat, 0, 2, buf);
  Blynk.virtualWrite(V, buf);
}

void reconnect() {
  if (!modem.isNetworkConnected()) {
    modem.waitForNetwork();
  }
  if (!modem.isGprsConnected()) {
    modem.gprsConnect(apn, user, pass);
  }
  if (!Blynk.connected()) {
    Blynk.connect();
  }
}

int calculator() {
  float Vnumber, scale, Vtaget, dacRaw;
  int dacCalib = 0;
  if (Vset >= 22) {
    dacCalib = dacMax - 10;
  } else {
    dacCalib = dacMax;
  }
  Vnumber = Vmax - Vmin;
  scale = dacCalib / Vnumber;
  Vtaget = Vset - Vmin;
  dacRaw = scale * Vtaget;
  int dacVal = round(dacRaw);
  if (dacVal > dacCalib) dacVal = dacCalib;
  if (dacVal < 0) dacVal = 0;
  return dacVal;
}

void start() {
  Blynk.begin(blynk_auth, modem, apn, user, pass);
}

void sendAT(const char *command, int timeout) {
  while (SerialAT.available()) SerialAT.read();
  SerialAT.println(command);
  char res[100];
  byte index = 0;
  res[0] = '\0';
  long startMs = millis();
  while (millis() - startMs < timeout) {
    if (SerialAT.available()) {
      char c = SerialAT.read();
      if (index < sizeof(res) - 1) {
        res[index++] = c;
        res[index] = '\0';
      }
      if (strstr(res, "OK") != NULL || strstr(res, "ERROR") != NULL) {
        break;
      }
    }
    delay(1);
  }
}

void updateStatus() {
  sendAT("AT+HTTPTERM", 200);
  delay(100);
  sendAT("AT+HTTPINIT", 500);
  delay(100);

  char url[120];
  snprintf(url, sizeof(url), "https://%s/devices/%s.json", server, myID);

  char cmd[210];
  snprintf(cmd, sizeof(cmd), "AT+HTTPPARA=\"URL\",\"%s\"", url);
  sendAT(cmd, 500);
  delay(200);

  sendAT("AT+HTTPPARA=\"CONTENT\",\"application/json\"", 500);
  delay(100);
  sendAT("AT+HTTPPARA=\"USERDATA\",\"X-HTTP-Method-Override: PATCH\"", 500);
  delay(100);

  const char data[] = "{\"status\":\"old\"}";

  snprintf(cmd, sizeof(cmd), "AT+HTTPDATA=%d,3000", strlen(data));
  sendAT(cmd, 500);
  delay(100);

  SerialAT.print(data);
  delay(300);

  while (SerialAT.available()) SerialAT.read();
  SerialAT.println("AT+HTTPACTION=1");

  String res = "";
  long startMs = millis();
  while (millis() - startMs < 6000) {
    if (SerialAT.available()) {
      res += (char)SerialAT.read();
      if (res.indexOf("+HTTPACTION:") != -1) break;
    }
  }

  sendAT("AT+HTTPTERM", 200);
}

bool syncBlynkConfigFromFirebase() {
  sendAT("AT+HTTPTERM", 200);
  delay(100);

  char cmd[210];
  snprintf(cmd, sizeof(cmd), "AT+CGDCONT=1,\"IP\",\"%s\"", apn);
  sendAT(cmd, 500);
  delay(100);

  sendAT("AT+CGACT=1,1", 2000);
  delay(100);

  sendAT("AT+HTTPINIT", 500);
  delay(100);

  char url[120];
  snprintf(url, sizeof(url), "https://%s/devices/%s.json", server, myID);

  snprintf(cmd, sizeof(cmd), "AT+HTTPPARA=\"URL\",\"%s\"", url);
  sendAT(cmd, 500);
  delay(100);

  while (SerialAT.available()) SerialAT.read();
  SerialAT.println("AT+HTTPACTION=0");

  String actionRes = "";
  long startAction = millis();
  while (millis() - startAction < 8000) {
    if (SerialAT.available()) {
      char c = (char)SerialAT.read();
      actionRes += c;
      if (actionRes.indexOf("+HTTPACTION:") != -1 && (c == '\n' || c == '\r')) {
        if (actionRes.length() > actionRes.indexOf("+HTTPACTION:") + 12) break;
      }
    }
  }

  if (actionRes.indexOf(",200,") != -1) {
    int lastComma = actionRes.lastIndexOf(',');
    int dataLen = actionRes.substring(lastComma + 1).toInt();

    if (dataLen > 0) {
      SerialAT.println("AT+HTTPREAD=0," + String(dataLen));
      String body = "";
      long readStart = millis();
      while (millis() - readStart < 3000) {
        while (SerialAT.available()) body += (char)SerialAT.read();
        if (body.indexOf('{') != -1 && body.lastIndexOf('}') != -1) break;
      }

      // TRƯỜNG HỢP 1: Node chưa tồn tại trên Firebase -> Tự động khởi tạo
      if (body.indexOf("null") != -1) {
        sendAT("AT+HTTPTERM", 200);
        delay(100);
        sendAT("AT+HTTPINIT", 500);
        sendAT(cmd, 500);
        sendAT("AT+HTTPPARA=\"CONTENT\",\"application/json\"", 500);
        sendAT("AT+HTTPPARA=\"USERDATA\",\"X-HTTP-Method-Override: PUT\"", 500);

        const char initData[] = "{\"status\":\"new\",\"token\":\"\"}";
        char dataCmd[50];
        snprintf(dataCmd, sizeof(dataCmd), "AT+HTTPDATA=%d,3000", strlen(initData));
        sendAT(dataCmd, 500);
        SerialAT.print(initData);
        delay(300);
        SerialAT.println("AT+HTTPACTION=1");
        delay(2000);

        sendAT("AT+HTTPTERM", 200);
        return true;
      }

      // TRƯỜNG HỢP 2: KIỂM TRA ĐỔI ID TỪ FIREBASE (Tìm trường "new_id")
      int newIdIdx = body.indexOf("\"new_id\":");
      if (newIdIdx != -1) {
        int startQuote = body.indexOf('"', newIdIdx + 9);
        int endQuote = body.indexOf('"', startQuote + 1);

        if (startQuote != -1 && endQuote != -1) {
          String newIDStr = body.substring(startQuote + 1, endQuote);
          newIDStr.trim();

          if (newIDStr.length() > 0 && newIDStr != String(myID)) {
            char oldID[32];
            strlcpy(oldID, myID, sizeof(oldID));

            // A. Lưu ID mới vào Flash
            strlcpy(myID, newIDStr.c_str(), sizeof(myID));
            saveToFlash(blynk_auth, myID);

            // B. Tạo Node mới trên Firebase bằng ID mới
            sendAT("AT+HTTPTERM", 200);
            delay(100);
            sendAT("AT+HTTPINIT", 500);

            char newUrl[120];
            snprintf(newUrl, sizeof(newUrl), "https://%s/devices/%s.json", server, myID);
            snprintf(cmd, sizeof(cmd), "AT+HTTPPARA=\"URL\",\"%s\"", newUrl);
            sendAT(cmd, 500);
            sendAT("AT+HTTPPARA=\"CONTENT\",\"application/json\"", 500);
            sendAT("AT+HTTPPARA=\"USERDATA\",\"X-HTTP-Method-Override: PUT\"", 500);

            String newData = "{\"status\":\"old\",\"token\":\"" + String(blynk_auth) + "\"}";
            snprintf(cmd, sizeof(cmd), "AT+HTTPDATA=%d,3000", newData.length());
            sendAT(cmd, 500);
            SerialAT.print(newData);
            delay(300);
            SerialAT.println("AT+HTTPACTION=1");
            delay(2000);

            // C. Xóa Node ID cũ trên Firebase
            sendAT("AT+HTTPTERM", 200);
            delay(100);
            sendAT("AT+HTTPINIT", 500);

            char oldUrl[120];
            snprintf(oldUrl, sizeof(oldUrl), "https://%s/devices/%s.json", server, oldID);
            snprintf(cmd, sizeof(cmd), "AT+HTTPPARA=\"URL\",\"%s\"", oldUrl);
            sendAT(cmd, 500);
            sendAT("AT+HTTPPARA=\"USERDATA\",\"X-HTTP-Method-Override: DELETE\"", 500);
            SerialAT.println("AT+HTTPACTION=1");
            delay(2000);

            sendAT("AT+HTTPTERM", 200);

            // D. Reboot lại STM32 để khởi động lại chạy ID mới
            NVIC_SystemReset();
            return true;
          }
        }
      }

      // TRƯỜNG HỢP 3: Lấy Blynk Token mới nếu status == "new"
      if (body.indexOf("\"status\":\"new\"") != -1 || body.indexOf("\"status\": \"new\"") != -1) {
        int tokenIdx = body.indexOf("\"token\":");
        if (tokenIdx != -1) {
          int startQuote = body.indexOf('"', tokenIdx + 8);
          int endQuote = body.indexOf('"', startQuote + 1);
          if (startQuote != -1 && endQuote != -1) {
            String tokenStr = body.substring(startQuote + 1, endQuote);
            strlcpy(blynk_auth, tokenStr.c_str(), sizeof(blynk_auth));

            // Lưu cả blynk_auth và myID hiện tại vào Flash
            saveToFlash(blynk_auth, myID);

            sendAT("AT+HTTPTERM", 200);
            updateStatus();
            return true;
          }
        }
      } else {
        sendAT("AT+HTTPTERM", 200);
        return true;
      }
    }
  }

  sendAT("AT+HTTPTERM", 200);
  return false;
}

// ====== HÀM LƯU BLYNK_AUTH VÀ MYID VÀO FLASH ======
void saveToFlash(const char *auth, const char *id) {
  HAL_FLASH_Unlock();

  // Xóa trang Flash trước khi ghi mới
  FLASH_EraseInitTypeDef EraseInitStruct;
  uint32_t PageError;
  EraseInitStruct.TypeErase = FLASH_TYPEERASE_PAGES;
  EraseInitStruct.PageAddress = FLASH_STORAGE_ADDR;
  EraseInitStruct.NbPages = 1;
  HAL_FLASHEx_Erase(&EraseInitStruct, &PageError);

  // 1. Ghi blynk_auth vào FLASH_AUTH_ADDR
  uint32_t addr = FLASH_AUTH_ADDR;
  int len = strlen(auth);
  for (int i = 0; i <= len; i += 2) {
    uint16_t data = (uint8_t)auth[i];
    if (i + 1 <= len) {
      data |= ((uint16_t)(uint8_t)auth[i + 1]) << 8;
    } else {
      data |= 0x0000;
    }
    HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD, addr, data);
    addr += 2;
  }

  // 2. Ghi myID vào FLASH_ID_ADDR
  addr = FLASH_ID_ADDR;
  len = strlen(id);
  for (int i = 0; i <= len; i += 2) {
    uint16_t data = (uint8_t)id[i];
    if (i + 1 <= len) {
      data |= ((uint16_t)(uint8_t)id[i + 1]) << 8;
    } else {
      data |= 0x0000;
    }
    HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD, addr, data);
    addr += 2;
  }

  HAL_FLASH_Lock();
}

// ====== HÀM ĐỌC CHUỖI TỪ ĐỊA CHỈ BẤT KỲ ======
static void readStringFromAddr(uint32_t addr, char *buf, int maxLen) {
  for (int i = 0; i < maxLen - 1; i++) {
    uint8_t val = *(__IO uint8_t *)(addr + i);
    if (val == 0x00 || val == 0xFF) {
      buf[i] = '\0';
      return;
    }
    buf[i] = (char)val;
  }
  buf[maxLen - 1] = '\0';
}

// ====== HÀM ĐỌC BLYNK_AUTH VÀ MYID TỪ FLASH ======
void readFromFlash(char *auth, int authLen, char *id, int idLen) {
  readStringFromAddr(FLASH_AUTH_ADDR, auth, authLen);

  char tempID[32] = "";
  readStringFromAddr(FLASH_ID_ADDR, tempID, sizeof(tempID));

  // Nếu Flash đã có lưu myID thì mới ghi đè vào biến myID, ngược lại giữ "device_default"
  if (strlen(tempID) > 0) {
    strlcpy(id, tempID, idLen);
  } else {
    strlcpy(id, DEFAULT_ID, idLen);
  }
}