#include "config.h"
#include "certificates.h"
#include <PromLokiTransport.h>
#include <PrometheusArduino.h>
#include <PioDotEnv.h>

PromLokiTransport transport;
PromClient client(transport);

// Create a write request for 1 series.
WriteRequest req(1, 1024);

// Define a TimeSeries which can hold up to 5 samples, has a name of `test_20251206`
TimeSeries ts1(5, "test_20251206", "{job=\"home-monitor\",device=\"m5stack-atom\"}");

int sampleCount = 0;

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
  Serial.print("Free Mem Before Setup: ");
  Serial.println(ESP.getFreeHeap());

  // Configure and start the transport layer
  transport.setUseTls(true);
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
  req.addTimeSeries(ts1);
  // req.setDebug(Serial);

  Serial.print("Free Mem After Setup: ");
  Serial.println(ESP.getFreeHeap());
}

void loop()
{
  int64_t time;
  time = transport.getTimeMillis();

  if (!ts1.addSample(time, sampleCount))
  {
    Serial.println(ts1.errmsg);
  }
  sampleCount++;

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
    ts1.resetSamples();
  }

  delay(15 * 1000); // Wait 15 seconds
}
