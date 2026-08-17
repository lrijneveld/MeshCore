#include "SerialEthernetInterface.h"
#include <SPI.h>

// Dedicated SPI bus for the W5100S on the WisBlock IO slot. Must be separate from
// the default `SPI`, which the LoRa radio remaps onto the SX1262 pins.
static SPIClass eth_spi(ETH_SPI_PERIPH, ETH_SPI_MISO, ETH_SPI_SCK, ETH_SPI_MOSI);

// DHCP leases are renewed roughly every 30s via Ethernet.maintain()
#define ETH_MAINTAIN_INTERVAL  30000
// Re-emit link/IP status this often so a serial terminal attached at any moment sees it
#define ETH_STATUS_INTERVAL    5000
// Retry DHCP this often while link is up but no address has been acquired
#define ETH_DHCP_RETRY_INTERVAL  20000

void SerialEthernetInterface::getMacAddress(uint8_t mac[6]) {
  // derive a stable, locally-administered MAC from the nRF52 factory device id
  uint32_t id0 = NRF_FICR->DEVICEID[0];
  uint32_t id1 = NRF_FICR->DEVICEID[1];
  mac[0] = 0x02;                       // locally administered, unicast
  mac[1] = (uint8_t)(id1 >> 8);
  mac[2] = (uint8_t)(id1);
  mac[3] = (uint8_t)(id0 >> 16);
  mac[4] = (uint8_t)(id0 >> 8);
  mac[5] = (uint8_t)(id0);
}

void SerialEthernetInterface::begin(int port) {
  // power up the module (the WisBlock 3V3_S rail is gated off by default)
  pinMode(ETH_POWER_PIN, OUTPUT);
  digitalWrite(ETH_POWER_PIN, HIGH);
  delay(100);

  // pulse the W5100S reset line
  pinMode(ETH_RESET_PIN, OUTPUT);
  digitalWrite(ETH_RESET_PIN, LOW);
  delay(50);
  digitalWrite(ETH_RESET_PIN, HIGH);
  delay(50);

  // Use our dedicated IO-slot SPI bus (NOT the default `SPI`, which the radio owns).
  // NOTE: the RAK13800-W5100S lib only implements the (SPIClass&, cs) overload of
  // init(); the single-arg init(cs) is declared but never defined.
  eth_spi.begin();
  Ethernet.init(eth_spi, ETH_CS_PIN);

  getMacAddress(_mac);
  ETH_DEBUG_PRINTLN("MAC %02X:%02X:%02X:%02X:%02X:%02X",
                    _mac[0], _mac[1], _mac[2], _mac[3], _mac[4], _mac[5]);

#ifdef ETH_STATIC_IP
  // Static: NEVER start the DHCP client, or it would later overwrite the static IP
  // (via Ethernet.maintain()). Just apply the static config, retrying until the chip
  // has initialized (the lib's static begin() bails early if W5100.init() isn't ready).
  for (int i = 0; i < 25 && Ethernet.localIP() == IPAddress(0, 0, 0, 0); i++) {
    configureNetwork();
    if (Ethernet.localIP() != IPAddress(0, 0, 0, 0)) break;
    delay(200);
  }
#else
  // DHCP: force the W5100S to initialize (a fast-fail DHCP call just runs W5100.init(),
  // which is idempotent), wait for the PHY to link up (so we don't request a lease
  // before auto-negotiation / the switch port is ready), then request the lease.
  Ethernet.begin(_mac, 1000, 1000);
  ETH_DEBUG_PRINTLN("waiting for link...");
  unsigned long t0 = millis();
  while (Ethernet.linkStatus() != LinkON && (millis() - t0) < 12000) {
    delay(200);
  }
  configureNetwork();
#endif
  _last_dhcp_retry = millis();

  logStatus();

  if (server) delete server;
  server = new EthernetServer(port);
  server->begin();
  ETH_DEBUG_PRINTLN("TCP server listening on port %d", port);
}

