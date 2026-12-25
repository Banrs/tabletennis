import SwiftUI

@main
struct PaddleApp: App {
    @StateObject private var model = PaddleModel()
    @Environment(\.scenePhase) private var scenePhase

    var body: some Scene {
        WindowGroup {
            RootView(model: model)
                .task {
                    model.becameActive()
                }
                .onChange(of: scenePhase) { _, newPhase in
                    switch newPhase {
                    case .active:
                        model.becameActive()
                    case .background:
                        model.wentToBackground()
                    default:
                        break
                    }
                }
        }
    }
}
