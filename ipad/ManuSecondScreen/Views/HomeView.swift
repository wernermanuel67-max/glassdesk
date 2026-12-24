import SwiftUI

struct HomeView: View {
    @ObservedObject var connection: ConnectionManager
    @ObservedObject var discovery: HostDiscoveryService

    @State private var selectedHost: DiscoveredHost?

    var body: some View {
        NavigationStack {
            ScrollView {
                VStack(spacing: 28) {
                    headerCard
                    discoveredHostsSection
                    manualConnectSection
                }
                .padding(24)
                .frame(maxWidth: 680)
                .frame(maxWidth: .infinity)
            }
            .background(Color(.systemGroupedBackground))
            .navigationTitle("Manu Second Screen")
            .onAppear { discovery.start() }
        }
    }

    private var headerCard: some View {
        VStack(spacing: 16) {
            Image(systemName: "display.2")
                .font(.system(size: 52, weight: .light))
                .foregroundStyle(.tint)

            Text("Manu Second Screen")
                .font(.title2.weight(.semibold))

            statusBadge

            Button {
                if connection.state.isConnected {
                    connection.isShowingMonitor = true
                } else if let host = selectedHost ?? discovery.hosts.first {
                    connection.connect(to: host)
                } else {
                    connection.connectManual()
                }
            } label: {
                Text(connection.state.isConnected ? "Monitor öffnen" : "Verbinden")
                    .font(.headline)
                    .frame(maxWidth: 260)
                    .padding(.vertical, 12)
            }
            .buttonStyle(.borderedProminent)
            .clipShape(RoundedRectangle(cornerRadius: 12, style: .continuous))
            .disabled(!connection.state.isConnected && discovery.hosts.isEmpty && connection.settings.manualHost.isEmpty)
        }
        .padding(28)
        .frame(maxWidth: .infinity)
        .background(Color(.secondarySystemGroupedBackground))
        .clipShape(RoundedRectangle(cornerRadius: 20, style: .continuous))
    }

    private var statusBadge: some View {
        HStack(spacing: 8) {
            Circle()
                .fill(statusColor)
                .frame(width: 9, height: 9)
            Text(connection.state.label)
                .font(.subheadline)
                .foregroundStyle(.secondary)
        }
        .padding(.horizontal, 14)
        .padding(.vertical, 6)
        .background(Color(.tertiarySystemGroupedBackground))
        .clipShape(Capsule())
    }

    private var statusColor: Color {
        switch connection.state {
        case .connected: return .green
        case .connecting, .reconnecting: return .orange
        case .error: return .red
        case .disconnected: return .secondary
        }
    }

    private var discoveredHostsSection: some View {
        VStack(alignment: .leading, spacing: 12) {
            HStack {
                Text("Gefundene PCs im WLAN")
                    .font(.headline)
                Spacer()
                if discovery.isSearching {
                    ProgressView().scaleEffect(0.8)
                }
            }

            if discovery.hosts.isEmpty {
                HStack(spacing: 12) {
                    Image(systemName: "wifi")
                        .foregroundStyle(.secondary)
                    Text("Suche nach Manu Second Screen Servern …")
                        .font(.subheadline)
                        .foregroundStyle(.secondary)
                }
                .padding(18)
                .frame(maxWidth: .infinity, alignment: .leading)
                .background(Color(.secondarySystemGroupedBackground))
                .clipShape(RoundedRectangle(cornerRadius: 16, style: .continuous))
            } else {
                VStack(spacing: 0) {
                    ForEach(discovery.hosts) { host in
                        Button {
                            selectedHost = host
                            connection.connect(to: host)
                        } label: {
                            HStack(spacing: 14) {
                                Image(systemName: "desktopcomputer")
                                    .font(.title3)
                                    .foregroundStyle(.tint)
                                VStack(alignment: .leading, spacing: 3) {
                                    Text(host.name)
                                        .font(.body.weight(.medium))
                                        .foregroundStyle(.primary)
                                    Text("\(host.resolutionText) • \(host.tlsEnabled ? "TLS gesichert" : "Unverschlüsselt")")
                                        .font(.caption)
                                        .foregroundStyle(.secondary)
                                }
                                Spacer()
                                Image(systemName: "chevron.right")
                                    .font(.caption.weight(.semibold))
                                    .foregroundStyle(.tertiary)
                            }
                            .padding(16)
                        }
                        if host.id != discovery.hosts.last?.id {
                            Divider().padding(.leading, 48)
                        }
                    }
                }
                .background(Color(.secondarySystemGroupedBackground))
                .clipShape(RoundedRectangle(cornerRadius: 16, style: .continuous))
            }
        }
    }

    private var manualConnectSection: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text("Manuelle Verbindung (IP-Adresse)")
                .font(.headline)

            HStack(spacing: 12) {
                TextField("z. B. 192.168.178.42", text: $connection.settings.manualHost)
                    .keyboardType(.decimalPad)
                    .textFieldStyle(.roundedBorder)
                Button("Verbinden") {
                    connection.connectManual()
                }
                .buttonStyle(.bordered)
                .disabled(connection.settings.manualHost.trimmingCharacters(in: .whitespaces).isEmpty)
            }
            .padding(16)
            .background(Color(.secondarySystemGroupedBackground))
            .clipShape(RoundedRectangle(cornerRadius: 16, style: .continuous))
        }
    }
}
