# Manu Second Screen – Wire Protocol (v1)

Gemeinsame Spezifikation für **PC-Server (C++20)** und **iPad-Client (Swift)**. Alle Multi-Byte-Zahlen sind **Big-Endian (Network Byte Order)**.

## 1. Control-Kanal (TCP, Standard-Port `48200`)

Jede Nachricht besteht aus einem **12-Byte-Header** gefolgt von `payload_len` Bytes Payload:

| Offset | Größe | Typ | Beschreibung |
| :--- | :--- | :--- | :--- |
| `0` | 4 B | `char[4]` | Magic: `"MSS1"` (`0x4D 0x53 0x53 0x31`) |
| `4` | 1 B | `uint8` | Protokoll-Version (`1`) |
| `5` | 1 B | `uint8` | Message-Type (siehe Tabelle) |
| `6` | 2 B | `uint16` | Flags (`0` reserviert) |
| `8` | 4 B | `uint32` | `payload_len` (max. `65536` Bytes) |

### Message-Types
| Wert | Name | Richtung | Payload |
| :--- | :--- | :--- | :--- |
| `0x01` | `HELLO` | Client → Server | `width(u16)`, `height(u16)`, `fps(u16)`, `udp_port(u16)`, `device_name(utf8)` |
| `0x02` | `HELLO_ACK` | Server → Client | `status(u8: 0=OK)`, `width(u16)`, `height(u16)`, `fps(u16)`, `video_port(u16)`, `server_name(utf8)` |
| `0x03` | `PING` | Beide | `client_timestamp_us(u64)` |
| `0x04` | `PONG` | Beide | `client_timestamp_us(u64)`, `server_timestamp_us(u64)` |
| `0x05` | `CONFIG_UPDATE` | Client → Server | `width(u16)`, `height(u16)`, `fps(u16)`, `bitrate_kbps(u32)` |
| `0x06` | `KEYFRAME_REQ` | Client → Server | leer (0 B) |
| `0x07` | `INPUT_EVENT` | Client → Server | Reserviert für Phase 5/6 (Touch/Maus) |
| `0x0F` | `DISCONNECT` | Beide | `reason_code(u8)` |

## 2. Video-Kanal (UDP, Standard-Port `48201`, ab Phase 5)
Wird in Phase 5 mit RTP-ähnlichem Fragment-Header für H.264 NAL-Units implementiert.
