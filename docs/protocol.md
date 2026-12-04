# Protocol reference for MAGNA3 25-80 180

This is a concise implementation reference, not an official Grundfos specification.

- BLE characteristic: `859cffd1-036e-432a-aa28-1a0085b87ba9`.
- Write Without Response and notifications, reassembled by GENI frame length.
- GENI CRC: poly 0x1021, init 0xFFFF, xorout 0xFFFF, excluding SD.
- Control Mode: read class 02 / 70, write class 03.
- Operating Mode: read class 02 / 55, decode `raw & 0x03`; write class 03.
- Setpoint: class 0C / CA; conversion depends on confirmed Control Mode.
- No SET to class 02 / 70 or 55 is emitted.

Head scaling of class 02 is empirical for the tested model. Upper bits of 55 and
most of Control Source Raw remain unresolved. Constant Flow setpoint conversion is
separate from flow telemetry.

High precision values (MAGNA3 25-40, matched against Grundfos GO reports; 32 bit
big-endian, 7FFFFFFF/FFFFFFFF = not available):

| Class / ID | Meaning |
| --- | --- |
| 0E / 30 | pump clock, Unix time |
| 0E / 40 | operating time in seconds (matches the report to the second) |
| 0E / 37, 41 | power in W |
| 0E / 89 | motor current in mA (consistent with class 02 ID 30, 0.0472 A per count) |
| 0E / 190, 192, 193 | speed (rpm), head (m), flow (m3/h) as IEEE-754 float |
| 0E / 43 | differential pressure in 0.1 kPa (not exposed) |
| 0F / 94, 95 | Kp, Ti in 0.01 units for Constant Flow (provisional) |
| 02 / 156, 158 | warning code, alarm code (255 = n/a) |
| 02 / 163-167, 173-177 | alarm log 1-5, warning log 1-5 |

Class 02 INFO scaling on the 25-40: power ID 34 = count x 3/254 x 100 W, current ID 30 =
count x 120/254 x 0.1 A, flow ID 39 = count x 100/254 m3/h (about 0.39 m3/h per count).
Class 0C ID 202 and ID 170 both hold the Constant Flow setpoint (0..10000 and 0..65535
over the flow range). The discovery option also sweeps classes 04, 0B, 0C, 0E and 0F with INFO.

See [README](../README.md) for behaviour and limitations, and
[third-party notices](../THIRD_PARTY_NOTICES.md) for the protocol reference attribution.
