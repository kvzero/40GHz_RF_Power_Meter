#ifndef SCPI_TCP_H
#define SCPI_TCP_H

/** Service the Raw TCP listener from the Ethernet task. */
void scpi_tcp_poll(void);
void scpi_tcp_stop(void);

#endif
