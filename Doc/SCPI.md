# SCPI

All interfaces use the same SCPI command engine and error queue.

- **Raw TCP** connects to the instrument IPv4 address at TCP port 5025.
- **USB CDC** appears as a virtual COM port. A serial terminal can use
  115200 8N1 with no flow control. The baud rate does not control USB speed.
- **USBTMC** uses the USBTMC 1.0 instrument class. It accepts a complete
  program message at EOM and returns the result as a device-dependent reply.

Select **SYSTEM MENU > USB MODE**, choose CDC or USBTMC, and confirm **YES**
to reconnect with the selected interface. Reopen the host session after the
switch. The mode is held in RAM and startup selects CDC. CDC uses `0483:5740`
and USBTMC uses the development identity `CAFE:4010`.

Terminate Raw TCP and CDC program messages with LF or CRLF. Replies end in
LF. Commands are case-insensitive and accept the documented short or long
keyword forms. Multiple queries in a program message return their results
in order, separated by semicolons.

| Command | Behavior |
| --- | --- |
| `*IDN?` | Return manufacturer, model, serial number, and firmware version. |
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
