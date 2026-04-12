#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>

// MAC addresses
uint8_t HUB_MAC[]   = {0xE8, 0x6B, 0xEA, 0xFC, 0xC3, 0xE0};
uint8_t SPOKE_MAC[] = {0xE8, 0x6B, 0xEA, 0xFC, 0xC1, 0x98};

typedef struct {
  char msg[16];
} Packet;

esp_now_peer_info_t peer;

void onSent(const uint8_t *mac, esp_now_send_status_t status) {
  Serial.printf("Send to %02X:%02X:%02X:%02X:%02X:%02X — %s\n",
    mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
    status == ESP_NOW_SEND_SUCCESS ? "OK" : "FAILED");
}

void onReceive(const uint8_t *mac, const uint8_t *data, int len) {
  Packet pkt;
  memcpy(&pkt, data, sizeof(pkt));
  Serial.printf("Received '%s' from %02X:%02X:%02X:%02X:%02X:%02X\n",
    pkt.msg, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

#ifndef IS_HUB
  // Spoke: reply with pong
  Packet reply;
  strncpy(reply.msg, "PONG", sizeof(reply.msg));
  esp_now_send(HUB_MAC, (uint8_t *)&reply, sizeof(reply));
#endif
}

void setup() {
  Serial.begin(115200);
  delay(1000);

  WiFi.mode(WIFI_STA);
  Serial.printf("MAC: %s\n", WiFi.macAddress().c_str());

#ifdef IS_HUB
  Serial.println("Role: HUB");
#else
  Serial.println("Role: SPOKE");
#endif

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init FAILED");
    return;
  }

  esp_now_register_send_cb(onSent);
  esp_now_register_recv_cb(onReceive);

  // Register peer
  memset(&peer, 0, sizeof(peer));
#ifdef IS_HUB
  memcpy(peer.peer_addr, SPOKE_MAC, 6);
#else
  memcpy(peer.peer_addr, HUB_MAC, 6);
#endif
  peer.channel = 0;
  peer.encrypt = false;
  if (esp_now_add_peer(&peer) != ESP_OK) {
    Serial.println("Add peer FAILED");
    return;
  }

  Serial.println("ESP-NOW ready");
}

void loop() {
#ifdef IS_HUB
  // Hub sends ping every 2 seconds
  Packet pkt;
  strncpy(pkt.msg, "PING", sizeof(pkt.msg));
  esp_now_send(SPOKE_MAC, (uint8_t *)&pkt, sizeof(pkt));
  delay(2000);
#else
  delay(100);
#endif
}
