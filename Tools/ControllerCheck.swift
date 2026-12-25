// A real-time two-paddle check. Compile the iPhone link and wire unchanged on macOS.
// Only target the uniquely named, loopback-only service launched by test-phones.sh.
import Foundation

private struct CheckFailure: Error, CustomStringConvertible {
    let description: String
    init(_ message: String) { description = message }
}

@MainActor
private final class Phone {
    let index: Int
    let name: String
    let code: UInt16
    var link: PaddleLink!
    var problem: CheckFailure?
    var stream: UInt64?
    var board: Scoreboard?
    var contacts = 0
    var flat = false
    var liftPhone = false
    var misses = 0
    var points = 0
    var transmitting = true
    private var joining = false
    private var generation = 0
    private var strokes: [TimeInterval] = []
    private var lastSample: TimeInterval = 0
    var phase: MatchPhase? { board?.phase }

    init(index: Int, name: String, code: UInt16) {
        self.index = index
        self.name = name
        self.code = code
    }

    func start() {
        let current = generation
        link = PaddleLink { [weak self] event in
            guard let self, generation == current else { return }
            switch event {
            case let .courts(courts):
                guard !joining, let court = courts.first(where: { $0.name == name }) else { return }
                joining = true
                link.join(courtID: court.id, code: code, phoneName: "Paddle-000000000000000\(index)")
            case let .connected(slot, number):
                if Int(slot) != index { problem = CheckFailure("Controller \(index) assigned to slot \(slot)") }
                stream = number
            case let .state(update):
                print("P\(index+1) \(update.phase), \(update.ownScore)–\(update.otherScore)")
                board = update
            case let .gripFlat(tilted):
                liftPhone = tilted
            case let .feedback(kind, strength, sharpness):
                if kind == .contact {
                    contacts += 1
                    if !(strength > 0 && strength <= 1 && sharpness >= 0 && sharpness <= 1) {
                        problem = CheckFailure("Invalid contact")
                    }
                }
                if kind == .miss { misses += 1 }
                if kind == .pointWon || kind == .pointLost { points += 1 }
                print("P\(index+1) haptic \(kind) \(strength) \(sharpness)")
            case let .refused(reason): problem = CheckFailure("Unexpected refusal \(reason)")
            case let .failed(message), let .browserFailed(message): problem = CheckFailure(message)
            case .reconnecting: problem = CheckFailure("Unplanned reconnect")
            }
        }
        link.startBrowsing()
    }

    func stop() {
        generation += 1
        link?.shutdown()
        link = nil
        joining = false
        stream = nil
        board = nil
        flat = false
        liftPhone = false
        strokes.removeAll()
    }

    func tap(_ action: PaddleButton) throws {
        guard let stream else { throw CheckFailure("Tap without a stream") }
        link.press(action, in: stream)
    }

    func swing(after delay: TimeInterval) {
        strokes.append(ProcessInfo.processInfo.systemUptime + delay)
    }

    func pump() throws {
        if let problem { throw problem }
        guard let stream, transmitting else { return }
        let now = ProcessInfo.processInfo.systemUptime
        guard now - lastSample >= 0.0095 else { return }
        lastSample = now
        // Triangular velocity. Upright, screen facing the player. The phone sends
        // the unconverted Core Motion reading, including its raw sign.
        var acceleration: Float = 0
        for start in strokes {
            let t = now - start
            if t >= 0 && t < 0.24 { acceleration += t < 0.12 ? 2.1 : -2.1 }
        }
        let s = Float(0.5).squareRoot()
        let sample = MotionSample(time: now, attitudeX: flat ? 0 : s, attitudeY: 0, attitudeZ: 0, attitudeW: flat ? 1 : s,
                                  rotationRateX: 0, rotationRateY: 0, rotationRateZ: 0,
                                  userAccelerationX: 0, userAccelerationY: 0, userAccelerationZ: acceleration)
        link.sendMotion(sample, in: stream)
    }
}

@main
@MainActor
struct ControllerCheck {
    private static var phones: [Phone] = []

    static func main() async {
        do {
            guard let suffix = ProcessInfo.processInfo.environment["RALLY_TEST_ID"], suffix.count == 12,
                  let digits = ProcessInfo.processInfo.environment["RALLY_TEST_DIGITS"], let code = UInt16(digits)
            else { throw CheckFailure("Start this check with Scripts/test-phones.sh") }
            let count = CommandLine.arguments.contains("solo") ? 1 : 2
            phones = (0..<count).map { Phone(index: $0, name: "Solis QA \(suffix)", code: code) }
            try await play()
            phones.forEach { $0.stop() }
            try await Task.sleep(for: .milliseconds(300))
            print("PASS – \(count) live Swift link(s)")
        } catch {
            phones.forEach { $0.stop() }
            print("FAIL – \(error)")
            exit(1)
        }
    }

