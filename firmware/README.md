# Firmware da ESP32 (`firmware/`)

Firmware do cofre: recebe os pacotes do driver pela serial, autentica a sessão, guarda as credenciais cifradas na NVS e sinaliza o estado pelo LED. O protocolo está em [`common/README.md`](../common/README.md).

## Compilação e gravação

Da raiz do projeto, com o [PlatformIO](https://platformio.org/) instalado:

```bash
make fw_build    # compila
make fw_upload   # grava na placa conectada
```

O segredo do handshake fica em `include/vault_secret.h`, que não vai para o git. Copie `include/vault_secret.example.h` para esse nome e troque o valor. Sem ele, o build usa o segredo de exemplo e mostra um aviso.

## Módulos

| Arquivo | Função |
| :--- | :--- |
| `src/main.cpp` | `setup()` e `loop()`: inicia a cifra, a sessão e o LED, e roda o parser e o LED a cada volta. |
| `src/serial_controller.cpp` | Parser de pacotes (sincroniza no `VAULT_MAGIC`, confere o CRC) e despacho dos comandos. |
| `vault_auth` | Handshake por desafio e resposta com HMAC-SHA256. |
| `vault_crypto` | Cifra e decifra as credenciais com a chave AES guardada na NVS. |
| `vault_storage` | Slots na NVS, sempre com o blob cifrado. |
| `vault_led` | Padrões do LED por estado. |

Os headers (`.h`) ficam em `include/` e as implementações (`.cpp`) em `src/`.

## Sinalização por LED

O LED desta placa fica no GPIO 25 e o da outra placa no `LED_BUILTIN` (GPIO 2). Os dois recebem sempre o mesmo valor, então o padrão é o mesmo nas duas placas.

| Estado | Padrão | Quando |
| :--- | :--- | :--- |
| Desconectado | Pisca lento: 1 s aceso, 1 s apagado | Ao ligar, e sempre que não há sessão autenticada. |
| Autenticado | Aceso fixo | Depois de um handshake aceito. |
| Operação em andamento | Pisca rápido (100 ms) por 400 ms | Ao receber `WRITE`, `READ`, `DELETE` ou `CLEAR` autenticado. |
| Erro | 3 piscadas rápidas e volta ao estado anterior | Qualquer resposta com status diferente de `VAULT_OK` (checksum, autenticação, slot inválido, slot vazio etc.). |

O erro tem prioridade sobre a operação, e a operação sobre o estado de sessão. O tempo mínimo de 400 ms da operação existe porque a NVS responde em poucos milissegundos e, sem ele, o pisca rápido não seria visível.

Nada usa `delay()`: `vault_led_update()` roda no `loop()` e decide o nível do LED pelo `millis()`, então o LED não atrasa a resposta aos pacotes.
