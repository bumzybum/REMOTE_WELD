#define TX2_SIM A2
#define RX2_SIM A3
// SDA = PB7, SLC = PB6

#define VSET V0
#define VMAX V1
#define V_DAC_MAX V2

#define BLYNK_TEMPLATE_ID "T"
#define BLYNK_TEMPLATE_NAME "C"
#define FLASH_STORAGE_ADDR 0x0800FC00

// ====== Chọn modem ======
#define TINY_GSM_MODEM_SIM7600  // dùng cho A7680C
#define TINY_GSM_RX_BUFFER 1024

#include <TinyGsmClient.h>
#include <BlynkSimpleTinyGSM.h>
#include <Adafruit_MCP4725.h>
#include <IWatchdog.h>
#include <stm32f1xx_hal.h>  // Thư viện HAL cho STM32F1

// Khai báo hàm trước để tránh lỗi biên dịch
void saveToFlash(const char *buf);
void readFromFlash(char *buf, int maxLen);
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

const char server[] = "remote-f229c-default-rtdb.asia-southeast1.firebasedatabase.app";
const char myID[] = "nguyendinhthin";
const char apn[] = "v-internet";
const char user[] = "";
const char pass[] = "";

void setup() {
  Wire.begin();
  dac.begin(0x60);  // thin
  SerialAT.begin(115200);
  delay(1000);
  readFromFlash(blynk_auth, sizeof(blynk_auth));
  delay(100);
  IWatchdog.begin(50000000);
  delay(10000);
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

// Hàm đồng bộ đã được tối ưu bỏ ArduinoJson
bool syncBlynkConfigFromFirebase() {
  sendAT("AT+HTTPTERM", 200);
  delay(100);

  char cmd[210];
  snprintf(cmd, sizeof(cmd), "AT+CGDCONT=1,\"IP\",\"%s\"", apn);
  sendAT(cmd, 500);
  delay(100);

  sendAT("AT+CGACT=1,1", 2000);
  delay(100);

  sendAT("AT+SAPBR=3,1,\"CONTYPE\",\"GPRS\"", 500);

  snprintf(cmd, sizeof(cmd), "AT+SAPBR=3,1,\"APN\",\"%s\"", apn);
  sendAT(cmd, 500);

  sendAT("AT+SAPBR=1,1", 3000);
  delay(500);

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

      // Xử lý chuỗi JSON thủ công để tiết kiệm Flash
      if (body.indexOf("\"status\":\"new\"") != -1 || body.indexOf("\"status\": \"new\"") != -1) {
        int tokenIdx = body.indexOf("\"token\":");
        if (tokenIdx != -1) {
          int startQuote = body.indexOf('"', tokenIdx + 8);
          int endQuote = body.indexOf('"', startQuote + 1);
          if (startQuote != -1 && endQuote != -1) {
            String tokenStr = body.substring(startQuote + 1, endQuote);
            strlcpy(blynk_auth, tokenStr.c_str(), sizeof(blynk_auth));
            saveToFlash(blynk_auth);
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

// Hàm ghi chuỗi vào Flash
void saveToFlash(const char *buf) {
  HAL_FLASH_Unlock();

  FLASH_EraseInitTypeDef EraseInitStruct;
  uint32_t PageError;
  EraseInitStruct.TypeErase = FLASH_TYPEERASE_PAGES;
  EraseInitStruct.PageAddress = FLASH_STORAGE_ADDR;
  EraseInitStruct.NbPages = 1;
  HAL_FLASHEx_Erase(&EraseInitStruct, &PageError);

  uint32_t addr = FLASH_STORAGE_ADDR;
  int len = strlen(buf);
  for (int i = 0; i <= len; i += 2) {
    uint16_t data = (uint8_t)buf[i];
    if (i + 1 <= len) {
      data |= ((uint16_t)(uint8_t)buf[i + 1]) << 8;
    } else {
      data |= 0x0000;
    }
    HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD, addr, data);
    addr += 2;
  }

  HAL_FLASH_Lock();
}

// Hàm đọc chuỗi từ Flash
void readFromFlash(char *buf, int maxLen) {
  uint32_t addr = FLASH_STORAGE_ADDR;
  for (int i = 0; i < maxLen - 1; i++) {
    uint8_t val = *(__IO uint8_t *)addr;

    if (val == 0x00 || val == 0xFF) {
      buf[i] = '\0';
      return;
    }
    buf[i] = (char)val;
    addr++;
  }
  buf[maxLen - 1] = '\0';
}
/*#define TX2_SIM A2
#define RX2_SIM A3
// SDA = PB7, SLC = PB6

#define VSET V0
#define VMAX V1
#define V_DAC_MAX V2
//#define V_TEST V3

#define BLYNK_TEMPLATE_ID "T"
#define BLYNK_TEMPLATE_NAME "C"
#define FLASH_STORAGE_ADDR 0x0800FC00

// ====== Chọn modem ======
#define TINY_GSM_MODEM_SIM7600  // dùng cho A7680C
#define TINY_GSM_RX_BUFFER 1024

#include <TinyGsmClient.h>
#include <BlynkSimpleTinyGSM.h>
#include <Adafruit_MCP4725.h>
#include <ArduinoJson.h>
#include <IWatchdog.h>
#include <stm32f1xx_hal.h>  // Thu vien HAL cho STM32F1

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
const char server[] = "remote-f229c-default-rtdb.asia-southeast1.firebasedatabase.app";

const char myID[] = "nguyendinhthin";
const char apn[] = "v-internet";
const char user[] = "";
const char pass[] = "";

// const char myID[] = "vubaduong";
// const char apn[] = "m3-world";
// const char user[] = "mms";
// const char pass[] = "mms";

void setup() {
  Wire.begin();
  //dac.begin(0x61);  //duong
  dac.begin(0x60);  //thin
  SerialAT.begin(115200);
  delay(1000);
  readFromFlash(blynk_auth, sizeof(blynk_auth));
  delay(100);
  IWatchdog.begin(50000000);
  delay(10000);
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

//===========================
// BLYNK_WRITE(V_TEST) {
//   Blynk.virtualWrite(V_TEST, blynk_auth);
// }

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
  dtostrf(dat, 0, 2, buf);  // đổi float thành chuỗi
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
  // Xóa sạch buffer UART cũ còn sót
  while (SerialAT.available()) SerialAT.read();
  SerialAT.println(command);
  char res[100];
  byte index = 0;
  res[0] = '\0';
  long start = millis();
  while (millis() - start < timeout) {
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

  while (SerialAT.available()) SerialAT.read();  // Xóa sạch đệm UART
  SerialAT.println("AT+HTTPACTION=1");

  // Bắt phản hồi gửi xong
  String res = "";
  long start = millis();
  while (millis() - start < 6000) {  // Timeout 6s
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

  // 1. Cấu hình APN
  char cmd[210];
  snprintf(cmd, sizeof(cmd), "AT+CGDCONT=1,\"IP\",\"%s\"", apn);
  sendAT(cmd, 500);
  delay(100);

  sendAT("AT+CGACT=1,1", 2000);
  delay(100);

  sendAT("AT+SAPBR=3,1,\"CONTYPE\",\"GPRS\"", 500);

  snprintf(cmd, sizeof(cmd), "AT+SAPBR=3,1,\"APN\",\"%s\"", apn);
  sendAT(cmd, 500);

  sendAT("AT+SAPBR=1,1", 3000);
  delay(500);

  // 2. Khởi tạo HTTP
  sendAT("AT+HTTPINIT", 500);
  delay(100);

  char url[120];
  snprintf(url, sizeof(url), "https://%s/devices/%s.json", server, myID);

  snprintf(cmd, sizeof(cmd), "AT+HTTPPARA=\"URL\",\"%s\"", url);
  sendAT(cmd, 500);
  delay(100);

  // 3. Thực hiện GET (Tăng timeout lên 8000ms cho HTTPS)
  while (SerialAT.available()) SerialAT.read();  // Xóa sạch đệm UART
  SerialAT.println("AT+HTTPACTION=0");

  String actionRes = "";
  long startAction = millis();
  while (millis() - startAction < 8000) {  // Tăng lên 8 giây để chờ Firebase SSL
    if (SerialAT.available()) {
      char c = (char)SerialAT.read();
      actionRes += c;
      // Tìm điểm ngắt khi chứa thông tin +HTTPACTION:
      if (actionRes.indexOf("+HTTPACTION:") != -1 && (c == '\n' || c == '\r')) {
        if (actionRes.length() > actionRes.indexOf("+HTTPACTION:") + 12) break;
      }
    }
  }

  // 4. Kiểm tra mã phản hồi HTTP 200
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

      JsonDocument doc;
      int jsonStart = body.indexOf('{');
      int jsonEnd = body.lastIndexOf('}');

      if (jsonStart != -1 && jsonEnd != -1) {
        DeserializationError error = deserializeJson(doc, body.substring(jsonStart, jsonEnd + 1));

        if (!error) {
          String status = doc["status"] | "";
          if (status == "new") {
            if (doc["token"].is<const char *>()) {
              strlcpy(blynk_auth, doc["token"], sizeof(blynk_auth));
            }
            saveToFlash(blynk_auth);  // Lưu vào Flash chuẩn
            sendAT("AT+HTTPTERM", 200);
            updateStatus();  // Cập nhật trạng thái
            return true;
          } else {
            sendAT("AT+HTTPTERM", 200);
            return true;
          }
        }
      }
    }
  }

  sendAT("AT+HTTPTERM", 200);
  return false;
}

// Hàm ghi chuỗi vào Flash
void saveToFlash(const char *buf) {
  HAL_FLASH_Unlock();  // Mở khóa bộ nhớ Flash

  // 1. Xóa trang Flash trước khi ghi mới (Bắt buộc)
  FLASH_EraseInitTypeDef EraseInitStruct;
  uint32_t PageError;
  EraseInitStruct.TypeErase = FLASH_TYPEERASE_PAGES;
  EraseInitStruct.PageAddress = FLASH_STORAGE_ADDR;
  EraseInitStruct.NbPages = 1;
  HAL_FLASHEx_Erase(&EraseInitStruct, &PageError);

  // 2. Ghi từng byte/half-word (16-bit) vào Flash
  uint32_t addr = FLASH_STORAGE_ADDR;
  int len = strlen(buf);
  for (int i = 0; i <= len; i += 2) {
    uint16_t data = (uint8_t)buf[i];
    if (i + 1 <= len) {
      data |= ((uint16_t)(uint8_t)buf[i + 1]) << 8;
    } else {
      data |= 0x0000;  // Đảm bảo ghi byte 0x00 kết thúc chuỗi
    }
    HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD, addr, data);
    addr += 2;
  }

  HAL_FLASH_Lock();  // Khóa lại Flash sau khi ghi xong
}

// Hàm đọc chuỗi từ Flash
void readFromFlash(char *buf, int maxLen) {
  uint32_t addr = FLASH_STORAGE_ADDR;
  for (int i = 0; i < maxLen - 1; i++) {
    // Đọc trực tiếp byte tại địa chỉ thanh ghi Flash
    uint8_t val = *(__IO uint8_t *)addr;

    // Nếu gặp ký tự kết thúc '\0' (0x00) hoặc Flash chưa ghi (0xFF)
    if (val == 0x00 || val == 0xFF) {
      buf[i] = '\0';
      return;
    }
    buf[i] = (char)val;
    addr++;
  }
  buf[maxLen - 1] = '\0';
}*/