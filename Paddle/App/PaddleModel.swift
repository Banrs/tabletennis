import Combine
import Foundation
import UIKit

/// The Mac decides which actions are currently legal. The primary pad stays
/// inert during the rally so a natural squeeze can't toss the next ball.
struct PaddleControls: Equatable {
    var phase: MatchPhase
    var flat = false
    var primary: PaddleButton? {
        switch phase {
        case .recentre: flat ? nil : .recentre
        case .serve, .result: .main
        case .paused: .pause
        case .waiting, .rally: nil
        }
    }
    var canReset: Bool { [.waiting, .serve, .paused, .result].contains(phase) }
    var canPause: Bool { [.serve, .waiting, .rally].contains(phase) }
}

/// A second tap on the large pad must not trigger its next action when the
/// phase changes. The separate Pause button can still stop a toss immediately.
struct PaddleTapGuard {
    private var lastTap: TimeInterval = -.infinity
    private var lastPause: TimeInterval = -.infinity

    mutating func accept(_ button: PaddleButton, at time: TimeInterval, interrupt: Bool = false) -> Bool {
        let previous = interrupt && button == .pause ? lastPause : lastTap
        guard time - previous > 0.28 else { return false }
        lastTap = time
        if button == .pause { lastPause = time }
        return true
    }
}

/// An explicit Rejoin on this phone can reuse the same court for two minutes.
/// Kept only in memory. Never send the user's device name to the court.
struct CourtPass {
    let court: CourtInfo
    let alias: String
    let code: UInt16
    var expires: TimeInterval = 0

    func valid(for next: CourtInfo, at time: TimeInterval) -> Bool {
        next.id == court.id && time < expires
    }
}

@MainActor
final class PaddleModel: ObservableObject {
    enum Route: Equatable {
        case courts
        case code(CourtInfo)
        case paddle
    }

    enum LinkStatus: Equatable {
        case idle
        case connecting
        case connected
        case reconnecting
    }

    @Published private(set) var courts: [CourtInfo] = []
    @Published private(set) var browserMessage: String?
    @Published private(set) var route: Route = .courts
    @Published private(set) var failureMessage: String?
    @Published private(set) var linkStatus: LinkStatus = .idle
    @Published private(set) var scoreboard = Scoreboard()
    @Published private(set) var sensorIssue = false
    @Published private(set) var flat = false
    @Published private(set) var hasState = false
    @Published private(set) var rejoinID: String?
    @Published private(set) var vibration: Bool

    private var pass: CourtPass?
    private let haptics = HapticPlayer()
    private let preferences: UserDefaults
    private let motion = MotionSampler()
    private var active = false
    private var link: PaddleLink?
    private var epoch: UInt64 = 0
    private var stream: UInt64?
    private var taps = PaddleTapGuard()
    private var expiry: Task<Void, Never>?
    private var uptime: TimeInterval { ProcessInfo.processInfo.systemUptime }

    init(preferences: UserDefaults = .standard) {
        self.preferences = preferences
        vibration = !preferences.bool(forKey: "paddleMute")
    }

    var connecting: Bool { linkStatus == .connecting }
    var controls: PaddleControls? {
        guard linkStatus == .connected, hasState, !sensorIssue else { return nil }
        return PaddleControls(phase: scoreboard.phase, flat: flat && scoreboard.phase == .recentre)
    }

    // MARK: App lifecycle

    func becameActive() {
        guard !active else { return }
        active = true
        #if DEBUG
        if let screen = UserDefaults.standard.string(forKey: "screen") { return rehearse(screen) }
        #endif
        browse()
    }

    func wentToBackground() {
        guard active else { return }
        active = false
        // Dropping the session also pauses the Mac. Start a fresh Core Motion
        // reference frame and calibrate it when the user chooses Rejoin.
        if route == .paddle, !sensorIssue {
            pass?.expires = uptime + 120
        } else {
            pass = nil
        }
        disconnect()
    }

    func leave() {
        pass = nil
        disconnect()
        if active { browse() }
    }

    private func disconnect() {
        epoch &+= 1
        expiry?.cancel()
        expiry = nil
        stopMotion()
        link?.shutdown()
        link = nil
        courts = []
        browserMessage = nil
        failureMessage = nil
        rejoinID = nil
        sensorIssue = false
        linkStatus = .idle
        scoreboard = Scoreboard()
        route = .courts
    }

    private func browse() {
        let generation = epoch
        let fresh = PaddleLink { [weak self] event in
            guard let self, active, generation == epoch else { return }
            handle(event)
        }
        link = fresh
        if let pass, pass.valid(for: pass.court, at: uptime) {
            rejoinID = pass.court.id
            let interval = pass.expires - uptime
            expiry = Task { [weak self] in
                do { try await Task.sleep(for: .seconds(interval)) } catch { return }
                self?.rejoinID = nil
                self?.pass = nil
            }
        } else {
            pass = nil
        }
        fresh.startBrowsing()
    }

    // MARK: Actions

    func setVibration(_ enabled: Bool) {
        guard enabled != vibration else { return }
        preferences.set(!enabled, forKey: "paddleMute")
        vibration = enabled
        guard stream != nil, !sensorIssue else { return }
        if enabled { haptics.start() } else { haptics.suspend() }
    }

    func selectCourt(_ court: CourtInfo) {
        guard !connecting else { return }
        expiry?.cancel()
        rejoinID = nil
        failureMessage = nil
        route = .code(court)
        if let pass, pass.valid(for: court, at: uptime) {
            connect(pass)
        } else {
            pass = nil
        }
    }

