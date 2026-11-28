#ifndef KERNEL_DEV_ATA_HPP
#define KERNEL_DEV_ATA_HPP

#include <stdint.h>

namespace dev
{

enum AtaChannel
{
    ATA_PRIMARY = 0,
    ATA_SECONDARY = 1
};
enum AtaDrive
{
    ATA_MASTER = 0,
    ATA_SLAVE = 1
};

void ata_init();
int ata_identify(AtaChannel ch, AtaDrive drv, uint16_t* buf_256_words);
/** Read @num sectors (1..255) starting at 28-bit @lba into @buf, one
 * 512-byte sector per unit. Returns 0 or -EINVAL. */
int ata_read_sectors(AtaChannel ch, AtaDrive drv, uint32_t lba, uint32_t num,
                     uint16_t* buf);

} // namespace dev

#endif
