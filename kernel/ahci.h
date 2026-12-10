#pragma once

#include "bootinfo.h"

bool ahci_init();      // probe + init first SATA disk on AHCI; registers "ahci0"
bool ahci_present();