    static func digits(_ input: String) -> String {
        String(input.filter { $0.isASCII && $0.isNumber }.prefix(4))
    }

    func join(codeString: String) {
        guard case let .code(court) = route, !connecting, codeString.count == 4,
              Self.digits(codeString) == codeString, let code = UInt16(codeString) else { return }
        let alias = "Paddle-" + UUID().uuidString.prefix(16)
        connect(CourtPass(court: court, alias: alias, code: code))
    }

    private func connect(_ ticket: CourtPass) {
        pass = ticket
        failureMessage = nil
        linkStatus = .connecting
        link?.join(courtID: ticket.court.id, code: ticket.code, phoneName: ticket.alias)
    }

    func pressMain() {
        if let button = controls?.primary { press(button) }
    }

    func pressPause() {
        if controls?.canPause == true { press(.pause, interrupt: true) }
    }

    func pressRecentre() {
        if controls?.canReset == true { press(.recentre) }
    }

    private func press(_ button: PaddleButton, interrupt: Bool = false) {
        guard let stream, taps.accept(button, at: uptime, interrupt: interrupt) else { return }
        link?.press(button, in: stream)
    }

    // MARK: Events

    private func problem(_ message: String) {
        stopMotion()
        linkStatus = .idle
        failureMessage = message
        route = pass.map { .code($0.court) } ?? .courts
        pass = nil
        announce(message)
    }

    private func handle(_ event: LinkEvent) {
        switch event {
        case let .courts(found):
            courts = found
            browserMessage = nil
        case let .browserFailed(message):
            browserMessage = message
        case let .connected(slot, number):
            guard connecting || linkStatus == .reconnecting, let link else { return }
            let returning = linkStatus == .reconnecting
            stream = number
            taps = PaddleTapGuard()
            linkStatus = .connected
            hasState = false
            if !returning || scoreboard.slot != slot { scoreboard = Scoreboard(slot: slot) }
            route = .paddle
            UIApplication.shared.isIdleTimerDisabled = true
            let generation = epoch
            sensorIssue = !motion.start(onError: { [weak self] in
                guard let self, epoch == generation, stream == number else { return }
                sensorIssue = true
                motion.stop()
                haptics.suspend()
            }, onSample: { sample in
                link.sendMotion(sample, in: number)
            })
            if vibration, !sensorIssue { haptics.start() }
            if returning { announce("Reconnected") }
        case let .refused(reason):
            problem(reason.message)
        case .reconnecting:
            guard linkStatus == .connected else { return }
            linkStatus = .reconnecting
            stopMotion()
            announce("Connection lost. Reconnecting.")
        case let .failed(message):
            problem(message)
        case let .state(board):
            guard linkStatus == .connected else { return }
            let changed = !hasState || board.phase != scoreboard.phase
            scoreboard = board
            hasState = true
            if changed { announce("\(board.announcement). \(board.scoreText)") }
        case let .gripFlat(tilted):
            guard linkStatus == .connected else { return }
            flat = tilted
            if scoreboard.phase == .recentre {
                announce(tilted ? "Lift your phone upright with the screen facing you." : "Ready. Tap to set your grip.")
            }
        case let .feedback(kind, strength, sharpness):
            guard linkStatus == .connected, vibration, !sensorIssue else { return }
            haptics.play(kind: kind, strength: strength, sharpness: sharpness)
        }
    }

    private func stopMotion() {
        stream = nil
        flat = false
        hasState = false
        motion.stop()
        haptics.suspend()
        UIApplication.shared.isIdleTimerDisabled = false
    }

    private func announce(_ message: String) {
        if UIAccessibility.isVoiceOverRunning {
            UIAccessibility.post(notification: .announcement, argument: message)
        }
    }

    #if DEBUG
    /// Inspect individual layouts without starting a browser or motion updates.
    private func rehearse(_ screen: String) {
        let court = CourtInfo(id: "demo", name: "Living Room Mac")
        switch screen {
        case "search": return
        case "courts": courts = [court]
        case "code": route = .code(court)
        case "wrong":
            route = .code(court)
            failureMessage = RefusalReason.wrongCode.message
        default:
            route = .paddle
            hasState = true
            sensorIssue = screen == "sensor"
            linkStatus = screen == "lost" ? .reconnecting : .connected
            let phase: MatchPhase = switch screen {
            case "recentre", "flat": .recentre
            case "waiting": .waiting
            case "serve": .serve
            case "paused": .paused
            case "result": .result
            default: .rally
            }
            flat = screen == "flat"
            scoreboard = Scoreboard(phase: phase, ownScore: phase == .result ? 7 : 5, otherScore: 3,
                                    slot: screen == "serve" ? 1 : 0)
        }
    }
    #endif
}

extension Scoreboard {
    var scoreText: String { "You \(ownScore), opponent \(otherScore)" }
    var announcement: String {
        switch phase {
        case .waiting: "Get ready"
        case .recentre: "Set your grip"
        case .serve: "Your serve"
        case .rally: "Ball in play"
        case .paused: "Paused"
        case .result: ownScore > otherScore ? "You won" : "Game over"
        }
    }
}

extension RefusalReason {
    var message: String {
        switch self {
        case .wrongCode: "That code didn’t match. Check the four digits on your Mac."
        case .full: "Both paddles are in use. Disconnect one to join."
        case .tooManyAttempts: "Too many attempts. Wait a minute and try again."
        case .wrongVersion: "Update TT Paddle and the game to matching versions."
        }
    }
}
