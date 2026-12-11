#ifndef VAULT_LED_H
#define VAULT_LED_H

// Sinalizacao por LED (issue #13).
//
// Os dois LEDs (GPIO 25 desta placa e LED_BUILTIN/GPIO 2 da outra) recebem
// sempre o mesmo valor, entao o padrao aparece igual nas duas placas.
//
// Padroes:
//   desconectado (sem sessao) : pisca lento, 1 s aceso e 1 s apagado
//   autenticado               : aceso fixo
//   operacao em andamento     : pisca rapido (100 ms) por VAULT_LED_BUSY_MS
//   erro                      : 3 piscadas rapidas e volta ao estado anterior
//
// Nada aqui usa delay(): vault_led_update() roda no loop() e decide o nivel do
// LED pelo millis(), sem atrasar o parser da serial.

// Quanto tempo o pisca rapido fica visivel depois de uma operacao. As
// operacoes na NVS levam poucos milissegundos, entao sem esse tempo minimo o
// padrao nao seria percebido.
#define VAULT_LED_BUSY_MS 400

// Configura os pinos e comeca no padrao "desconectado".
void vault_led_init();

// Chamar a cada volta do loop(): aplica o padrao do estado atual.
void vault_led_update();

// Sessao autenticada (aceso fixo) ou nao (pisca lento).
void vault_led_set_authenticated(bool authenticated);

// Inicio de uma operacao (gravar, ler, remover, limpar): pisca rapido.
void vault_led_operation();

// Falha (checksum, autenticacao, slot vazio etc.): 3 piscadas rapidas.
void vault_led_error();

#endif
