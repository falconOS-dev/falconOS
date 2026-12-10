#include "net.h"
#include "io.h"
#include "panic.h"

void net_selftest() {
    if (!net_init()) {
        panic("M4: network initialization failed");
    }

    if (!net_dhcp(500)) {
        panic("M4: DHCP failed");
    }
    serial_write("falconOS: M4 dhcp OK ip=");
    net_write_ip(net_local_ip());
    serial_write(" mask=");
    net_write_ip(net_subnet_mask());
    serial_write(" gw=");
    net_write_ip(net_gateway_ip());
    serial_write(" dns=");
    net_write_ip(net_dns_ip());
    serial_write("\n");

    U8 gateway_mac[kMacLength];
    if (!arp_resolve(net_gateway_ip(), gateway_mac, 100)) {
        panic("M4: ARP resolution failed");
    }
    serial_write("falconOS: M4 arp OK gw=");
    net_write_ip(net_gateway_ip());
    serial_write("\n");

    if (!icmp_ping(net_gateway_ip(), 200)) {
        panic("M4: ICMP echo failed");
    }
    serial_write("falconOS: M4 icmp OK gw=");
    net_write_ip(net_gateway_ip());
    serial_write("\n");

    U32 address = 0;
    if (!net_dns_lookup(net_gateway_ip(), "falcon.test", &address, 300)) {
        panic("M4: DNS lookup failed");
    }
    serial_write("falconOS: M4 dns OK falcon.test=");
    net_write_ip(address);
    serial_write("\n");

    constexpr char kMessage[] = "falcon-m4";
    if (!net_tcp_echo(net_gateway_ip(), 7, kMessage, sizeof(kMessage) - 1,
                      500)) {
        panic("M4: TCP echo failed");
    }
    serial_write("falconOS: M4 tcp OK echo=");
    serial_write(kMessage);
    serial_write("\n");

    serial_write("falconOS: M4 core OK\n");
}
