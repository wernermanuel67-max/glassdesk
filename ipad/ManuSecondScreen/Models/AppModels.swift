import Foundation
import Network

struct DiscoveredHost: Identifiable, Hashable {
    let id: String
    let name: String
    let endpoint: NWEndpoint
    let resolutionText: String
    let tlsEnabled: Bool
    let fingerprint: String

    func hash(into hasher: inout Hasher) {
        hasher.combine(id)
    }

    static func == (lhs: DiscoveredHost, rhs: DiscoveredHost) -> Bool {
        lhs.id == rhs.id && lhs.name == rhs.name
    }
}

enum ResolutionPreset: String, CaseIterable, Identifiable {
    case performance = "1280×960 (Flüssig)"
    case balanced = "1620×1215 (Empfohlen)"
    case retina = "2160×1620 (Retina)"

    var id: String { rawValue }

    var width: UInt16 {
        switch self {
        case .performance: return 1280
        case .balanced: return 1620
        case .retina: return 2160
        }
    }

    var height: UInt16 {
        switch self {
        case .performance: return 960
        case .balanced: return 1215
        case .retina: return 1620
        }
    }
}

enum QualityPreset: String, CaseIterable, Identifiable {
    case low = "Sparsam (4 Mbit/s)"
    case medium = "Ausgewogen (8 Mbit/s)"
    case high = "Hoch (14 Mbit/s)"

    var id: String { rawValue }

    var bitrateKbps: UInt32 {
        switch self {
        case .low: return 4000
        case .medium: return 8000
        case .high: return 14000
        }
    }
}

struct StreamSettings {
    var resolution: ResolutionPreset = .balanced
    var targetFPS: UInt16 = 60
    var quality: QualityPreset = .medium
    var autoReconnect: Bool = true
    var useTLS: Bool = true
    var manualHost: String = ""
    var manualPort: UInt16 = 48200
}

enum ConnectionState: Equatable {
    case disconnected
    case connecting
    case connected(serverName: String)
    case reconnecting(attempt: Int)
    case error(String)

    var label: String {
        switch self {
        case .disconnected: return "Nicht verbunden"
        case .connecting: return "Verbinde …"
        case .connected(let name): return "Verbunden mit \(name)"
        case .reconnecting(let attempt): return "Wiederverbinden (\(attempt)) …"
        case .error(let msg): return "Fehler: \(msg)"
        }
    }

    var isConnected: Bool {
        if case .connected = self { return true }
        return false
    }
}

struct StreamStats {
    var latencyMs: Double = 0
    var currentFPS: Int = 0
    var droppedFrames: Int = 0
}
