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

Select **MENU > INTERFACE > USB** and choose CDC or USBTMC. Leaving the
editor applies a changed selection and reconnects USB. Reopen the host session after the
switch. Startup restores the last applied USB mode. A blank EEPROM defaults to
USBTMC. CDC uses `0483:5740`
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
| `*RST` | Restore measurement and display settings and clear HOLD and statistics. |
| `*CLS` | Clear event status and the SCPI error queue. |
| `*ESE <0..255>`, `*ESE?` | Set or read the Standard Event Status Enable register. |
| `*ESR?` | Read and clear the Standard Event Status Register. |
| `*OPC`, `*OPC?` | Set the operation-complete event or return `1` after preceding commands complete. |
| `*SRE <0..255>`, `*SRE?` | Set or read the Service Request Enable register. Bit 6 is reserved. |
| `*STB?` | Read the Status Byte with MSS. VXI-11 `device_readstb` reads it with RQS and acknowledges that request. |
| `*WAI` | Wait for preceding commands. The SCPI worker executes commands in order. |
| `SYSTem:ERRor?` | Remove and return the oldest SCPI error. An empty queue returns `+0,"No error"`. |
| `SYSTem:VERSion?` | Return the SCPI version. |
| `SENSe:FREQuency <value>` | Set the measurement frequency from 100 MHz through 40 GHz. Unitless values use Hz. Hz, kHz, MHz, GHz, MIN, MAX, and DEF are accepted. |
| `SENSe:FREQuency? [MIN|MAX]` | Return the selected frequency or the requested range limit in Hz. |
| `SENSe:TEMPerature?` | Return the latest valid PT1000 reading in degrees Celsius. |
| `SERVice:SENSor:RADC?` | Wait for a new detector reading and return a signed decimal integer in microvolts. A reply of `1038` means `0.001038 V`. |
| `CONFigure[:SCALar][:POWer:AC][:RELative]`, `CONFigure?` | Set or query the measurement configuration and its absolute or relative mode. |
| `FETCh[:SCALar][:POWer:AC][:RELative]?` | Return the latest completed measurement in the requested mode. `FETC?` requests absolute power. |
| `READ[:SCALar][:POWer:AC][:RELative]?` | Wait for a fresh measurement using the current configuration. |
| `MEASure[:SCALar][:POWer:AC][:RELative]?` | Apply the requested configuration and wait for a fresh measurement. |
| `UNIT:POWer DBM\|W`, `UNIT:POWer?` | Set or query the power unit for the single measurement window. The startup unit is dBm. |
| `UNIT:POWer:RATio DB\|PCT`, `UNIT:POWer:RATio?` | Set or query the relative measurement unit. The startup unit is dB. |
| `CALCulate:GAIN[:MAGNitude] <value>`, `CALCulate:GAIN[:MAGNitude]?` | Set or query the attenuation offset in dB. Setting a value also enables it. |
| `CALCulate:GAIN:STATe <boolean>`, `CALCulate:GAIN:STATe?` | Enable or disable the stored offset. |
| `CALCulate:RELative[:MAGNitude]:AUTO ONCE`, `CALCulate:RELative[:MAGNitude]:AUTO?` | Capture the live offset-corrected reading as the reference. The query returns `OFF` after the one-shot action. |
| `CALCulate:RELative:STATe <boolean>`, `CALCulate:RELative:STATe?` | Enable or disable relative display. |
| `DISPlay[:WINDow]:ANALog:LOWer <value>`, `DISPlay[:WINDow]:ANALog:LOWer?` | Set or query the lower display scale bound. |
| `DISPlay[:WINDow]:ANALog:UPPer <value>`, `DISPlay[:WINDow]:ANALog:UPPer?` | Set or query the upper display scale bound. |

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

### Acquisition and measurement configuration

The ADC acquires continuously. `FETCh?` can return the same completed sample
on consecutive calls. After a frequency or calibration table change it waits up
to one second for a valid conversion at the new setting. `READ?` waits past
the next data-ready boundary and uses a subsequent detector conversion.
`MEASure?` applies `CONFigure` before the same fresh acquisition. The remote
queries use live data while the HOLD key freezes panel samples and statistics.
The absolute and `:RELative?` forms of FETCh and READ choose the reply format
without changing the panel's absolute/relative selection. CONFigure and MEASure
select that mode as part of their configuration.

The four command families accept `[<expected>[,<resolution>[,(@1)]]]`.
Omitted parameters and `DEF` keep the current settings. Expected power accepts
dBm or positive watts and is stored as configuration metadata. The frequency and
measured voltage determine the calibration lookup. FETCh and READ return
`-221,"Settings conflict"` if an explicit expected value or resolution does
not match the stored configuration. Resolution accepts 1 to 4 and the equivalent
logarithmic steps 1, 0.1, 0.01, and 0.001. It selects panel digits. Remote
readings are full-resolution NR3 numbers in the selected power or ratio unit.
READ and MEASure report `-365,"Time out error"` when a fresh acquisition times
out. An unavailable or out-of-range measurement reports
`-230,"Data corrupt or stale"`.

