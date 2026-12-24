import AVFoundation
import SwiftUI
import UIKit

struct MonitorView: View {
    @ObservedObject var connection: ConnectionManager
    @State private var showOverlay = true
    @State private var isDragging = false

    var body: some View {
        GeometryReader { geo in
            ZStack(alignment: .top) {
                Color.black.ignoresSafeArea()

                VideoDisplaySurface(decoder: connection.decoder)
                    .ignoresSafeArea()
                    .contentShape(Rectangle())
                    .gesture(
                        DragGesture(minimumDistance: 0, coordinateSpace: .local)
                            .onChanged { value in
                                let nx = value.location.x / max(geo.size.width, 1)
                                let ny = value.location.y / max(geo.size.height, 1)
                                if !isDragging {
                                    isDragging = true
                                    connection.sendInput(type: .pointerDown, button: 1, normalizedX: nx, normalizedY: ny)
                                } else {
                                    connection.sendInput(type: .pointerMove, button: 1, normalizedX: nx, normalizedY: ny)
                                }
                            }
                            .onEnded { value in
                                let nx = value.location.x / max(geo.size.width, 1)
                                let ny = value.location.y / max(geo.size.height, 1)
                                isDragging = false
                                connection.sendInput(type: .pointerUp, button: 1, normalizedX: nx, normalizedY: ny)
                            }
                    )
                    .onTapGesture(count: 3) {
                        showOverlay.toggle()
                    }

                if showOverlay {
                    hudBar
                        .padding(.top, 14)
                        .padding(.horizontal, 18)
                }
            }
        }
        .statusBarHidden(true)
        .persistentSystemOverlays(.hidden)
        .onAppear {
            UIApplication.shared.isIdleTimerDisabled = true
        }
        .onDisappear {
            UIApplication.shared.isIdleTimerDisabled = false
        }
    }

    private var hudBar: some View {
        HStack(spacing: 14) {
            Circle()
                .fill(connection.state.isConnected ? Color.green : Color.orange)
                .frame(width: 8, height: 8)

            Text(connection.state.label)
                .font(.caption.weight(.medium))

            Divider().frame(height: 14)

            Text("\(connection.stats.currentFPS) FPS")
                .font(.caption.monospacedDigit())

            Text(String(format: "%.1f ms", connection.stats.latencyMs))
                .font(.caption.monospacedDigit())
                .foregroundStyle(.secondary)

            Divider().frame(height: 14)

            Button {
                showOverlay = false
            } label: {
                Image(systemName: "eye.slash")
                    .font(.caption)
            }
            .accessibilityLabel("Leiste ausblenden (3x tippen zum Einblenden)")

            Button(role: .destructive) {
                connection.disconnect()
            } label: {
                Text("Trennen")
                    .font(.caption.weight(.semibold))
            }
        }
        .padding(.horizontal, 16)
        .padding(.vertical, 9)
        .background(.ultraThinMaterial)
        .clipShape(Capsule())
    }
}

private struct VideoDisplaySurface: UIViewRepresentable {
    let decoder: H264StreamDecoder

    func makeUIView(context: Context) -> DisplayLayerUIView {
        let view = DisplayLayerUIView()
        decoder.displayLayer = view.displayLayer
        return view
    }

    func updateUIView(_ uiView: DisplayLayerUIView, context: Context) {
        decoder.displayLayer = uiView.displayLayer
    }
}

private final class DisplayLayerUIView: UIView {
    override class var layerClass: AnyClass { AVSampleBufferDisplayLayer.self }

    var displayLayer: AVSampleBufferDisplayLayer {
        layer as! AVSampleBufferDisplayLayer
    }

    override init(frame: CGRect) {
        super.init(frame: frame)
        backgroundColor = .black
        displayLayer.videoGravity = .resizeAspect
    }

    required init?(coder: NSCoder) {
        fatalError("init(coder:) has not been implemented")
    }
}
