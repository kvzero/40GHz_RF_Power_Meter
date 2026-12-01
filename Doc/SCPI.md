# SCPI

All interfaces use the same SCPI command engine and error queue.

- **Raw TCP** connects to the instrument IPv4 address at TCP port 5025.
- **VXI-11** uses the VISA resource `TCPIP0::<instrument IPv4 address>::inst0::INSTR`.
  The ONC RPC port mapper listens on TCP and UDP port 111. Core and Abort use
  TCP ports 5026 and 5027. Raw TCP remains available on the same address.
- **USB CDC** appears as a virtual COM port. A serial terminal can use
  115200 8N1 with no flow control. The baud rate does not control USB speed.
- **USBTMC** uses the USBTMC 1.0 instrument class. It accepts a complete
  program message at EOM and returns the result as a device-dependent reply.

In LAN DHCP mode, the instrument starts Auto IP probing after 15 seconds without
a lease and keeps looking for a DHCP server while serving the link-local address.
When a DHCP lease becomes active, reconnect Ethernet sessions at the new address.

Select **SYSTEM MENU > USB MODE**, choose CDC or USBTMC, and confirm **YES**
to reconnect with the selected interface. Reopen the host session after the
switch. The mode is held in RAM and startup selects CDC. CDC uses `0483:5740`
and USBTMC uses the development identity `CAFE:4010`.

Terminate Raw TCP and CDC program messages with LF or CRLF. Replies end in
LF. Commands are case-insensitive and accept the documented short or long
keyword forms. Multiple queries in a program message return their results
in order, separated by semicolons.

VXI-11 accepts LF or the device-write END flag as a text program terminator.
A write RPC accepts up to 1024 bytes, and fragmented writes can assemble a
program of up to 1024 bytes. Read the response to each query program before
sending another program on the same link. The response ends with LF and
reports the VXI-11 END condition.

VXI-11 supports two links to `inst0`, with an instrument lock shared by those
links. It has one TCP Abort connection and one TCP SRQ callback connection.
The callback connection can carry notifications for multiple links on the
same Core connection. UDP callbacks, device trigger, and device-dependent
`device_docmd` return VXI-11 error 8 (operation not supported). A VXI-11
lock coordinates VXI-11 clients. Raw TCP and USB continue to share the SCPI
engine and retain access. `device_local` restores programmable front-panel
controls after `device_remote`.

| Command | Behavior |
| --- | --- |
| `*IDN?` | Return manufacturer, model, serial number, and firmware version. |
| `*CLS` | Clear event status and the SCPI error queue. |
| `*ESE <0..255>`, `*ESE?` | Set or read the Standard Event Status Enable register. |
| `*ESR?` | Read and clear the Standard Event Status Register. |
| `*OPC`, `*OPC?` | Set the operation-complete event or return `1` after preceding commands complete. |
| `*SRE <0..255>`, `*SRE?` | Set or read the Service Request Enable register. Bit 6 is reserved. |
| `*STB?` | Read the Status Byte with MSS. VXI-11 `device_readstb` reads it with RQS and acknowledges that request. |
| `*WAI` | Wait for preceding commands. The SCPI worker executes commands in order. |
| `SYSTem:ERRor?` | Remove and return the oldest SCPI error. An empty queue returns `+0,"No error"`. |
| `SENSe:FREQuency <value>` | Set the panel frequency from 10 MHz through 40 GHz on a 10 MHz grid. Unitless values use Hz. Hz, kHz, MHz, GHz, MIN, MAX, and DEF are accepted. |
| `SENSe:FREQuency? [MIN|MAX]` | Return the selected frequency or the requested range limit as an integer in Hz. |
| `SENSe:TEMPerature?` | Return the latest valid PT1000 reading in degrees Celsius. |
| `SERVice:SENSor:RADC?` | Wait for a new detector reading and return a signed decimal integer in microvolts. A reply of `1038` means `0.001038 V`. |

These commands address the single instrument channel. Frequency and temperature
use the Keysight N1911A/1912A Programming Guide's command forms. The RADC integer
scale is specific to this instrument. Each RADC query waits past the next detector
conversion boundary before taking a reading. The deadline is one second.

Commands that set a value produce no reply. A query that fails records a SCPI
error in the instrument queue. A missing valid temperature reading records
`-230,"Data corrupt or stale"`. A detector read that reaches its deadline
records `-365,"Time out error"`.
