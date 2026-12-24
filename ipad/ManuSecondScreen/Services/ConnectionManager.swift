import AVFoundation
import Foundation
import Network
import Security
import UIKit

@MainActor
final class ConnectionManager: ObservableObject {
    @Published var state: ConnectionState = .disconnected
    @Published var settings = StreamSettings()
    @Published var stats = StreamStats()
    @Published var isShowingMonitor: Bool = false

    let decoder = H264StreamDecoder()

    private let netQueue = DispatchQueue(label: "manu.secondscreen.network")
    private var controlConnection: NWConnection?
    private var udpListener: NWListener?
    private var localUdpPort: UInt16 = 0

    private var lastEndpoint: NWEndpoint?
    private var lastUseTLS: Bool = true
    private var userInitiatedDisconnect: Bool = false
    private var reconnectAttempt: Int = 0
    private var pingTimer: Timer?
    private var reconnectTask: Task<Void, Never>?

    init() {
        decoder.onRequestKeyframe = { [weak self] in
            Task { @MainActor in
                self?.sendKeyframeRequest()
            }
        }
        decoder.onStatsUpdate = { [weak self] fps, dropped in
            Task { @MainActor in
                self?.stats.currentFPS = fps
                self?.stats.droppedFrames = dropped
            }
        }
    }

    func connect(to host: DiscoveredHost) {
        userInitiatedDisconnect = false
        reconnectAttempt = 0
        lastEndpoint = host.endpoint
        lastUseTLS = host.tlsEnabled && settings.useTLS
        startSession(endpoint: host.endpoint, useTLS: lastUseTLS)
    }

    func connectManual() {
        let trimmed = settings.manualHost.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty, let port = NWEndpoint.Port(rawValue: settings.manualPort) else {
            state = .error("Ungültige IP oder Port")
            return
        }
        let endpoint = NWEndpoint.hostPort(host: NWEndpoint.Host(trimmed), port: port)
        userInitiatedDisconnect = false
        reconnectAttempt = 0
        lastEndpoint = endpoint
        lastUseTLS = settings.useTLS
        startSession(endpoint: endpoint, useTLS: lastUseTLS)
    }

    func disconnect() {
        userInitiatedDisconnect = true
        reconnectTask?.cancel()
        reconnectTask = nil
        sendControlFrame(ProtocolCodec.encodeDisconnect(reason: 0))
        teardownSockets()
        isShowingMonitor = false
        state = .disconnected
        stats = StreamStats()
    }

    func applyLiveSettings() {
        guard state.isConnected else { return }
        let frame = ProtocolCodec.encodeConfigUpdate(
            width: settings.resolution.width,
            height: settings.resolution.height,
            fps: settings.targetFPS,
            bitrateKbps: settings.quality.bitrateKbps
        )
        sendControlFrame(frame)
    }

    func sendInput(type: MSSInputType, button: UInt8 = 1, normalizedX: CGFloat, normalizedY: CGFloat) {
        guard state.isConnected else { return }
        let clampedX = min(max(normalizedX, 0), 1)
        let clampedY = min(max(normalizedY, 0), 1)
        let xNorm = UInt16(clampedX * 65535.0)
        let yNorm = UInt16(clampedY * 65535.0)
        sendControlFrame(ProtocolCodec.encodeInputEvent(type: type, button: button, xNorm: xNorm, yNorm: yNorm))
    }

    private func sendKeyframeRequest() {
        guard state.isConnected else { return }
        sendControlFrame(ProtocolCodec.makeFrame(type: .keyframeReq))
    }

    private func startSession(endpoint: NWEndpoint, useTLS: Bool) {
        teardownSockets()
        decoder.reset()
        state = reconnectAttempt > 0 ? .reconnecting(attempt: reconnectAttempt) : .connecting

        // 1. Start local UDP listener on an OS-assigned port for low-latency H.264 video packets
        do {
            let udpParams = NWParameters.udp
            udpParams.allowLocalEndpointReuse = true
            let listener = try NWListener(using: udpParams)
            self.udpListener = listener

            listener.newConnectionHandler = { [weak self] udpConn in
                udpConn.start(queue: self?.netQueue ?? .global())
                self?.receiveUdpLoop(on: udpConn)
            }

            listener.stateUpdateHandler = { [weak self] listenerState in
                guard let self else { return }
                switch listenerState {
                case .ready:
                    let port = listener.port?.rawValue ?? 0
                    Task { @MainActor in
                        self.localUdpPort = port
                        self.openControlConnection(endpoint: endpoint, useTLS: useTLS)
                    }
                case .failed(let err):
                    Task { @MainActor in
                        self.handleConnectionFailure("UDP-Port Fehler: \(err.localizedDescription)")
                    }
                default:
                    break
                }
            }

            listener.start(queue: netQueue)
        } catch {
            handleConnectionFailure("UDP-Listener Fehler: \(error.localizedDescription)")
        }
    }

