# Clean-Room USB HID Protocol Specification: MSI Mystic Light (`1462:7d98`)

On the **MSI PRO B760-VC WIFI HS BULK (`MS-7D98` v2.0, DDR5)**, the onboard RGB controller is an internal USB 2.0 Full-Speed HID microcontroller attached to **PCH USB2 Port 10**:

- **USB Vendor / Product ID:** `1462:7d98` (`MSI MYSTIC LIGHT`)
- **Interface:** HID Interface `0` (`1` Interrupt IN endpoint `0x81`, `1` Interrupt OUT endpoint `0x02`, plus EP0 Control `GET_REPORT` / `SET_REPORT`)

---

## 1. 64-Byte Interrupt Report `0x01` — Master Output Power Switch

> [!IMPORTANT]
> After complete AC power removal (or if disabled by vendor software), the `1462:7d98` MCU boots with its **master LED output gate turned OFF (`0x00`)**. Writing Feature Report `0x52` alone will **not** illuminate `JRGB1` or `JARGB_V2_1..2` until the master switch is enabled via Report `0x01`!

All Report `0x01` packets are **64 bytes** (`byte[7..63] = 0x00`), sent on Interrupt OUT (`0x02`) or HID Output Report `0x01`, and acknowledged on Interrupt IN (`0x81`) with a 64-byte response starting with `01 5A`:

| Operation | Request Bytes `[0..6]` | Response Bytes `[0..6]` | Notes |
|---|---|---|---|
| **Handshake / Wake** | `01 B0 00 00 00 00 00` | `01 5A ...` | Send first (retry up to 3x with 10 ms gap) |
| **Query Master Enable** | `01 BA 00 00 00 00 00` | `01 5A 00 00 00 00 <state>` | `<state>`: `0x00` = Master Off, `0x01` = Master On |
| **Set Master Enable** | `01 BB 00 00 00 00 <en>` | `01 5A 00 00 00 00 <en>` | `<en>`: `0x01` turns LED output stage ON; `0x00` turns all headers OFF |

---

## 2. 185-Byte Feature Report `0x52` — Per-Zone Effect, RGB, Speed, Brightness, & ARGB Pixel Count

Transferred over EP0 Control (`bmRequestType = 0xA1 / 0x21`, `bRequest = GET_REPORT 0x01 / SET_REPORT 0x09`, `wValue = 0x0352`, `wIndex = 0`, `wLength = 185`):

### Overall 185-Byte Frame Layout

| Byte Offset(s) | Zone / Field | Size | Description |
|---|---|---|---|
| `0` | `report_id` | `1 B` | Always `0x52` |
| `1..10` | **`JRGB1`** (12 V 4-pin RGB) | `10 B` | Standard 10-byte zone descriptor (also mirrored to `134..143` for 12 V analog stage) |
| `11..20`, `21..30` | Auxiliary 10 B zones | `20 B` | Internal zone slots |
| `31..41` | **`JARGB_V2_1`** (5 V 3-pin ARGB 1) | `11 B` | 10-byte zone descriptor + **`byte[41]` = WS2812B LED count (`1..240`, default `100`)** |
| `42..52` | **`JARGB_V2_2`** (5 V 3-pin ARGB 2) | `11 B` | 10-byte zone descriptor + **`byte[52]` = WS2812B LED count (`1..240`, default `100`)** |
| `53..63` | `JARGB_V2_3` (unpopulated slot) | `11 B` | 10-byte zone descriptor + `byte[63]` LED count (`12`) |
| `64..73` | Onboard accent slot | `10 B` | 10-byte zone descriptor |
| `74..83` | **Global `ALL_SYNC` Master Zone** | `10 B` | Controls synchronized all-header mode when `byte[82]` bit 0 (`0x01`) is set; set `byte[74] = 0x00, byte[82] = 0x00` for **Independent Per-Header Mode** |
| `84..183` | Sub-zones (`84,94,104,114,124,134,144,154,164,174`) | `100 B` | Ten 10-byte sub-zone descriptors |
| `184` | **`save_data`** (Flash Persistence Flag) | `1 B` | **`0x00` = Volatile MCU RAM only** (instant live preview, zero MCU flash wear!); **`0x01` = Commit to MCU non-volatile flash** |

### Per-Zone 10-Byte Descriptor (`Zone + 0` .. `Zone + 9`)

| Relative Offset | Field | Encoding |
|---|---|---|
| `+0` | `effect` | `0x00` = Off, `0x01` = Static Color, `0x02` = Breathing, `0x03` = Flashing, `0x04` = Double Flashing, `0x19` = Smooth Color Cycle (12 V analog rainbow), `0x1A` = Addressable Rainbow Wave (ARGB only; use `0x19` on 12 V `JRGB1`) |
| `+1`, `+2`, `+3` | `color1` (`R`, `G`, `B`) | Primary RGB color (`0x00..0xFF` each) |
| `+4` | `speed_and_brightness` | `(orig & 0x80) \| ((brightness_1_to_10 & 0x0F) << 2) \| (speed_0_to_2 & 0x03)` |
| `+5`, `+6`, `+7` | `color2` (`R2`, `G2`, `B2`) | Secondary RGB color |
| `+8` | `color_flags` | Bit 7 (`0x80`) = use custom `R/G/B` instead of built-in rainbow table; Bit 0 (`0x01`) on `Zone 74` = enable global `ALL_SYNC` across headers |
| `+9` | `reserved` | Preserve factory byte (`0x00` / `0x04` / `0x05`) |
