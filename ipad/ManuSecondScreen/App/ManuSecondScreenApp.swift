import SwiftUI

@main
struct ManuSecondScreenApp: App {
    @StateObject private var connection = ConnectionManager()
    @StateObject private var discovery = HostDiscoveryService()

    var body: some Scene {
        WindowGroup {
            TabView {
                HomeView(connection: connection, discovery: discovery)
                    .tabItem {
                        Label("Startseite", systemImage: "display.2")
                    }

                SettingsView(connection: connection)
                    .tabItem {
                        Label("Einstellungen", systemImage: "slider.horizontal.3")
                    }
            }
            .fullScreenCover(isPresented: $connection.isShowingMonitor) {
                MonitorView(connection: connection)
            }
        }
    }
}
