import Foundation

enum MSSMessageType: UInt8 {
    case hello = 0x01
    case helloAck = 0x02
    case ping = 0x03
    case pong = 0x04
    case configUpdate = 0x05
    case keyframeReq = 0x06
    case inputEvent = 0x07
    case disconnect = 0x0F
}

enum MSSInputType: UInt8 {
    case pointerMove = 0
    case pointerDown = 1
    case pointerUp = 2
    case scroll = 3
}

struct MSSFrameHeader {
    static let size = 12
    static let magic: [UInt8] = [0x4D, 0x53, 0x53, 0x31]  // "MSS1"
    static let version: UInt8 = 1
    static let maxPayload: UInt32 = 65536

    let type: MSSMessageType
    let flags: UInt16
    let payloadLength: UInt32
}

struct MSSHelloAck {
    let status: UInt8
    let width: UInt16
    let height: UInt16
    let fps: UInt16
    let serverVideoPort: UInt16
    let serverName: String
}

struct MSSVideoPacketHeader {
    static let size = 24
    static let magic: [UInt8] = [0x4D, 0x53, 0x53, 0x56]  // "MSSV"
    static let flagKeyframe: UInt16 = 0x0001

    let frameId: UInt32
    let packetIndex: UInt16
    let packetCount: UInt16
    let ptsUs: UInt64
    let flags: UInt16
    let payloadSize: UInt16

    var isKeyframe: Bool { (flags & Self.flagKeyframe) != 0 }
}

enum ProtocolCodec {
    static func makeFrame(type: MSSMessageType, payload: Data = Data(), flags: UInt16 = 0) -> Data {
        var data = Data(capacity: MSSFrameHeader.size + payload.count)
        data.append(contentsOf: MSSFrameHeader.magic)
        data.append(MSSFrameHeader.version)
        data.append(type.rawValue)
        appendUInt16(&data, flags)
        appendUInt32(&data, UInt32(payload.count))
        data.append(payload)
        return data
    }

    static func decodeHeader(_ data: Data) -> MSSFrameHeader? {
        guard data.count >= MSSFrameHeader.size else { return nil }
        guard data[0] == 0x4D, data[1] == 0x53, data[2] == 0x53, data[3] == 0x31 else { return nil }
        guard data[4] == MSSFrameHeader.version else { return nil }
        guard let type = MSSMessageType(rawValue: data[5]) else { return nil }
        let flags = readUInt16(data, offset: 6)
        let len = readUInt32(data, offset: 8)
        guard len <= MSSFrameHeader.maxPayload else { return nil }
        return MSSFrameHeader(type: type, flags: flags, payloadLength: len)
    }

    static func encodeHello(width: UInt16, height: UInt16, fps: UInt16, udpPort: UInt16, deviceName: String) -> Data {
        var payload = Data()
        appendUInt16(&payload, width)
        appendUInt16(&payload, height)
        appendUInt16(&payload, fps)
        appendUInt16(&payload, udpPort)
        payload.append(Data(deviceName.utf8))
        return makeFrame(type: .hello, payload: payload)
    }

    static func decodeHelloAck(_ payload: Data) -> MSSHelloAck? {
        guard payload.count >= 9 else { return nil }
        let status = payload[0]
        let width = readUInt16(payload, offset: 1)
        let height = readUInt16(payload, offset: 3)
        let fps = readUInt16(payload, offset: 5)
        let vport = readUInt16(payload, offset: 7)
        let nameData = payload.subdata(in: 9..<payload.count)
        let name = String(data: nameData, encoding: .utf8) ?? "PC"
        return MSSHelloAck(status: status, width: width, height: height, fps: fps, serverVideoPort: vport, serverName: name)
    }

    static func encodePing(timestampUs: UInt64) -> Data {
        var payload = Data(capacity: 8)
        appendUInt64(&payload, timestampUs)
        return makeFrame(type: .ping, payload: payload)
    }

    static func decodePong(_ payload: Data) -> (clientTsUs: UInt64, serverTsUs: UInt64)? {
        guard payload.count == 16 else { return nil }
        return (readUInt64(payload, offset: 0), readUInt64(payload, offset: 8))
    }

    static func encodeConfigUpdate(width: UInt16, height: UInt16, fps: UInt16, bitrateKbps: UInt32) -> Data {
        var payload = Data(capacity: 10)
        appendUInt16(&payload, width)
        appendUInt16(&payload, height)
        appendUInt16(&payload, fps)
        appendUInt32(&payload, bitrateKbps)
        return makeFrame(type: .configUpdate, payload: payload)
    }

    static func encodeInputEvent(type: MSSInputType, button: UInt8 = 1, xNorm: UInt16, yNorm: UInt16, scrollDx: Int16 = 0, scrollDy: Int16 = 0) -> Data {
        var payload = Data(capacity: 10)
        payload.append(type.rawValue)
        payload.append(button)
        appendUInt16(&payload, xNorm)
        appendUInt16(&payload, yNorm)
        appendUInt16(&payload, UInt16(bitPattern: scrollDx))
        appendUInt16(&payload, UInt16(bitPattern: scrollDy))
        return makeFrame(type: .inputEvent, payload: payload)
    }

    static func encodeDisconnect(reason: UInt8 = 0) -> Data {
        makeFrame(type: .disconnect, payload: Data([reason]))
    }

    static func decodeVideoHeader(_ data: Data) -> MSSVideoPacketHeader? {
        guard data.count >= MSSVideoPacketHeader.size else { return nil }
        guard data[0] == 0x4D, data[1] == 0x53, data[2] == 0x53, data[3] == 0x56 else { return nil }
        return MSSVideoPacketHeader(
            frameId: readUInt32(data, offset: 4),
            packetIndex: readUInt16(data, offset: 8),
            packetCount: readUInt16(data, offset: 10),
            ptsUs: readUInt64(data, offset: 12),
            flags: readUInt16(data, offset: 20),
            payloadSize: readUInt16(data, offset: 22)
        )
    }

    private static func appendUInt16(_ data: inout Data, _ v: UInt16) {
        var be = v.bigEndian
        withUnsafeBytes(of: &be) { data.append(contentsOf: $0) }
    }

    private static func appendUInt32(_ data: inout Data, _ v: UInt32) {
        var be = v.bigEndian
        withUnsafeBytes(of: &be) { data.append(contentsOf: $0) }
    }

    private static func appendUInt64(_ data: inout Data, _ v: UInt64) {
        var be = v.bigEndian
        withUnsafeBytes(of: &be) { data.append(contentsOf: $0) }
    }

    private static func readUInt16(_ data: Data, offset: Int) -> UInt16 {
        (UInt16(data[offset]) << 8) | UInt16(data[offset + 1])
    }

    private static func readUInt32(_ data: Data, offset: Int) -> UInt32 {
        (UInt32(data[offset]) << 24) |
        (UInt32(data[offset + 1]) << 16) |
        (UInt32(data[offset + 2]) << 8) |
        UInt32(data[offset + 3])
    }

    private static func readUInt64(_ data: Data, offset: Int) -> UInt64 {
        var v: UInt64 = 0
        for i in 0..<8 {
            v = (v << 8) | UInt64(data[offset + i])
        }
        return v
    }
}
