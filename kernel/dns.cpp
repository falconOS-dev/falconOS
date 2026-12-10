#include "net.h"
#include "lib.h"
#include "timer.h"

namespace {
constexpr U16 kDnsPort = 53;

void skip_name(const U8* data, U32 length, U32* offset) {
    while (*offset < length) {
        const U8 size = data[*offset];
        if ((size & 0xC0) == 0xC0) {
            *offset += 2;
            return;
        }
        *offset += 1 + size;
        if (size == 0) {
            return;
        }
    }
}
}  // namespace

bool net_dns_lookup(U32 server, const char* name, U32* address,
                    U32 timeout_ticks) {
    U8 query[512];
    memset(query, 0, sizeof(query));

    const U16 id = static_cast<U16>(net_random() & 0xFFFF);
    net_put_be16(query, id);
    net_put_be16(query + 2, 0x0100);  // recursion desired
    net_put_be16(query + 4, 1);       // one question

    U32 offset = 12;
    const char* label = name;
    for (;;) {
        const char* dot = label;
        while (*dot != 0 && *dot != '.') {
            ++dot;
        }
        const U32 size = static_cast<U32>(dot - label);
        if (size == 0 || size > 63 || offset + size + 6 >= sizeof(query)) {
            return false;
        }
        query[offset++] = static_cast<U8>(size);
        memcpy(query + offset, label, size);
        offset += size;
        if (*dot == 0) {
            break;
        }
        label = dot + 1;
    }
    query[offset++] = 0;
    net_put_be16(query + offset, 1);  // A
    offset += 2;
    net_put_be16(query + offset, 1);  // IN
    offset += 2;

    const U16 local_port = static_cast<U16>(49152 + (id & 0x3FFF));
    if (!udp_send(net_local_ip(), server, local_port, kDnsPort, query, offset,
                  false)) {
        return false;
    }

    const U64 deadline = timer_ticks() + timeout_ticks;
    U8 reply[1500];
    while (timer_ticks() < deadline) {
        U32 length = sizeof(reply);
        if (!udp_recv(local_port, nullptr, nullptr, reply, &length, 10)) {
            continue;
        }
        if (length < 12 || net_be16(reply) != id) {
            continue;
        }

        const U16 questions = net_be16(reply + 4);
        const U16 answers = net_be16(reply + 6);
        if (answers == 0) {
            continue;
        }

        U32 position = 12;
        for (U16 index = 0; index < questions; ++index) {
            skip_name(reply, length, &position);
            if (position + 4 > length) {
                position = length;
                break;
            }
            position += 4;
        }

        for (U16 index = 0; index < answers && position + 10 <= length;
             ++index) {
            skip_name(reply, length, &position);
            if (position + 10 > length) {
                break;
            }
            const U16 type = net_be16(reply + position);
            const U16 klass = net_be16(reply + position + 2);
            const U16 data_length = net_be16(reply + position + 8);
            position += 10;
            if (position + data_length > length) {
                break;
            }
            if (type == 1 && klass == 1 && data_length == 4) {
                *address = net_be32(reply + position);
                return true;
            }
            position += data_length;
        }
    }
    return false;
}
