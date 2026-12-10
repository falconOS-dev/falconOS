#pragma once

#include "bootinfo.h"

bool nvme_init();      // probe + init first NVMe controller; registers "nvme0"
bool nvme_present();
U32 nvme_namespace_id();
U32 nvme_lba_size();
U64 nvme_sector_count();