import Foundation
import Testing
@testable import Paddle

#if !targetEnvironment(simulator)
@Test @MainActor
func motionAfterJoining() async throws {
    let sampler = MotionSampler()
    try await confirmation("Received device motion off the main thread", expectedCount: 1...) { received in
        sampler.start { sample in
            #expect(!Thread.isMainThread)
            #expect(sample.isFinite)
            received()
        }
        defer { sampler.stop() }
        try await Task.sleep(for: .seconds(1))
    }
}
#endif

@Suite("Live paddle")
struct PaddleSessionTests {
    private func sample(_ time: Double) -> MotionSample {
        MotionSample(time: time, attitudeX: 0, attitudeY: 0, attitudeZ: 0, attitudeW: 1,
                     rotationRateX: 0, rotationRateY: 0, rotationRateZ: 0,
                     userAccelerationX: 0, userAccelerationY: 0, userAccelerationZ: 0)
    }

    @Test("Only the four most recent, ordered samples can be sent")
    func history() {
        var stream = PaddleStream(number: 8, session: 13, slot: 0)
        for index in 0..<100 {
            #expect(stream.append(sample(Double(index) * 0.01), from: 8) == true)
        }
        #expect(stream.samples.count == 4)
        #expect(stream.samples.first?.time == 0.96)
        #expect(stream.append(sample(0.99), from: 8) == false)
        #expect(stream.append(sample(0.6), from: 8) == false)
        #expect(stream.append(sample(.nan), from: 8) == false)
        #expect(stream.append(sample(1.00), from: 7) == false)
        #expect(stream.samples.last?.time == 0.99)
        #expect(stream.append(sample(1.75), from: 8) == true)
        #expect(stream.samples == [sample(1.75)])
    }

    @Test("Late states and another player's slot cannot rewind a new score")
    func scoreOrder() {
        var stream = PaddleStream(number: 3, session: 8, slot: 1)
        let initial = Scoreboard(phase: .rally, ownScore: 2, otherScore: 3, slot: 1)
        let next = Scoreboard(phase: .serve, ownScore: 3, otherScore: 3, slot: 1)
        #expect(stream.changed(initial, sequence: UInt32.max - 3) == true)
        #expect(stream.changed(initial, sequence: UInt32.max) == false)
        #expect(stream.changed(next, sequence: UInt32.max - 1) == false)
        #expect(stream.changed(Scoreboard(slot: 0), sequence: 7) == false)
        #expect(stream.changed(next, sequence: 1) == true)
        #expect(stream.changed(initial, sequence: UInt32.max) == false)
        #expect(stream.changed(initial, sequence: 1) == false)
        #expect(stream.changed(next, sequence: 3) == false)
    }

    @Test("Three copies still give one impact until the next stream")
    func feedback() {
        var first = PaddleStream(number: 3, session: 8, slot: 0)
        var second = PaddleStream(number: 4, session: 17, slot: 0)
        #expect(first.firstCopy(of: 41) == true)
        #expect(first.firstCopy(of: 42) == true)
        #expect(first.firstCopy(of: 41) == false)
        #expect(first.firstCopy(of: 41) == false)
        #expect(first.firstCopy(of: 42) == false)
        #expect(second.firstCopy(of: 41) == true)
    }

    @Test("The prepared bank keeps force and crispness independent")
    func contactPulses() throws {
        let drive = try #require(ContactPulse(strength: 0.72, sharpness: 0.84))
        let brush = try #require(ContactPulse(strength: 0.72, sharpness: 0.22))
        #expect(drive.intensity == brush.intensity)
        #expect(drive.sharpness > brush.sharpness)
        #expect(ContactPulse(strength: 0, sharpness: 1) == nil)
        #expect(ContactPulse(strength: .nan, sharpness: 0.5) == nil)
        #expect(ContactPulse(strength: 0.2, sharpness: .infinity) == nil)
        let bank = Set(ContactPulse.bank)
        #expect(bank.count == ContactPulse.bank.count)
        for force in 1...100 {
            for edge in 0...20 {
                let strength = Float(force) / 100
                let sharpness = Float(edge) / 20
                let pulse = try #require(ContactPulse(strength: strength, sharpness: sharpness))
                #expect(bank.contains(pulse))
                #expect(abs(pulse.intensity - strength) < 0.1)
                #expect(abs(pulse.sharpness - sharpness) < 0.17)
            }
        }
    }

