import Foundation
import Network

@MainActor
final class HostDiscoveryService: ObservableObject {
    @Published private(set) var hosts: [DiscoveredHost] = []
    @Published private(set) var isSearching: Bool = false

    private var browser: NWBrowser?
    private let queue = DispatchQueue(label: "manu.secondscreen.discovery")

    func start() {
        stop()
        let params = NWParameters()
        params.includePeerToPeer = true

        let descriptor = NWBrowser.Descriptor.bonjourWithTXTRecord(type: "_manuscreen._tcp", domain: "local.")
        let browser = NWBrowser(for: descriptor, using: params)
        self.browser = browser

        browser.stateUpdateHandler = { [weak self] state in
            Task { @MainActor in
                switch state {
                case .ready:
                    self?.isSearching = true
                case .failed, .cancelled:
                    self?.isSearching = false
                default:
                    break
                }
            }
        }

        browser.browseResultsChangedHandler = { [weak self] results, _ in
            var found: [DiscoveredHost] = []
            for result in results {
                guard case let .service(name, _, _, _) = result.endpoint else { continue }
                var resText = "1620×1215"
                var tls = true
                var fp = ""
                if case let .bonjour(txt) = result.metadata {
                    if let r = txt["res"] { resText = r }
                    if let t = txt["tls"] { tls = (t != "0") }
                    if let f = txt["fp"] { fp = f }
                }
                found.append(DiscoveredHost(
                    id: "\(name)-\(fp)",
                    name: name,
                    endpoint: result.endpoint,
                    resolutionText: resText,
                    tlsEnabled: tls,
                    fingerprint: fp
                ))
            }
            Task { @MainActor in
                self?.hosts = found.sorted { $0.name < $1.name }
            }
        }

        browser.start(queue: queue)
    }

    func stop() {
        browser?.cancel()
        browser = nil
        isSearching = false
    }
}
