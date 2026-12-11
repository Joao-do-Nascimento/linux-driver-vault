#include "vault_led.h"
#include <Arduino.h>

#define LED_PIN_A 25          // LED desta placa
#define LED_PIN_B LED_BUILTIN // LED da outra placa (GPIO 2)

#define SLOW_HALF_PERIOD_MS 1000 // pisca lento: 2 s por ciclo
#define FAST_HALF_PERIOD_MS 100  // pisca rapido e piscadas de erro
#define ERROR_BLINKS 3

static bool authenticated = false;

// Momento em que cada padrao temporario comecou. 0 = inativo.
static unsigned long busy_since = 0;
static unsigned long error_since = 0;

static bool led_level = false;

// Escreve nos dois pinos. So mexe no GPIO quando o nivel muda.
static void setLed(bool on) {
  if (on == led_level)
    return;
  led_level = on;
  digitalWrite(LED_PIN_A, on ? HIGH : LOW);
  digitalWrite(LED_PIN_B, on ? HIGH : LOW);
}

// Aceso na primeira metade de cada periodo. A subtracao com unsigned long
// continua certa quando o millis() da a volta (~49 dias).
static bool blink_level(unsigned long elapsed, unsigned long half_period) {
  return (elapsed / half_period) % 2 == 0;
}

// millis() pode valer 0 no boot; usar 1 evita confundir com "inativo".
static unsigned long now_nonzero() {
  unsigned long now = millis();
  return now ? now : 1;
}

void vault_led_init() {
  pinMode(LED_PIN_A, OUTPUT);
  pinMode(LED_PIN_B, OUTPUT);
  led_level = true; // forca a primeira escrita
  setLed(false);
}

void vault_led_set_authenticated(bool value) {
  authenticated = value;
}

void vault_led_operation() {
  busy_since = now_nonzero();
}

void vault_led_error() {
  error_since = now_nonzero();
  busy_since = 0; // o erro encerra a operacao
}

void vault_led_update() {
  unsigned long now = millis();

  // Erro tem prioridade: 3 ciclos aceso/apagado e volta ao estado anterior.
  if (error_since) {
    unsigned long elapsed = now - error_since;
    if (elapsed < 2UL * ERROR_BLINKS * FAST_HALF_PERIOD_MS) {
      setLed(blink_level(elapsed, FAST_HALF_PERIOD_MS));
      return;
    }
    error_since = 0;
  }

  if (busy_since) {
    unsigned long elapsed = now - busy_since;
    if (elapsed < VAULT_LED_BUSY_MS) {
      setLed(blink_level(elapsed, FAST_HALF_PERIOD_MS));
      return;
    }
    busy_since = 0;
  }

  if (authenticated)
    setLed(true);
  else
    setLed(blink_level(now, SLOW_HALF_PERIOD_MS));
}
