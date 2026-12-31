/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_SCP_MEMORY_H
#define J10_SCP_MEMORY_H

/* J10 4.14 scp/mt6885/scp_helper.h with VOW and VOW_BARGE_IN enabled. */
enum scp_reserve_mem_id_t {
	VOW_MEM_ID,
	SENS_MEM_ID,
	SCP_A_LOGGER_MEM_ID,
	AUDIO_IPI_MEM_ID,
	VOW_BARGEIN_MEM_ID,
	NUMS_MEM_ID,
};

phys_addr_t scp_get_reserve_mem_phys(enum scp_reserve_mem_id_t id);
phys_addr_t scp_get_reserve_mem_virt(enum scp_reserve_mem_id_t id);
phys_addr_t scp_get_reserve_mem_size(enum scp_reserve_mem_id_t id);
#endif
