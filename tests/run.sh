#!/bin/sh
# Roteiro automatico (issue #17): roda dentro da VM do projeto e guarda os logs
# em tests/evidencias/<data>/. Veja tests/README.md.
#
# Uso (na VM, como root): sh /mnt/driver-vault/tests/run.sh
# Antes, no host: make driver_build app_build tests_build
#
# Variaveis: VAULT_ESP_TTY (padrao /dev/ttyUSB0).

set -o pipefail

REPO=/mnt/driver-vault
KO=$REPO/driver/build/hw_vault.ko
CLI=$REPO/app/vault_cli
T=$REPO/tests
ESP=${VAULT_ESP_TTY:-/dev/ttyUSB0}
OUT=$T/evidencias/$(date +%Y-%m-%d)
RESUMO=$OUT/resumo.txt

mkdir -p "$OUT" /tmp
: >"$RESUMO"
dmesg -n 1 # mensagens do kernel so no dmesg, sem misturar com a saida
FALHAS=0

# section <nome> <funcao>: roda a funcao, mostra e grava a saida em <nome>.log.
section() {
  echo
  echo "===== $1"
  if "$2" 2>&1 | tee "$OUT/$1.log"; then
    echo "OK     $1" >>"$RESUMO"
  else
    echo "FALHA  $1" >>"$RESUMO"
    FALHAS=$((FALHAS + 1))
  fi
}

ambiente() {
  echo "kernel: $(uname -r)"
  echo "data: $(date)"
  # O modinfo do BusyBox precisa do modules.dep; strings le direto do .ko.
  strings "$KO" | grep -E '^(vermagic|parm)='
  ls -l "$ESP" 2>&1 || true
}

modulo() {
  rmmod hw_vault 2>/dev/null
  ok=0
  for i in $(seq 1 20); do
    insmod "$KO" port="$ESP" && rmmod hw_vault && ok=$((ok + 1))
  done
  echo "ciclos insmod/rmmod: $ok/20"
  sobra=0
  for f in /dev/hw_vault /sys/class/hw_vault /sys/module/hw_vault; do
    [ -e "$f" ] && echo "sobrou $f" && sobra=1
  done
  [ $sobra -eq 0 ] && echo "nada sobrou em /dev, /sys/class e /sys/module"
  [ $ok -eq 20 ] && [ $sobra -eq 0 ]
}

leitura() {
  "$T/vault_readtest" "$KO"
}

esp() {
  if [ ! -e "$ESP" ]; then
    echo "PULADO: $ESP nao existe (suba a VM com make driver_build_run_usb)"
    return 0
  fi
  insmod "$KO" port="$ESP" || return 1
  "$T/vault_fulltest" "$ESP"
  rc=$?
  rmmod hw_vault
  return $rc
}

# cli <codigo esperado> <trecho esperado na saida> <argumentos...>
# A senha, quando o comando pede, vem de CLI_IN (pelo stdin, sem terminal).
cli() {
  want_rc=$1 want_msg=$2
  shift 2
  printf '%s\n' "${CLI_IN:-}" | $CLI "$@" >/tmp/cli.out 2>&1
  rc=$?
  if [ $rc -eq "$want_rc" ] && grep -q "$want_msg" /tmp/cli.out; then
    echo "[OK ] vault_cli $* -> exit=$rc | $(grep -m1 "$want_msg" /tmp/cli.out)"
  else
    echo "[FALHA] vault_cli $* -> exit=$rc | $(head -1 /tmp/cli.out) (esperado exit=$want_rc e '$want_msg')"
    CLI_FALHAS=$((CLI_FALHAS + 1))
  fi
}

# O app de ponta a ponta: argumentos, gravar, ler, slot ativo, remover, limpar,
# dispositivo ocupado e segredo errado. Precisa da placa.
app() {
  CLI_FALHAS=0
  echo "-- validacao de argumentos (antes de abrir o dispositivo)"
  cli 1 "slot invalido" get 99
  cli 1 "slot invalido" slot 16
  cli 2 "comando desconhecido" comando-errado
  cli 1 "clear --yes" clear
  if [ ! -e "$ESP" ]; then
    echo "PULADO o resto: $ESP nao existe"
    [ $CLI_FALHAS -eq 0 ]
    return
  fi

  insmod "$KO" port="$ESP" || return 1
  echo "-- operacoes"
  cli 0 "Cofre limpo" clear --yes
  CLI_IN=senha-teste cli 0 "gravada no slot 3" set github walancy 3
  cli 0 "senha   : senha-teste" get 3
  cli 1 "slot vazio" get 4
  cli 0 "Slot ativo: 5" slot 5
  CLI_IN=outra-senha cli 0 "gravada no slot ativo" set email walancy
  cli 0 "slot ativo    : 5" status
  cli 0 "slots ocupados: 3 5" status
  cli 0 "senha   : outra-senha" get 5
  cli 0 "removido" rm 5
  cli 1 "slot vazio" rm 5
  cli 0 "Cofre limpo" clear --yes
  cli 0 "nenhum" status

  echo "-- dispositivo ocupado"
  exec 3<>/dev/hw_vault
  cli 1 "ocupado" status
  exec 3>&-

  echo "-- estatisticas (pendente: #6)"
  cli 1 "/proc/hw_vault" stats
  rmmod hw_vault

  echo "-- segredo errado no driver"
  insmod "$KO" port="$ESP" secret=segredo-errado || return 1
  cli 1 "autenticacao recusada" get 3
  rmmod hw_vault
  [ $CLI_FALHAS -eq 0 ]
}

# ESP desconectada: o modulo aponta para uma porta que nao existe, como quando
# a placa sai do USB. O open do /dev/hw_vault falha e o app explica o motivo.
esp_ausente() {
  CLI_FALHAS=0
  insmod "$KO" port=/dev/ttyUSB-ausente || return 1
  cli 1 "porta serial da ESP nao encontrada" status
  rmmod hw_vault
  [ $CLI_FALHAS -eq 0 ]
}

kernel_log() {
  dmesg >"$OUT/dmesg-completo.log"
  dmesg | grep 'HW VAULT' | tail -20
  n=$(dmesg | grep -cE 'Oops|BUG:|WARNING:|Call Trace')
  echo "Oops/BUG/WARNING no dmesg: $n"
  [ "$n" -eq 0 ]
}

section 01-ambiente ambiente
section 02-modulo modulo
section 03-leitura leitura
section 04-esp esp
section 05-app app
section 06-esp-ausente esp_ausente
section 07-dmesg kernel_log

echo
echo "===== resumo ($OUT)"
cat "$RESUMO"
[ $FALHAS -eq 0 ]
