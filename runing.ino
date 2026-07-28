#define TX2_SIM A2
#define RX2_SIM A3
// SDA = PB7, SLC = PB6

#define VSET V0
#define VMAX V1
#define V_DAC_MAX V2

#define BLYNK_TEMPLATE_ID "TMPL6sijfklafs"
#define BLYNK_TEMPLATE_NAME "CONTROLER_MODE"

// ====== Chọn modem ======
#define TINY_GSM_MODEM_SIM7600  // dùng cho A7680C
#define TINY_GSM_RX_BUFFER 1024

#include <TinyGsmClient.h>
#include <BlynkSimpleTinyGSM.h>
#include <Adafruit_MCP4725.h>
#include <EEPROM.h>
#include <ArduinoJson.h>
#include <IWatchdog.h>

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
char blynk_auth[50];
const char server[] = "remote-f229c-default-rtdb.asia-southeast1.firebasedatabase.app";

String myID = "nguyendinhthin";
const char apn[] = "v-internet";
const char user[] = "";
const char pass[] = "";

// String myID = "vubaduong";
// const char apn[] = "m3-world";
// const char user[] = "mms";
// const char pass[] = "mms";

void setup() {
  Wire.begin();
  //dac.begin(0x61);  //duong
  dac.begin(0x60);  //thin
  SerialAT.begin(115200);
  delay(1000);
  readFromEEPROM(0).toCharArray(blynk_auth, 50);
  IWatchdog.begin(50000000);
  // ĐÃ BỎ LỆNH DELAY 5 GIÂY VÔ ÍCH Ở ĐÂY
  // Chờ module phản hồi lệnh AT cơ bản để chắc chắn module đã thức giấc (tối đa 3 giây)
  long waitSIM = millis();
  while (millis() - waitSIM < 3000) {
    IWatchdog.reload();
    SerialAT.println("AT");
    delay(200);
    if (SerialAT.available()) {
      String r = SerialAT.readString();
      if (r.indexOf("OK") != -1) break;
    }
  }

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
  Blynk.virtualWrite(V, String(dat));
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

bool syncBlynkConfigFromFirebase() {
  sendAT("AT+HTTPTERM", 200);
  delay(50);
  // 1. Thiết lập cấu hình mạng GPRS bằng biến apn động
  sendAT("AT+CGDCONT=1,\"IP\",\"" + String(apn) + "\"", 300);
  delay(100);
  sendAT("AT+CGACT=1,1", 1500);
  delay(100);
  sendAT("AT+SAPBR=3,1,\"CONTYPE\",\"GPRS\"", 300);
  sendAT("AT+SAPBR=3,1,\"APN\",\"" + String(apn) + "\"", 300);

  SerialAT.println("AT+SAPBR=1,1");
  long checkTime = millis();
  String networkResp = "";
  while (millis() - checkTime < 2500) {
    if (SerialAT.available()) {
      char c = (char)SerialAT.read();
      networkResp += c;
      if (networkResp.indexOf("OK") != -1 || networkResp.indexOf("ERROR") != -1) break;
    }
  }
  delay(500);  // Giảm xuống 500ms để giữ IP ổn định ổn dạng nhanh

  sendAT("AT+HTTPINIT", 300);
  delay(100);

  String url = "https://" + String(server) + "/devices/" + String(myID) + ".json";
  sendAT("AT+HTTPPARA=\"URL\",\"" + url + "\"", 300);
  delay(100);

  SerialAT.println("AT+HTTPACTION=0");

  String actionRes = "";
  long startAction = millis();
  while (millis() - startAction < 4000) {  // Đợi tối đa 4 giây để Firebase phản hồi lệnh GET
    if (SerialAT.available()) {
      actionRes += (char)SerialAT.read();
      if (actionRes.indexOf("+HTTPACTION:") != -1 && actionRes.endsWith("\n")) break;
    }
  }

  if (actionRes.indexOf(",200,") != -1) {
    int lastComma = actionRes.lastIndexOf(',');
    int dataLen = actionRes.substring(lastComma + 1).toInt();

    if (dataLen > 0) {
      SerialAT.println("AT+HTTPREAD=0," + String(dataLen));
      String body = "";
      long readStart = millis();
      while (millis() - readStart < 2000) {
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
            if (doc["token"].is<const char*>()) {
              strlcpy(blynk_auth, doc["token"], sizeof(blynk_auth));
            }
            saveToEEPROM(0, blynk_auth);
            sendAT("AT+HTTPTERM", 200);
            updateStatus();  // Cập nhật trạng thái siêu tốc
            return true;
          } else {
            return true;
          }
        }
      }
    }
  }
  sendAT("AT+HTTPTERM", 200);
  return false;
}

void sendAT(String command, int timeout) {
  SerialAT.println(command);
  String res = "";
  long start = millis();
  while (millis() - start < timeout) {
    if (SerialAT.available()) {
      res += (char)SerialAT.read();
      if (res.indexOf("OK") != -1 || res.indexOf("ERROR") != -1) break;
    }
    delay(1);
  }
}

// Hàm cập nhật trạng thái siêu tốc đã loại bỏ hoàn toàn delay cứng
void updateStatus() {
  sendAT("AT+HTTPTERM", 200);
  delay(50);
  sendAT("AT+HTTPINIT", 300);
  delay(100);

  String url = "https://" + String(server) + "/devices/" + String(myID) + ".json";
  SerialAT.println("AT+HTTPPARA=\"URL\",\"" + url + "\"");
  delay(300);

  SerialAT.println("AT+HTTPPARA=\"CONTENT\",\"application/json\"");
  delay(200);
  SerialAT.println("AT+HTTPPARA=\"USERDATA\",\"X-HTTP-Method-Override: PATCH\"");
  delay(200);

  String data = "{\"status\":\"old\"}";
  SerialAT.println("AT+HTTPDATA=" + String(data.length()) + ",3000");
  delay(100);
  SerialAT.print(data);
  delay(300);

  SerialAT.println("AT+HTTPACTION=1");

  // Chủ động bắt phản hồi gửi dữ liệu xong thì thoát ngay lập tức
  long start = millis();
  while (millis() - start < 4000) {
    if (SerialAT.available()) {
      String res = SerialAT.readString();
      if (res.indexOf("+HTTPACTION:") != -1) break;
    }
  }
  sendAT("AT+HTTPTERM", 200);
}

void saveToEEPROM(int diaChi, String noiDung) {
  for (int i = 0; i < noiDung.length(); i++) {
    EEPROM.write(diaChi + i, noiDung[i]);
  }
  EEPROM.write(diaChi + noiDung.length(), '\0');
}

String readFromEEPROM(int diaChi) {
  String ketQua = "";
  char kyTu;
  for (int i = 0; i < 100; i++) {
    kyTu = (char)EEPROM.read(diaChi + i);
    if (kyTu == '\0' || (uint8_t)kyTu == 0xFF) break;
    ketQua += kyTu;
  }
  return ketQua;
}