// (Re)applies the network configuration. For static builds this writes the IP to
// the chip; for DHCP it requests a lease. Safe to call repeatedly (used for retries).
void SerialEthernetInterface::configureNetwork() {
#ifdef ETH_STATIC_IP
  IPAddress ip, gateway, subnet, dns;
  ip.fromString(ETH_STATIC_IP);
  gateway.fromString(ETH_GATEWAY);
  subnet.fromString(ETH_NETMASK);
  dns.fromString(ETH_DNS);
  Ethernet.begin(_mac, ip, dns, gateway, subnet);
  ETH_DEBUG_PRINTLN("applied static IP %s", ETH_STATIC_IP);
#else
  ETH_DEBUG_PRINTLN("requesting DHCP lease...");
  if (Ethernet.begin(_mac, 15000) == 0) {
    ETH_DEBUG_PRINTLN("DHCP failed (will retry while link is up)");
  }
#endif
}

// Prints chip-detection, cable-link and IP status. Also reprinted periodically
// from checkRecvFrame() so a serial terminal attached at any time (after the
// USB CDC re-enumerates on reset) still sees the current state.
void SerialEthernetInterface::logStatus() {
  switch (Ethernet.hardwareStatus()) {
    case EthernetNoHardware:
      ETH_DEBUG_PRINTLN("W5100S NOT detected on SPI (check CS=%d / IO slot / power)", ETH_CS_PIN);
      break;
    case EthernetW5100S:
      ETH_DEBUG_PRINTLN("W5100S detected"); break;
    default:
      ETH_DEBUG_PRINTLN("Ethernet chip detected (type=%d)", (int)Ethernet.hardwareStatus());
  }
  if (Ethernet.linkStatus() == LinkOFF) {
    ETH_DEBUG_PRINTLN("Link DOWN (no cable / no PoE link)");
  } else if (Ethernet.linkStatus() == LinkON) {
    ETH_DEBUG_PRINTLN("Link UP");
  }
  IPAddress ip = Ethernet.localIP();
  IPAddress gw = Ethernet.gatewayIP();
  IPAddress sn = Ethernet.subnetMask();
  ETH_DEBUG_PRINTLN("IP %d.%d.%d.%d  GW %d.%d.%d.%d  MASK %d.%d.%d.%d",
                    ip[0], ip[1], ip[2], ip[3], gw[0], gw[1], gw[2], gw[3],
                    sn[0], sn[1], sn[2], sn[3]);
}

// ---------- public methods
void SerialEthernetInterface::enable() {
  if (_isEnabled) return;

  _isEnabled = true;
  clearBuffers();
}

void SerialEthernetInterface::disable() {
  _isEnabled = false;
}

size_t SerialEthernetInterface::writeFrame(const uint8_t src[], size_t len) {
  if (len > MAX_FRAME_SIZE) {
    ETH_DEBUG_PRINTLN("writeFrame(), frame too big, len=%d", len);
    return 0;
  }

  if (deviceConnected && len > 0) {
    if (send_queue_len >= FRAME_QUEUE_SIZE) {
      ETH_DEBUG_PRINTLN("writeFrame(), send_queue is full!");
      return 0;
    }

    send_queue[send_queue_len].len = len;  // add to send queue
    memcpy(send_queue[send_queue_len].buf, src, len);
    send_queue_len++;

    return len;
  }
  return 0;
}

bool SerialEthernetInterface::isWriteBusy() const {
  return false;
}

bool SerialEthernetInterface::hasReceivedFrameHeader() {
  return received_frame_header.type != 0 && received_frame_header.length != 0;
}

void SerialEthernetInterface::resetReceivedFrameHeader() {
  received_frame_header.type = 0;
  received_frame_header.length = 0;
}

