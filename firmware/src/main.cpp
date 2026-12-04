#include "../common/vault_protocol.h"
#include <Arduino.h>

// put function declarations here:
int myFunction(int, int);

unsigned long int debounce = millis();
unsigned long int ledDebounce = millis();
bool led = 0;
char message[50];
vault_packet vp;

void create_packet(vault_packet *vp) {
  vp->magic = VAULT_MAGIC;
  vp->cmd = 0x01;
  vp->status = 0x01;
  vp->slot = 0x01;
  vp->reserved = 0x01;
  vp->payload_len = 0x01;
  vp->payload[sizeof(struct vault_entry)] = 0x01;
  vp->checksum = 0x01;
}

void setup() {
  Serial.begin(BAUDRATE);
  create_packet(&vp);
  sprintf(message, "Hello World, ESP32! Magic: %ld\n", vp.magic);
  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, LOW);
}

void loop() {

  if (millis() - ledDebounce >= 2000) {
    led = !led;
    digitalWrite(LED_BUILTIN, led ? HIGH : LOW);
    ledDebounce = millis();
  }

  if (millis() - debounce >= 1000) {
    Serial.println(message);
    debounce = millis();
  }
}

// put function definitions here:
int myFunction(int x, int y) {
  return x + y;
}
