#include <stdint.h>
#include <string.h>
#include "esp_attr.h"
#include "soc/dport_reg.h"
#include "esp32/rom/cache.h"

extern void call_start_cpu0(void);

/*
 * Metadata patched by elf2mcuboot.py with the actual flash addresses
 * of the rodata and text segments. These live in .dram0.data (not BSS)
 * so MCUboot loads them when it copies the DRAM segment.
 *
 * The sentinel value 0xDEADBEEF lets elf2mcuboot.py verify patching.
 */
typedef struct {
    uint32_t magic;
    uint32_t drom_paddr;
    uint32_t drom_vaddr;
    uint32_t drom_size;
    uint32_t irom_paddr;
    uint32_t irom_vaddr;
    uint32_t irom_size;
} mcuboot_flash_meta_t;

DRAM_ATTR __attribute__((used)) volatile mcuboot_flash_meta_t mcuboot_flash_meta = {
    .magic      = 0xDEADBEEF,
    .drom_paddr = 0xDEADBEEF,
    .drom_vaddr = 0xDEADBEEF,
    .drom_size  = 0xDEADBEEF,
    .irom_paddr = 0xDEADBEEF,
    .irom_vaddr = 0xDEADBEEF,
    .irom_size  = 0xDEADBEEF,
};

#define MMU_BLOCK_SIZE  0x00010000
#define MMU_FLASH_MASK  (~(MMU_BLOCK_SIZE - 1))

static inline uint32_t IRAM_ATTR pages_to_map(uint32_t size, uint32_t vaddr)
{
    return (size + (vaddr - (vaddr & MMU_FLASH_MASK)) + MMU_BLOCK_SIZE - 1) / MMU_BLOCK_SIZE;
}

/*
 * MCUboot entry point. Runs from IRAM after MCUboot has loaded IRAM and DRAM.
 * Sets up flash cache MMU so that .flash.rodata and .flash.text are accessible,
 * then hands off to the standard ESP-IDF call_start_cpu0.
 */
void __attribute__((used)) IRAM_ATTR mcuboot_entry_point(void)
{
    uint32_t drom_paddr = mcuboot_flash_meta.drom_paddr;
    uint32_t drom_vaddr = mcuboot_flash_meta.drom_vaddr;
    uint32_t drom_size  = mcuboot_flash_meta.drom_size;
    uint32_t irom_paddr = mcuboot_flash_meta.irom_paddr;
    uint32_t irom_vaddr = mcuboot_flash_meta.irom_vaddr;
    uint32_t irom_size  = mcuboot_flash_meta.irom_size;

    int rc;

    Cache_Read_Disable(0);
    Cache_Flush(0);

    for (int i = 0; i < DPORT_FLASH_MMU_TABLE_SIZE; i++) {
        DPORT_PRO_FLASH_MMU_TABLE[i] = DPORT_FLASH_MMU_TABLE_INVALID_VAL;
    }

    uint32_t drom_vaddr_aligned = drom_vaddr & MMU_FLASH_MASK;
    uint32_t drom_page_count = pages_to_map(drom_size, drom_vaddr);
    rc = cache_flash_mmu_set(0, 0, drom_vaddr_aligned, drom_paddr & MMU_FLASH_MASK, 64, drom_page_count);
    (void)rc;
    rc = cache_flash_mmu_set(1, 0, drom_vaddr_aligned, drom_paddr & MMU_FLASH_MASK, 64, drom_page_count);
    (void)rc;

    uint32_t irom_vaddr_aligned = irom_vaddr & MMU_FLASH_MASK;
    uint32_t irom_page_count = pages_to_map(irom_size, irom_vaddr);
    rc = cache_flash_mmu_set(0, 0, irom_vaddr_aligned, irom_paddr & MMU_FLASH_MASK, 64, irom_page_count);
    (void)rc;
    rc = cache_flash_mmu_set(1, 0, irom_vaddr_aligned, irom_paddr & MMU_FLASH_MASK, 64, irom_page_count);
    (void)rc;

    DPORT_REG_CLR_BIT(DPORT_PRO_CACHE_CTRL1_REG,
                       DPORT_PRO_CACHE_MASK_IRAM0 |
                       DPORT_PRO_CACHE_MASK_DROM0 |
                       DPORT_PRO_CACHE_MASK_DRAM1);
    DPORT_REG_CLR_BIT(DPORT_APP_CACHE_CTRL1_REG,
                       DPORT_APP_CACHE_MASK_IRAM0 |
                       DPORT_APP_CACHE_MASK_DROM0 |
                       DPORT_APP_CACHE_MASK_DRAM1);

    Cache_Read_Enable(0);

    call_start_cpu0();

    while (1) {}
}