size_t SerialEthernetInterface::checkRecvFrame(uint8_t dest[]) {
  if (server == NULL) return 0;

#ifndef ETH_STATIC_IP
  // renew the DHCP lease periodically (only meaningful for DHCP builds; must not
  // run for static, or the DHCP client would take over and replace the static IP)
  if (millis() - _last_maintain > ETH_MAINTAIN_INTERVAL) {
    Ethernet.maintain();
    _last_maintain = millis();
  }
#endif

  // If link is up but we still have no address, re-apply config. Handles late
  // link-up, a static IP that didn't take because the chip wasn't ready at boot,
  // and managed switches that block the port (STP) for ~30s after link-up.
  if (Ethernet.localIP() == IPAddress(0, 0, 0, 0)
      && Ethernet.linkStatus() == LinkON
      && (millis() - _last_dhcp_retry) > ETH_DHCP_RETRY_INTERVAL) {
    ETH_DEBUG_PRINTLN("no address yet, re-applying network config...");
    configureNetwork();
    _last_dhcp_retry = millis();
  }

#if ETH_DEBUG_LOGGING
  // reprint status periodically so it's visible regardless of when you connect the terminal
  if (millis() - _last_status > ETH_STATUS_INTERVAL) {
    logStatus();
    _last_status = millis();
  }
#endif

  // accept() returns each newly-connected client exactly once
  EthernetClient newClient = server->accept();
  if (newClient) {

    // disconnect existing client
    deviceConnected = false;
    client.stop();

    // switch active connection to new client
    client = newClient;

    // forget received frame header
    resetReceivedFrameHeader();

  }

  if (client.connected()) {
    if (!deviceConnected) {
      ETH_DEBUG_PRINTLN("Got connection");
      deviceConnected = true;
    }
  } else {
    if (deviceConnected) {
      deviceConnected = false;
      ETH_DEBUG_PRINTLN("Disconnected");
    }
  }

  if (deviceConnected) {
    if (send_queue_len > 0) {   // first, check send queue

      _last_write = millis();
      int len = send_queue[0].len;

      uint8_t pkt[3+len]; // use same header as serial interface so client can delimit frames
      pkt[0] = '>';
      pkt[1] = (len & 0xFF);  // LSB
      pkt[2] = (len >> 8);    // MSB
      memcpy(&pkt[3], send_queue[0].buf, send_queue[0].len);
      client.write(pkt, 3 + len);
      send_queue_len--;
      for (int i = 0; i < send_queue_len; i++) {   // delete top item from queue
        send_queue[i] = send_queue[i + 1];
      }
    } else {

      // check if we are waiting for a frame header
      if(!hasReceivedFrameHeader()){

        // make sure we have received enough bytes for a frame header
        // 3 bytes frame header = (1 byte frame type) + (2 bytes frame length as unsigned 16-bit little endian)
        int frame_header_length = 3;
        if(client.available() >= frame_header_length){

          // read frame header
          client.readBytes(&received_frame_header.type, 1);
          client.readBytes((uint8_t*)&received_frame_header.length, 2);

        }

      }

      // check if we have received a frame header
      if(hasReceivedFrameHeader()){

        // make sure we have received enough bytes for the required frame length
        int available = client.available();
        int frame_type = received_frame_header.type;
        int frame_length = received_frame_header.length;
        if(frame_length > available){
          ETH_DEBUG_PRINTLN("Waiting for %d more bytes", frame_length - available);
          return 0;
        }

        // skip frames that are larger than MAX_FRAME_SIZE
        if(frame_length > MAX_FRAME_SIZE){
          ETH_DEBUG_PRINTLN("Skipping frame: length=%d is larger than MAX_FRAME_SIZE=%d", frame_length, MAX_FRAME_SIZE);
          while(frame_length > 0){
            uint8_t skip[1];
            int skipped = client.read(skip, 1);
            frame_length -= skipped;
          }
          resetReceivedFrameHeader();
          return 0;
        }

        // skip frames that are not expected type
        // '<' is 0x3c which indicates a frame sent from app to radio
        if(frame_type != '<'){
          ETH_DEBUG_PRINTLN("Skipping frame: type=0x%x is unexpected", frame_type);
          while(frame_length > 0){
            uint8_t skip[1];
            int skipped = client.read(skip, 1);
            frame_length -= skipped;
          }
          resetReceivedFrameHeader();
          return 0;
        }

        // read frame data to provided buffer
        client.readBytes(dest, frame_length);

        // ready for next frame
        resetReceivedFrameHeader();
        return frame_length;

      }

    }
  }

  return 0;
}

bool SerialEthernetInterface::isConnected() const {
  return deviceConnected;
}
