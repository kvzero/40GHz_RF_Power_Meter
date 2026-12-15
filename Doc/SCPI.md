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
| `SENSe:FREQuency <value>` | Set the measurement frequency from 100 MHz through 40 GHz. Unitless values use Hz. Hz, kHz, MHz, GHz, MIN, MAX, and DEF are accepted. |
| `SENSe:FREQuency? [MIN|MAX]` | Return the selected frequency or the requested range limit in Hz. |
| `SENSe:TEMPerature?` | Return the latest valid PT1000 reading in degrees Celsius. |
| `SERVice:SENSor:RADC?` | Wait for a new detector reading and return a signed decimal integer in microvolts. A reply of `1038` means `0.001038 V`. |
| `FETCh:SCALar:POWer:AC? [<expected>[,<resolution>[,<source list>]]]` | Return the completed continuous scalar power measurement in the selected unit. `FETC?` is the short form. |
| `UNIT:POWer DBM\|W`, `UNIT:POWer?` | Set or query the power unit for the single measurement window. The startup unit is dBm. |

These commands address the single instrument channel. Frequency and temperature
use the Keysight N1911A/1912A Programming Guide's command forms. The RADC integer
scale is specific to this instrument. Each RADC query waits past the next detector
conversion boundary before taking a reading. The deadline is one second.

The measurement uses the configured frequency directly. The panel displays
frequency to the nearest MHz and edits it in 1 MHz steps. Confirming an unchanged
panel draft preserves the current SCPI setting, including any sub-MHz portion.

Commands that set a value produce no reply. A query that fails records a SCPI
error in the instrument queue. A missing valid temperature reading records
`-230,"Data corrupt or stale"`. A detector read that reaches its deadline
records `-365,"Time out error"`.

`FETCh?` uses the live measurement and the window's attenuation offset.
The panel HOLD key freezes the display while continuous remote readings
continue. A change of frequency or calibration table invalidates the previous
detector result. The query can wait up to one second for a new conversion.
Successful replies are ASCII numbers in NR3 format, in dBm or watts as selected
by `UNIT:POWer`. An unavailable or out-of-range result produces no numeric
reply and records `-230,"Data corrupt or stale"`.

The optional FETCh arguments accept `DEF`, the current expected power
(+20 dBm or 0.1 W), measurement resolution (3 or 0.01), and the single source
`(@1)`. `FETC? DEF,DEF,(@1)` uses the defaults. These forms follow the
N1911A/N1912A Programming Guide's scalar absolute measurement and UNIT commands.

## Calibration table

The meter uses a two-dimensional voltage-to-power table. For an intermediate
frequency it blends voltages at equal power across the two neighboring
frequency columns, then inverts the resulting piecewise linear curve. The
readout shows `UNDER RANGE` or `OVER RANGE` for voltages outside that curve.
The line below shows `<` or `>` and the applicable table bound in the primary
unit. The `OVLD` indicator is reserved for a separate hardware limit. The
built-in 266-point manufacturer table is identified by `TYP`.
Its data is also useful for testing Flash uploads. A successful upload
identifies its source as `FLASH`, regardless of how the source CSV was produced.

The host tool accepts a CSV with `frequency_ghz`, `reference_power_dbm`, and
`detector_voltage_v` or `detector_voltage_uv`. For a completed run list, it
uses the filled rows marked `use_in_reference_fit=1`. Keep the host's measured
reference powers in the file, including small differences from the original
setpoints. The number of points and the number of frequencies can vary.

```powershell
python Software/Tools/rf_calibration.py load aaa_rf_power_table.csv --host 192.168.10.2
python Software/Tools/rf_calibration.py load measured.csv --visa "TCPIP0::192.168.10.2::inst0::INSTR"
python Software/Tools/rf_calibration.py export measured.csv measured.rfcal
```

The following instrument-specific commands share the prefix
`CALCulate:CORRection:TABLe`. The uploader keeps one session open for the
whole operation and waits for the response to each step.

| Suffix | Behavior |
| --- | --- |
| `:BEGin <format>,<strategy>,<bytes>,<crc32>` | Erase the inactive Flash slot and start an upload. The current format and strategy are both 1. CRC is the unsigned decimal CRC-32 of the payload. |
| `:DATA <offset>,"<hex>"` | Append up to 384 decoded bytes at the next byte offset. Offsets and chunk lengths are multiples of four. |
| `:COMMit` | Verify the data in Flash, assign the next calibration sequence, and activate the table. |
| `:STATus?` | Return source, sequence, format and strategy, for example `FLASH,1,1,1`. `TYP,0,1,1` identifies the built-in table. |

The version 1 payload consists of two little-endian uint32 counts, a directory
of frequency columns, and the nodes. The counts give the number of columns and
total nodes. Each directory entry contains frequency in kHz, first node index
and node count as uint32 values. Each node contains signed int32 power in
milli-dBm and detector voltage in microvolts. Frequencies, and each column's
powers and voltages, must increase strictly. The first and last columns cover
100 MHz and 40 GHz. Adjacent columns must share a nonempty power interval.

The inactive slot's valid marker is written after the table and its checksums.
A failed or interrupted upload leaves the previous table active. After a
reconnect, query the sequence to see whether a commit completed before retrying.
Flash sectors 10 and 11 are reserved for calibration. Use sector erase when
downloading firmware to retain them. A mass erase clears both slots.