    @Test("Paddle vibration persists on this device and begins enabled")
    @MainActor func vibrationPreference() throws {
        let name = "PaddleTests." + UUID().uuidString
        let prefs = try #require(UserDefaults(suiteName: name))
        defer { prefs.removePersistentDomain(forName: name) }
        let model = PaddleModel(preferences: prefs)
        #expect(model.vibration)
        model.setVibration(false)
        #expect(!PaddleModel(preferences: prefs).vibration)
        model.setVibration(true)
        #expect(PaddleModel(preferences: prefs).vibration)
    }

    @Test("Pause can interrupt a toss while pad double taps remain inert")
    func interruption() {
        var guardrail = PaddleTapGuard()
        #expect(guardrail.accept(.recentre, at: 0) == true)
        #expect(guardrail.accept(.main, at: 0.12) == false)
        #expect(guardrail.accept(.main, at: 0.32) == true)
        #expect(guardrail.accept(.pause, at: 0.4, interrupt: true) == true)
        #expect(guardrail.accept(.pause, at: 0.45, interrupt: true) == false)
        #expect(guardrail.accept(.pause, at: 0.56) == false)
        #expect(guardrail.accept(.pause, at: 0.85) == true)
        #expect(guardrail.accept(.main, at: 0.9) == false)
        #expect(guardrail.accept(.main, at: 1.3) == true)
        #expect(guardrail.accept(.main, at: 1.38) == false)
    }

    @Test("Only a deliberate tap on the correct phase sends a button")
    func prompts() {
        #expect(PaddleControls(phase: .recentre).primary == .recentre)
        #expect(PaddleControls(phase: .serve).primary == .main)
        #expect(PaddleControls(phase: .paused).primary == .pause)
        #expect(PaddleControls(phase: .result).primary == .main)
        #expect(PaddleControls(phase: .waiting).primary == nil)
        let live = PaddleControls(phase: .rally)
        #expect(live.primary == nil)
        #expect(!live.canReset)
        #expect(live.canPause)
        #expect(!PaddleControls(phase: .result).canPause)
        #expect(PaddleControls(phase: .paused).canReset)
    }

    @Test("Only horizontal grip changes during setup go to the screen")
    func uprightPrompt() {
        var stream = PaddleStream(number: 4, session: 2, slot: 1)
        let setup = Scoreboard(phase: .recentre, slot: 1)
        #expect(stream.changed(setup, sequence: 1) == true)
        #expect(stream.gripChange() == nil)
        #expect(stream.append(sample(0), from: 4) == true)
        #expect(stream.gripChange() == true)
        #expect(stream.gripChange() == nil)
        #expect(PaddleControls(phase: .recentre, flat: true).primary == nil)
        var tipped = sample(0.01)
        tipped.attitudeX = 0.26
        tipped.attitudeW = (1 - 0.26 * 0.26).squareRoot()
        #expect(stream.append(tipped, from: 4) == true)
        #expect(stream.gripChange() == nil)
        var upright = sample(0.02)
        upright.attitudeX = Float(0.5).squareRoot()
        upright.attitudeW = upright.attitudeX
        #expect(stream.append(upright, from: 4) == true)
        #expect(stream.gripChange() == false)
        var faceDown = sample(0.03)
        faceDown.attitudeY = 1
        faceDown.attitudeW = 0
        #expect(stream.append(faceDown, from: 4) == true)
        #expect(stream.gripChange() == true)
        #expect(stream.changed(Scoreboard(phase: .rally, slot: 1), sequence: 2) == true)
        #expect(stream.gripChange() == false)
        #expect(stream.append(sample(0.04), from: 4) == true)
        #expect(stream.gripChange() == nil)
    }

    @Test("A quick return is scoped to the same Bonjour service and expires")
    func resume() {
        let court = CourtInfo(id: "mac-1", name: "Mac")
        let other = CourtInfo(id: "mac-2", name: "Mac")
        let pass = CourtPass(court: court, alias: "Paddle", code: 17, expires: 120)
        #expect(pass.valid(for: court, at: 119.9))
        #expect(!pass.valid(for: other, at: 30))
        #expect(!pass.valid(for: court, at: 120))
    }

    @Test("Pasted codes preserve leading zeroes and discard markup")
    @MainActor func codes() {
        #expect(PaddleModel.digits(" 0 9 3•4 ") == "0934")
        #expect(PaddleModel.digits("１２123+453") == "1234")
        #expect(PaddleModel.digits("-123") == "123")
    }
}
