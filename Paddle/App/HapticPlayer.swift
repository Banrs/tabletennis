import CoreHaptics
import Foundation

/// A brush and a drive with equal force must still feel different. Quantise
/// both axes once so contact never needs to construct a pattern mid-rally.
struct ContactPulse: Hashable, Sendable {
    private static let forces = 10
    private static let edges = 3
    private let force: Int
    private let edge: Int
    var intensity: Float { Float(force) / Float(Self.forces) }
    var sharpness: Float { Float(edge) / Float(Self.edges) }

    private init(force: Int, edge: Int) {
        self.force = force
        self.edge = edge
    }

    init?(strength: Float, sharpness: Float) {
        guard strength.isFinite, strength > 0, sharpness.isFinite else { return nil }
        let force = Int((min(strength, 1) * Float(Self.forces)).rounded())
        let edge = Int((max(0, min(sharpness, 1)) * Float(Self.edges)).rounded())
        self.init(force: max(1, force), edge: edge)
    }

    static let bank = (1...forces).flatMap { force in
        (0...edges).map { ContactPulse(force: force, edge: $0) }
    }
}

/// Warm a short bank of impacts while pairing. The contact path then only
/// selects a player and starts it. The link has already rejected duplicate IDs.
@MainActor
final class HapticPlayer {
    private var engine: CHHapticEngine?
    private var engineRunning = false
    private var suspended = false
    private var impacts: [ContactPulse: any CHHapticPatternPlayer] = [:]

    func start() {
        suspended = false
        if engine != nil {
            if !engineRunning { restartEngine() }
            return
        }

        guard CHHapticEngine.capabilitiesForHardware().supportsHaptics else { return }
        do {
            let engine = try CHHapticEngine()
            engine.playsHapticsOnly = true
            engine.isAutoShutdownEnabled = false
            engine.stoppedHandler = { @Sendable [weak self] reason in
                Task { @MainActor [weak self] in
                    self?.engineStopped(reason: reason)
                }
            }
            engine.resetHandler = { @Sendable [weak self] in
                Task { @MainActor [weak self] in
                    self?.engineReset()
                }
            }
            try engine.start()
            self.engine = engine
            engineRunning = true
            prepareImpacts()
        } catch {
            engine = nil
            engineRunning = false
        }
    }

    func suspend() {
        suspended = true
        engineRunning = false
        impacts.removeAll(keepingCapacity: true)
        engine?.stop(completionHandler: nil)
    }

    private func prepareImpacts() {
        guard let engine, !suspended else { return }
        impacts.removeAll(keepingCapacity: true)
        for pulse in ContactPulse.bank {
            let events = Self.makeEvents(kind: .contact, strength: pulse.intensity, sharpness: pulse.sharpness)
            if let pattern = try? CHHapticPattern(events: events, parameters: []) {
                impacts[pulse] = try? engine.makePlayer(with: pattern)
            }
        }
    }

    func play(kind: FeedbackKind, strength: Float, sharpness: Float) {
        guard !suspended, let engine, strength.isFinite, strength > 0, sharpness.isFinite else { return }
        if !engineRunning { restartEngine() }
        guard engineRunning else { return }
        let intensity = min(max(strength, 0), 1)
        let crispness = min(max(sharpness, 0), 1)
        do {
            if kind == .contact, let pulse = ContactPulse(strength: intensity, sharpness: crispness),
               let impact = impacts[pulse] {
                try impact.start(atTime: CHHapticTimeImmediate)
                return
            }
            let events = Self.makeEvents(kind: kind, strength: intensity, sharpness: crispness)
            let pattern = try CHHapticPattern(events: events, parameters: [])
            let player = try engine.makePlayer(with: pattern)
            try player.start(atTime: CHHapticTimeImmediate)
        } catch {
            // Haptics are best effort; the match controls keep working without them.
        }
    }

    private func engineStopped(reason: CHHapticEngine.StoppedReason) {
        engineRunning = false
        guard !suspended, reason != .applicationSuspended else { return }
        restartEngine()
    }

    private func engineReset() {
        engineRunning = false
        guard !suspended else { return }
        restartEngine()
    }

    private func restartEngine() {
        guard let engine else { return }
        do {
            try engine.start()
            engineRunning = true
            prepareImpacts()
        } catch {
            engineRunning = false
        }
    }

    private static func makeEvents(kind: FeedbackKind, strength: Float, sharpness: Float) -> [CHHapticEvent] {
        func tap(at time: TimeInterval, intensity: Float, sharpness: Float) -> CHHapticEvent {
            CHHapticEvent(
                eventType: .hapticTransient,
                parameters: [
                    CHHapticEventParameter(parameterID: .hapticIntensity, value: intensity),
                    CHHapticEventParameter(parameterID: .hapticSharpness, value: sharpness),
                ],
                relativeTime: time
            )
        }

        switch kind {
        case .contact:
            return [tap(at: 0, intensity: strength, sharpness: sharpness)]
        case .bounce:
            return [tap(at: 0, intensity: strength * 0.55, sharpness: sharpness)]
        case .miss:
            return [tap(at: 0, intensity: strength * 0.35, sharpness: 0)]
        case .pointWon:
            return [
                tap(at: 0, intensity: strength * 0.75, sharpness: sharpness),
                tap(at: 0.12, intensity: strength, sharpness: sharpness),
            ]
        case .pointLost:
            return [
                tap(at: 0, intensity: strength, sharpness: sharpness),
                tap(at: 0.16, intensity: strength * 0.45, sharpness: 0),
            ]
        case .yourServe:
            return [
                tap(at: 0, intensity: strength, sharpness: sharpness),
                tap(at: 0.09, intensity: strength * 0.7, sharpness: sharpness),
                tap(at: 0.18, intensity: strength, sharpness: sharpness),
            ]
        }
    }
}
