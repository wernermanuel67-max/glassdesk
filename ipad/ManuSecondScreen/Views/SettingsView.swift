import SwiftUI

struct SettingsView: View {
    @ObservedObject var connection: ConnectionManager

    var body: some View {
        NavigationStack {
            Form {
                Section("Anzeige") {
                    Picker("Auflösung", selection: $connection.settings.resolution) {
                        ForEach(ResolutionPreset.allCases) { preset in
                            Text(preset.rawValue).tag(preset)
                        }
                    }

                    Picker("Bildrate (FPS)", selection: $connection.settings.targetFPS) {
                        Text("30 FPS").tag(UInt16(30))
                        Text("60 FPS").tag(UInt16(60))
                    }

                    Picker("Streaming-Qualität", selection: $connection.settings.quality) {
                        ForEach(QualityPreset.allCases) { q in
                            Text(q.rawValue).tag(q)
                        }
                    }
                    .onChange(of: connection.settings.quality) { _ in
                        connection.applyLiveSettings()
                    }
                }

                Section("Verbindung") {
                    Toggle("Automatisch wiederverbinden", isOn: $connection.settings.autoReconnect)
                    Toggle("TLS-Verschlüsselung", isOn: $connection.settings.useTLS)
                    HStack {
                        Text("Standard-Port")
                        Spacer()
                        Text("\(connection.settings.manualPort)")
                            .foregroundStyle(.secondary)
                            .monospacedDigit()
                    }
                }

                Section("Live-Diagnose") {
                    HStack {
                        Text("Status")
                        Spacer()
                        Text(connection.state.label)
                            .foregroundStyle(.secondary)
                    }
                    HStack {
                        Text("Latenz")
                        Spacer()
                        Text(String(format: "%.1f ms", connection.stats.latencyMs))
                            .foregroundStyle(.secondary)
                            .monospacedDigit()
                    }
                    HStack {
                        Text("Aktuelle FPS")
                        Spacer()
                        Text("\(connection.stats.currentFPS)")
                            .foregroundStyle(.secondary)
                            .monospacedDigit()
                    }
                }

                Section("Über die Software") {
                    HStack {
                        Text("App")
                        Spacer()
                        Text("Manu Second Screen")
                            .foregroundStyle(.secondary)
                    }
                    HStack {
                        Text("Version")
                        Spacer()
                        Text("1.0.0 (CachyOS Edition)")
                            .foregroundStyle(.secondary)
                    }
                    HStack {
                        Text("Tipp im Vollbild")
                        Spacer()
                        Text("3× tippen für HUD")
                            .foregroundStyle(.secondary)
                    }
                }
            }
            .navigationTitle("Einstellungen")
        }
    }
}
