/* SPDX-License-Identifier: GPL-2.0 */
#ifndef HW_VAULT_PROC_H
#define HW_VAULT_PROC_H

/* Criacao e remocao da entrada /proc/hw_vault. */
int vault_proc_init(void);
void vault_proc_exit(void);

#endif
