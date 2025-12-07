#include "config.h"
#include "certificates.h"
#include <PromLokiTransport.h>
#include <PrometheusArduino.h>
#include <PioDotEnv.h>
#include <BLEDevice.h>
#include <BLEScan.h>
#include <BLEUtils.h>
#include <BLEAdvertisedDevice.h>

PromLokiTransport transport;
PromClient client(transport);

// Create a write request
WriteRequest req(2, 1024);

// Define TimeSeries
TimeSeries ts_temperature(5, "switchbot_temperature_celsius", "{job=\"home-monitor\",device=\"switchbot-hub2\"}");
TimeSeries ts_humidity(5, "switchbot_humidity_percent", "{job=\"home-monitor\",device=\"switchbot-hub2\"}");

// BLE scan variables
BLEScan *pBLEScan;
String switchbot_target_addr = DEF_TO_STR(SWITCHBOT_BLE_ADDR);
const unsigned long BLE_SCAN_DURATION = 5;  // 5 seconds
const unsigned long BLE_SCAN_INTERVAL = 30; // 30 seconds

int sampleCount = 0;

// BLE callback class for SwitchBot Hub2
class SwitchBotAdvertiseCallback : public BLEAdvertisedDeviceCallbacks
{
private:
  uint64_t sequenceNumber = 0;

public:
  void onResult(BLEAdvertisedDevice advertisedDevice)
  {
    String addr = advertisedDevice.getAddress().toString();
    addr.toLowerCase();

    // Target address filtering
    if (switchbot_target_addr.length() > 0 && !addr.equals(switchbot_target_addr))
    {
      return;
    }

    // Check required data availability
    if (advertisedDevice.haveServiceUUID() || !advertisedDevice.haveServiceData() ||
        !advertisedDevice.haveManufacturerData())
    {
      Serial.printf("Missing required data for device: %s\n", addr.c_str());
      return;
    }

    String serviceDataStr = advertisedDevice.getServiceData();
    String manufacturerDataStr = advertisedDevice.getManufacturerData();
    size_t serviceDataSize = serviceDataStr.length();
    size_t manufacturerDataSize = manufacturerDataStr.length();
    const char *serviceData = serviceDataStr.c_str();
    const char *manufacturerData = manufacturerDataStr.c_str();

    // Serial.printf("Found Target Device: %s\n", addr.c_str());
    // Serial.printf("Service Data Size: %d, Manufacturer Data Size: %d\n", serviceDataSize, manufacturerDataSize);

    // Check data sizes
    if (serviceDataSize != 2 || manufacturerDataSize != 19)
    {
      Serial.printf("Insufficient data size: service=%d, manufacturer=%d\n", serviceDataSize, manufacturerDataSize);
      return;
    }

    // Check vendor id (SwitchBot vendor ID: 0x0969)
    if (manufacturerData[0] != 0x69 || manufacturerData[1] != 0x09)
    {
      Serial.printf("Wrong vendor ID: %02x%02x (expected 6909)\n",
                    (uint8_t)manufacturerData[0], (uint8_t)manufacturerData[1]);
      return;
    }

    // Parse data based on SwitchBot protocol
    bool isTemperatureAboveFreezing = manufacturerData[16] & 0b10000000;
    float temperature = (manufacturerData[15] & 0b00001111) / 10.0 + (manufacturerData[16] & 0b01111111);
    int8_t humidity = manufacturerData[17] & 0b01111111;

    if (!isTemperatureAboveFreezing)
    {
      temperature = -temperature;
    }

    Serial.printf("#%lld [%s]\n", ++this->sequenceNumber, addr.c_str());
    Serial.printf("  RSSI:        %d dBm\n", advertisedDevice.getRSSI());
    Serial.printf("  temperature: %.1f °C\n", temperature);
    Serial.printf("  humidity:    %d %%\n", humidity);

    // Record samples
    unsigned long currentTime = millis();
    int64_t timestamp = transport.getTimeMillis();

    if (!ts_temperature.addSample(timestamp, temperature))
    {
      Serial.println(ts_temperature.errmsg);
    }

    if (!ts_humidity.addSample(timestamp, humidity))
    {
      Serial.println(ts_humidity.errmsg);
    }

    sampleCount++;

    Serial.printf("SwitchBot Data Updated - Temp: %.1f°C, Humidity: %d%%\n",
                  temperature, humidity);
  }
};

void setup()
{
  Serial.begin(115200);

  // Wait 5s for serial connection or continue without it
  uint8_t serialTimeout = 0;
  while (!Serial && serialTimeout < 50)
  {
    delay(100);
    serialTimeout++;
  }

  Serial.println("Starting");
  Serial.printf("Free Mem Before Setup: %d\n", ESP.getFreeHeap());

  // Configure and start the transport layer
  transport.setUseTls(true);
  Serial.printf("WiFi Connection: %s\n", DEF_TO_STR(WIFI_SSID));
  transport.setCerts(grafanaCert, strlen(grafanaCert));
  transport.setWifiSsid(DEF_TO_STR(WIFI_SSID));
  transport.setWifiPass(DEF_TO_STR(WIFI_PASSWORD));
  // transport.setDebug(Serial);
  if (!transport.begin())
  {
    Serial.println(transport.errmsg);
    while (true)
    {
    };
  }

  // Configure the client
  client.setUrl(DEF_TO_STR(GC_URL));
  client.setPath((char *)GC_PATH);
  client.setPort(GC_PORT);
  client.setUser(DEF_TO_STR(GC_USER));
  client.setPass(DEF_TO_STR(GC_PASS));
  // client.setDebug(Serial);
  if (!client.begin())
  {
    Serial.println(client.errmsg);
    while (true)
    {
    };
  }

  // Add our TimeSeries to the WriteRequest
  req.addTimeSeries(ts_temperature);
  req.addTimeSeries(ts_humidity);
  // req.setDebug(Serial);

  // Initialize BLE
  Serial.println("BLE Initialization");
  BLEDevice::init("");
  pBLEScan = BLEDevice::getScan();
  pBLEScan->setAdvertisedDeviceCallbacks(new SwitchBotAdvertiseCallback());
  pBLEScan->setActiveScan(true);
  pBLEScan->setInterval(300);
  pBLEScan->setWindow(300);

  Serial.printf("Free Mem After Setup: %d\n", ESP.getFreeHeap());
}

void loop()
{
  // Perform BLE scan periodically
  Serial.println("Starting BLE scan...");
  pBLEScan->start(BLE_SCAN_DURATION, false); // Scan for 5 seconds
  pBLEScan->clearResults();
  Serial.println("BLE scan completed");

  if (sampleCount >= 4)
  {
    Serial.println("Sending data to Grafana Cloud...");
    sampleCount = 0;
    PromClient::SendResult res = client.send(req);
    if (!res == PromClient::SendResult::SUCCESS)
    {
      Serial.println(client.errmsg);
    }
    else
    {
      Serial.println("Data sent.");
    }
    ts_temperature.resetSamples();
    ts_humidity.resetSamples();
  }

  delay((BLE_SCAN_INTERVAL - BLE_SCAN_DURATION) * 1000);
}
