#pragma once

#include "../BaseSerialInterface.h"
#include <Arduino.h>
#include <RAK13800_W5100S.h>

// Wired Ethernet transport for nRF52 boards fitted with a WIZnet W5100S
// (e.g. RAK13800 on a WisBlock base). Serves the same TCP companion frame
// protocol as the ESP32 SerialWifiInterface, so the phone/adapter connects
// exactly as it would to a WiFi companion, just over a cable.

// RAK13800 control pins on a WisBlock base (override via build flags if wired
// differently). WB_IO2/WB_IO3/WB_SPI_CS come from the board variant.h.
#ifndef ETH_POWER_PIN
  #define ETH_POWER_PIN WB_IO2      // gates the module's 3V3_S rail (active high)
#endif
#ifndef ETH_RESET_PIN
  #define ETH_RESET_PIN WB_IO3      // W5100S reset (active low pulse)
#endif
#ifndef ETH_CS_PIN
  #define ETH_CS_PIN WB_SPI_CS      // SPI chip-select on the IO slot
#endif

// The LoRa radio hijacks the default Arduino `SPI` object (it calls setPins() to
// move it onto the SX1262 pins), so the W5100S needs its OWN SPI peripheral on the
// WisBlock IO-slot pins. NRF_SPIM2 is free on the RAK4631 (default SPI = SPIM3).
#ifndef ETH_SPI_PERIPH
  #define ETH_SPI_PERIPH NRF_SPIM2
#endif
#ifndef ETH_SPI_MISO
  #define ETH_SPI_MISO WB_SPI_MISO  // 29
#endif
#ifndef ETH_SPI_SCK
  #define ETH_SPI_SCK WB_SPI_CLK    // 3
#endif
#ifndef ETH_SPI_MOSI
  #define ETH_SPI_MOSI WB_SPI_MOSI  // 30
#endif

class SerialEthernetInterface : public BaseSerialInterface {
  bool deviceConnected;
  bool _isEnabled;
  unsigned long _last_write;
  unsigned long _last_maintain;
  unsigned long _last_status;
  unsigned long _last_dhcp_retry;
  uint8_t _mac[6];

  EthernetServer* server;
  EthernetClient client;

  struct FrameHeader {
    uint8_t type;
    uint16_t length;
  };

  struct Frame {
    uint8_t len;
    uint8_t buf[MAX_FRAME_SIZE];
  };

  FrameHeader received_frame_header;

  #define FRAME_QUEUE_SIZE  4
  int recv_queue_len;
  Frame recv_queue[FRAME_QUEUE_SIZE];
  int send_queue_len;
  Frame send_queue[FRAME_QUEUE_SIZE];

  void clearBuffers() { recv_queue_len = 0; send_queue_len = 0; }
  void getMacAddress(uint8_t mac[6]);
  void configureNetwork();   // (re)applies static IP or requests a DHCP lease
  void logStatus();          // prints chip / link / IP status (called at boot and periodically)

public:
  SerialEthernetInterface() : server(NULL), client(EthernetClient()) {
    deviceConnected = false;
    _isEnabled = false;
    _last_write = 0;
    _last_maintain = 0;
    _last_status = 0;
    _last_dhcp_retry = 0;
    memset(_mac, 0, sizeof(_mac));
    send_queue_len = recv_queue_len = 0;
    received_frame_header.type = 0;
    received_frame_header.length = 0;
  }

  // brings up the W5100S (power/reset/link) and starts the TCP server on 'port'
  void begin(int port);

  // BaseSerialInterface methods
  void enable() override;
  void disable() override;
  bool isEnabled() const override { return _isEnabled; }

  bool isConnected() const override;
  bool isWriteBusy() const override;

  size_t writeFrame(const uint8_t src[], size_t len) override;
  size_t checkRecvFrame(uint8_t dest[]) override;

  bool hasReceivedFrameHeader();
  void resetReceivedFrameHeader();
};

#if ETH_DEBUG_LOGGING && ARDUINO
  #include <Arduino.h>
  #define ETH_DEBUG_PRINT(F, ...) Serial.printf("ETH: " F, ##__VA_ARGS__)
  #define ETH_DEBUG_PRINTLN(F, ...) Serial.printf("ETH: " F "\n", ##__VA_ARGS__)
#else
  #define ETH_DEBUG_PRINT(...) {}
  #define ETH_DEBUG_PRINTLN(...) {}
#endif
