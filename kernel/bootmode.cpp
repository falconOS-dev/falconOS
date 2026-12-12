#include "bootmode.h"

namespace {
bool g_live = false;
}  // namespace

void bootmode_set_live(bool live) { g_live = live; }
bool bootmode_live() { return g_live; }