    private func openControlConnection(endpoint: NWEndpoint, useTLS: Bool) {
        let tcpOpts = NWProtocolTCP.Options()
        tcpOpts.noDelay = true
        tcpOpts.connectionTimeout = 5

        let params: NWParameters
        if useTLS {
            let tlsOpts = NWProtocolTLS.Options()
            // Accept self-signed LAN certificate from our CachyOS PC server
            sec_protocol_options_set_verify_block(
                tlsOpts.securityProtocolOptions,
                { _, _, completion in
                    completion(true)
                },
                netQueue
            )
            params = NWParameters(tls: tlsOpts, tcp: tcpOpts)
        } else {
            params = NWParameters(tls: nil, tcp: tcpOpts)
        }

        let conn = NWConnection(to: endpoint, using: params)
        self.controlConnection = conn

        conn.stateUpdateHandler = { [weak self] connState in
            guard let self else { return }
            Task { @MainActor in
                switch connState {
                case .ready:
                    self.sendHello()
                    self.receiveControlHeaderLoop(on: conn)
                case .failed(let err):
                    self.handleConnectionFailure(err.localizedDescription)
                case .waiting(let err):
                    self.state = .error("Warte auf Netzwerk (\(err.localizedDescription))")
                default:
                    break
                }
            }
        }

        conn.start(queue: netQueue)
    }

    private func sendHello() {
        let frame = ProtocolCodec.encodeHello(
            width: settings.resolution.width,
            height: settings.resolution.height,
            fps: settings.targetFPS,
            udpPort: localUdpPort,
            deviceName: UIDevice.current.name
        )
        sendControlFrame(frame)
    }

    private func sendControlFrame(_ data: Data) {
        controlConnection?.send(content: data, completion: .contentProcessed { _ in })
    }

    private func receiveControlHeaderLoop(on conn: NWConnection) {
        conn.receive(minimumIncompleteLength: MSSFrameHeader.size, maximumLength: MSSFrameHeader.size) { [weak self] data, _, isComplete, error in
            guard let self else { return }
            if let error {
                Task { @MainActor in self.handleConnectionFailure(error.localizedDescription) }
                return
            }
            guard let data, data.count == MSSFrameHeader.size, let hdr = ProtocolCodec.decodeHeader(data) else {
                if isComplete {
                    Task { @MainActor in self.handleConnectionFailure("Verbindung vom PC beendet") }
                }
                return
            }

            if hdr.payloadLength == 0 {
                Task { @MainActor in self.handleControlMessage(type: hdr.type, payload: Data()) }
                self.receiveControlHeaderLoop(on: conn)
                return
            }

            let len = Int(hdr.payloadLength)
            conn.receive(minimumIncompleteLength: len, maximumLength: len) { [weak self] payloadData, _, _, pErr in
                guard let self else { return }
                if let pErr {
                    Task { @MainActor in self.handleConnectionFailure(pErr.localizedDescription) }
                    return
                }
                if let payloadData {
                    Task { @MainActor in self.handleControlMessage(type: hdr.type, payload: payloadData) }
                }
                self.receiveControlHeaderLoop(on: conn)
            }
        }
    }

    private func handleControlMessage(type: MSSMessageType, payload: Data) {
        switch type {
        case .helloAck:
            guard let ack = ProtocolCodec.decodeHelloAck(payload), ack.status == 0 else {
                handleConnectionFailure("Handshake abgelehnt")
                return
            }
            reconnectAttempt = 0
            state = .connected(serverName: ack.serverName)
            isShowingMonitor = true
            startPingTimer()

        case .pong:
            if let pong = ProtocolCodec.decodePong(payload) {
                let nowUs = UInt64(ProcessInfo.processInfo.systemUptime * 1_000_000.0)
                if nowUs >= pong.clientTsUs {
                    stats.latencyMs = Double(nowUs - pong.clientTsUs) / 1000.0
                }
            }

        case .disconnect:
            handleConnectionFailure("Server hat Verbindung getrennt")

        default:
            break
        }
    }

    private func receiveUdpLoop(on udpConn: NWConnection) {
        udpConn.receiveMessage { [weak self] data, _, _, error in
            guard let self else { return }
            if let data, !data.isEmpty {
                self.decoder.ingestUdpDatagram(data)
            }
            if error == nil {
                self.receiveUdpLoop(on: udpConn)
            }
        }
    }

    private func startPingTimer() {
        pingTimer?.invalidate()
        pingTimer = Timer.scheduledTimer(withTimeInterval: 1.0, repeats: true) { [weak self] _ in
            Task { @MainActor in
                guard let self, self.state.isConnected else { return }
                let nowUs = UInt64(ProcessInfo.processInfo.systemUptime * 1_000_000.0)
                self.sendControlFrame(ProtocolCodec.encodePing(timestampUs: nowUs))
            }
        }
    }

    private func handleConnectionFailure(_ reason: String) {
        teardownSockets()
        if userInitiatedDisconnect {
            state = .disconnected
            return
        }

        if settings.autoReconnect, let endpoint = lastEndpoint {
            reconnectAttempt += 1
            let delaySec = min(reconnectAttempt * 2, 10)
            state = .reconnecting(attempt: reconnectAttempt)
            reconnectTask?.cancel()
            reconnectTask = Task { [weak self] in
                try? await Task.sleep(nanoseconds: UInt64(delaySec) * 1_000_000_000)
                guard !Task.isCancelled, let self, !self.userInitiatedDisconnect else { return }
                self.startSession(endpoint: endpoint, useTLS: self.lastUseTLS)
            }
        } else {
            isShowingMonitor = false
            state = .error(reason)
        }
    }

    private func teardownSockets() {
        pingTimer?.invalidate()
        pingTimer = nil
        controlConnection?.cancel()
        controlConnection = nil
        udpListener?.cancel()
        udpListener = nil
    }
}
