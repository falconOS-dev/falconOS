#pragma once

// M8: TLS 1.3 + signed package self-test.  Runs on the marked QEMU scratch
// disk after M7, and only over the QEMU slirp network to the local test
// server.  Never touches a real disk or a real site.
void m8_selftest();
