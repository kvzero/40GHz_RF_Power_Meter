# WIZnet ioLibrary Driver

Source https://github.com/Wiznet/ioLibrary_Driver

Revision `e1791974e76d0b00cbac9e349ed92477b8d41386`

This import contains the W5500 Ethernet, socket and IPv4 DHCP sources and the upstream license.
Keil selects the target chip with `_WIZCHIP_=W5500`.

The DHCP port bounds datagram and option reads to the receive buffer. It advances
the DHCPDECLINE delay in `DHCP_run()` so one task can drive the protocol and its clock.
The DHCP hostname begins with `RF-Power-Meter-` and includes the MAC suffix.
An acquisition transport lets DHCP keep its discovery state and timers when
Auto IP takes ownership of the interface. Renewal uses the W5500 UDP socket.