    private static func wait(_ message: String, timeout: TimeInterval = 3, until ready: () -> Bool) async throws {
        let deadline = ProcessInfo.processInfo.systemUptime + timeout
        while !ready() {
            if ProcessInfo.processInfo.systemUptime > deadline { throw CheckFailure("Timed out waiting for \(message)") }
            try phones.forEach { try $0.pump() }
            try await Task.sleep(for: .milliseconds(5))
        }
    }

    private static func advance(_ seconds: Double) async throws {
        let end = ProcessInfo.processInfo.systemUptime + seconds
        try await wait("samples", timeout: seconds + 1) { ProcessInfo.processInfo.systemUptime >= end }
    }

    private static func join(_ phone: Phone) async throws {
        phone.flat = true
        phone.start()
        try await wait("Bonjour, Welcome and grip prompt on P\(phone.index + 1)", timeout: 8) { phone.phase == .recentre }
        try await wait("phone tilt warning") { phone.liftPhone }
        try await advance(0.1)
        try phone.tap(.recentre)
        try await advance(0.15)
        guard phone.phase == .recentre else { throw CheckFailure("Flat grip accepted") }
        phone.flat = false
        try await wait("upright grip prompt") { !phone.liftPhone }
        try await advance(0.2)
        try phone.tap(.recentre)
        try await wait("grip") { phone.phase != .recentre }
    }

    private static func serve(_ phone: Phone) async throws {
        let contacts = phone.contacts
        try await advance(0.45)
        try phone.tap(.main)
        try await wait("toss") { phone.phase == .rally }
        // The phone gesture starts before its velocity peak is recognised.
        // Exercise both sides of the drop through the same live motion link.
        let delay = ProcessInfo.processInfo.environment["RALLY_TEST_SERVE_DELAY"] ?? "0.70"
        guard let seconds = TimeInterval(delay), (0...1).contains(seconds) else {
            throw CheckFailure("Expected RALLY_TEST_SERVE_DELAY between 0 and 1 second")
        }
        phone.swing(after: seconds)
        try await wait("serve contact", timeout: 1.5) { phone.contacts > contacts }
    }

    private static func play() async throws {
        let first = phones[0]
        for phone in phones { try await join(phone) }
        try await wait("serve prompt after calibration") { first.phase == .serve }
        try await advance(0.4)
        try first.tap(.pause)
        try await wait("pause") { phones.allSatisfy { $0.phase == .paused } }
        try await advance(0.4)
        try first.tap(.pause)
        try await wait("resume") { first.phase == .serve }
        try await serve(first)
        try await wait("first point", timeout: 6) { first.points == 1 }
        try await advance(0.3)
        guard first.contacts == 1, first.points == 1 else { throw CheckFailure("Feedback repeated") }
        guard phones.count == 2 else { return }
        let second = phones[1]
        guard second.misses == 0 else { throw CheckFailure("Miss haptic while the receiver was still") }
        guard first.board?.ownScore == 1, second.board?.otherScore == 1, second.points == 1 else {
            throw CheckFailure("Asymmetric score after serve")
        }
        second.stop()
        try await wait("pause on P2 departure") { first.phase == .paused }
        try await advance(0.35)
        try await join(second)
        try await wait("restored P2 score") { second.phase == .paused && second.board?.otherScore == 1 }
        try second.tap(.pause)
        try await wait("same game after rejoining") { first.phase == .serve && first.board?.ownScore == 1 }
        second.transmitting = false
        try await wait("sensor interruption without closing the link", timeout: 1) {
            first.phase == .paused && second.phase == .recentre
        }
        second.transmitting = true
        try await advance(0.2)
        guard second.phase == .recentre else { throw CheckFailure("Stale grip survived motion gap") }
        try second.tap(.recentre)
        try await wait("new reference") { second.phase == .paused }
        // Both go to the background. The second player rejoins first.
        first.stop()
        second.stop()
        try await advance(0.35)
        try await join(second)
        try await join(first)
        try await wait("both seats and scores in reverse order") {
            first.phase == .paused && second.phase == .paused &&
            first.board?.ownScore == 1 && second.board?.otherScore == 1
        }
        try first.tap(.pause)
        try await wait("resumed after new grip") { first.phase == .serve }
        try await serve(first)
        try await wait("two clear and game over", timeout: 8) {
            first.phase == .result && second.phase == .result
        }
        guard first.board?.ownScore == 2, second.board?.otherScore == 2, first.contacts == 2,
              first.points == 2, second.points == 2 else { throw CheckFailure("Wrong result or feedback count") }
        try second.tap(.main)
        try await wait("rematch with reset scores and the loser serving") {
            second.phase == .serve && first.board?.ownScore == 0 && second.board?.otherScore == 0
        }
        try await serve(second)
        // This serve reaches the end line about 0.87 s after it is struck. The swing peaks 0.12 s after it starts.
        first.swing(after: 0.70)
        try await wait("return from the receiving phone", timeout: 2) { first.contacts == 3 }
    }
}
