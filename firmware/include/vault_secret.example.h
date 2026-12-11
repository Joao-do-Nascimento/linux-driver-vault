#ifndef VAULT_SECRET_H
#define VAULT_SECRET_H

// Segredo compartilhado entre o host e a ESP (usado no handshake, issue #10).
//
// Este arquivo e so um EXEMPLO e vai para o repositorio. Para usar um segredo
// de verdade, copie para firmware/include/vault_secret.h (ignorado pelo git),
// troque o valor e use o mesmo segredo no lado do host.
#define VAULT_SECRET "troque-este-segredo"

#endif
