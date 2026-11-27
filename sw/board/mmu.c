/*
 * MMU map for the adapter (docs/17 §3): the BSP's table plus the GPMC chip-select windows and the
 * GPMC registers as Device memory. Overrides the beagle BSP's weak beagle_setup_mmu_and_cache().
 */
#include <bsp.h>
#include <bsp/arm-cp15-start.h>
#include <bsp/linker-symbols.h>
#include <bsp/start.h>

#include "adapter.h"

BSP_START_DATA_SECTION static const arm_cp15_start_section_config adapter_mmu_config_table[] = {
	ARMV7_CP15_START_DEFAULT_SECTIONS,
	/* as the BSP: DMA buffers in the no-cache sections are Normal non-cacheable memory */
	{
		.begin = (uint32_t)bsp_section_nocache_begin,
		.end = (uint32_t)bsp_section_nocache_end,
		.flags = ARMV7_MMU_DATA_READ_WRITE
	}, {
		.begin = (uint32_t)bsp_section_nocachenoload_begin,
		.end = (uint32_t)bsp_section_nocachenoload_end,
		.flags = ARMV7_MMU_DATA_READ_WRITE
	}, {
		.begin = 0x40000000u,
		.end = 0x4fffffffu,
		.flags = ARMV7_MMU_DEVICE
	}, {
		/* CS0 backplane window and CS5 registers; Device memory keeps the access order */
		.begin = ADAPTER_CS0,
		.end = ADAPTER_CS5 + 0x00ffffffu,
		.flags = ARMV7_MMU_DEVICE
	}, {
		.begin = 0x50000000u,		/* GPMC registers */
		.end = 0x50ffffffu,
		.flags = ARMV7_MMU_DEVICE
	},
};

BSP_START_TEXT_SECTION void beagle_setup_mmu_and_cache(void)
{
	uint32_t ctrl = arm_cp15_start_setup_mmu_and_cache(ARM_CP15_CTRL_M | ARM_CP15_CTRL_A,
	    ARM_CP15_CTRL_AFE | ARM_CP15_CTRL_Z);

	arm_cp15_start_setup_translation_table_and_enable_mmu_and_cache(ctrl,
	    (uint32_t *)bsp_translation_table_base, ARM_MMU_DEFAULT_CLIENT_DOMAIN,
	    &adapter_mmu_config_table[0], RTEMS_ARRAY_SIZE(adapter_mmu_config_table));
}