### Offset, relative reference, and display scale

The offset adds to the calibrated dBm value. Its range is −100 to +100 dB,
matching the N1911A/N1912A programming guide. Relative measurements subtract
the stored offset-corrected reference in dB and produce 100% at that reference
when percentage is selected. The panel's **RELATIVE > SET REF** and
`CALC:REL:AUTO ONCE` use the same live reading path. A capture requires a
valid reading. A relative query without a reference reports `-221`.
`CALC:REL:AUTO OFF` turns off relative mode and keeps the stored reference
available. `AUTO ON` reports `-224,"Illegal parameter value"`, following the
guide's one-shot reference behavior.

Display bounds apply to the analog bar and trend. Each mode stores its own
bounds. Startup bounds are −35 to 0 dBm for absolute power and −20 to +20 dB
for relative power. Unitless settings are in the active display unit, and the
setter also accepts an explicit unit of the same dimension. The lower bound
must be below the upper bound. Watts and percentages allow zero as the lower
bound. Changing display bounds leaves calibration coverage and returned power
unchanged. **MENU > SCALE** has separate **PWR LOW/HIGH** and **REL LOW/HIGH**
settings. Enter an edit, adjust with UP/DOWN in 1 dB steps, and press ENTER
to apply. Linear units show converted values.

`*RST` restores 10 GHz, dBm, 3 display digits, no gain or relative reference,
and the default scale bounds. The loaded calibration table and communication
settings stay active. `*RST` affects the current session and leaves the saved
startup settings intact.

The instrument saves confirmed front-panel frequency, units, offset and display
scales to EEPROM. SCPI measurement and display setters such as `SENS:FREQ`
change the active settings in RAM. Saving an offset or scale from the panel
saves the offset value and state or the corresponding pair of scale bounds.
Relative reference, relative mode, HOLD, statistics and trend start fresh on
power-up. A normal shutdown completes any pending settings save.

## LAN and USB configuration

LAN commands share the selected settings in **MENU > INTERFACE > LAN**.
The panel selects DHCP with Auto IP fallback, Auto IP, or Static. A
configuration with DHCP enabled and Auto IP disabled through SCPI is
displayed as **DHCP ONLY**.
Setters stage changes in RAM. **APPLY CHANGES** on the panel and
`SYST:COMM:LAN:REST` apply the selected configuration and restart the IPv4
services. A reconfiguration can close existing Raw TCP and VXI-11 sessions.
Use the new address to reconnect, or read it over USB after DHCP or Auto IP
has assigned one.

| Command | Behavior |
| --- | --- |
| `SYST:COMM:LAN:DHCP ON\|OFF`, `SYST:COMM:LAN:DHCP?` | Set or query the staged DHCP flag. |
| `SYST:COMM:LAN:AIP ON\|OFF`, `SYST:COMM:LAN:AIP?` | Set or query the staged Auto IP flag. |
| `SYST:COMM:LAN:ADDR "<IPv4>"`, `SYST:COMM:LAN:ADDR?` | Set or query the stored static IP address. |
| `SYST:COMM:LAN:SMAS "<IPv4>"`, `SYST:COMM:LAN:SMAS?` | Set or query the stored subnet mask. |
| `SYST:COMM:LAN:DGAT "<IPv4>"`, `SYST:COMM:LAN:DGAT?` | Set or query the stored default gateway. Use `0.0.0.0` for no gateway. |
| `SYST:COMM:LAN:CURR:ADDR?` | Read the current IP address. |
| `SYST:COMM:LAN:CURR:SMAS?` | Read the current subnet mask. |
| `SYST:COMM:LAN:CURR:DGAT?` | Read the current default gateway. |
| `SYST:COMM:LAN:MAC?` | Return the board-derived MAC address. |
| `SYST:COMM:LAN:REST` | Apply the staged configuration and restart the IPv4 services. |
| `SYST:COMM:USB:CLAS CDC\|USBTMC`, `SYST:COMM:USB:CLAS?` | Select or query the USB class shared with **INTERFACE > USB**. A change re-enumerates USB. |

The startup configuration enables DHCP and Auto IP together. DHCP is tried
first, then Auto IP is used as a fallback while the instrument keeps seeking
a DHCP lease. With just one flag enabled, the instrument uses that protocol.
With both flags off, it uses the stored static settings. Queries under
`CURR` return the active address fields. Unassigned fields are `0.0.0.0`.

The restart and USB class commands can be sent as standalone writes. If a
program message also contains queries, the instrument allows their reply
to drain before changing the connection. A stale unread SCPI reply stops
holding the change after two seconds. Reopen the affected session after
the network restart or USB re-enumeration. The instrument saves the applied LAN
and USB configuration to EEPROM for the next startup.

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
