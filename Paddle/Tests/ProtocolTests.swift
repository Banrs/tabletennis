import Testing
import Foundation
@testable import Paddle

private func header(type: UInt8, session: UInt32 = 0, sequence: UInt32 = 1) -> [UInt8] {
    [
        0x50, 0x54, 0x01, type,
        UInt8(truncatingIfNeeded: session),
        UInt8(truncatingIfNeeded: session >> 8),
        UInt8(truncatingIfNeeded: session >> 16),
        UInt8(truncatingIfNeeded: session >> 24),
        UInt8(truncatingIfNeeded: sequence),
        UInt8(truncatingIfNeeded: sequence >> 8),
        UInt8(truncatingIfNeeded: sequence >> 16),
        UInt8(truncatingIfNeeded: sequence >> 24),
    ]
}

private func u16(_ value: UInt16) -> [UInt8] {
    [UInt8(truncatingIfNeeded: value), UInt8(truncatingIfNeeded: value >> 8)]
}

private func u32(_ value: UInt32) -> [UInt8] {
    (0..<4).map { UInt8(truncatingIfNeeded: value >> UInt32($0 * 8)) }
}

private func f32(_ value: Float) -> [UInt8] {
    u32(value.bitPattern)
}

private func f64(_ value: Double) -> [UInt8] {
    (0..<8).map { UInt8(truncatingIfNeeded: value.bitPattern >> UInt64($0 * 8)) }
}

private func writeU32(_ bytes: inout [UInt8], at offset: Int, _ value: UInt32) {
    for index in 0..<4 {
        bytes[offset + index] = UInt8(truncatingIfNeeded: value >> UInt32(index * 8))
    }
}

private func writeU64(_ bytes: inout [UInt8], at offset: Int, _ value: UInt64) {
    for index in 0..<8 {
        bytes[offset + index] = UInt8(truncatingIfNeeded: value >> UInt64(index * 8))
    }
}

private func sample(
    time: Double = 1.5,
    ax: Float = 0, ay: Float = 0, az: Float = 0, aw: Float = 1,
    rx: Float = 1, ry: Float = 2, rz: Float = 3,
    ux: Float = 0.25, uy: Float = -0.5, uz: Float = 0.75
) -> MotionSample {
    MotionSample(
        time: time,
        attitudeX: ax, attitudeY: ay, attitudeZ: az, attitudeW: aw,
        rotationRateX: rx, rotationRateY: ry, rotationRateZ: rz,
        userAccelerationX: ux, userAccelerationY: uy, userAccelerationZ: uz
    )
}


private func encoded(_ packet: PhonePacket) -> Data {
    do { return try Wire.encode(packet) } catch { fatalError("test fixture failed: \(error)") }
}

private func encoded(_ packet: MacPacket) -> Data {
    do { return try Wire.encode(packet) } catch { fatalError("test fixture failed: \(error)") }
}

@Suite("Wire layout")
struct WireLayoutTests {
    @Test("Hello lays out header, code, length and UTF-8 name")
    func helloBytes() throws {
        let packet = PhonePacket(
            session: 0,
            sequence: 1,
            message: .hello(code: 1234, name: "Ana")
        )
        let expected: [UInt8] = [
            0x50, 0x54, 0x01, 0x01,
            0x00, 0x00, 0x00, 0x00,
            0x01, 0x00, 0x00, 0x00,
            0xD2, 0x04, 0x03, 0x41, 0x6E, 0x61,
        ]
        let data = try Wire.encode(packet)
        #expect(Array(data) == expected)
        #expect(try Wire.decodePhone(data) == packet)
    }

    @Test("Motion repeats samples oldest first with exact sample layout")
    func motionBytes() throws {
        let first = sample(time: 1.5)
        let second = sample(
            time: 2.25, ax: 0.1, ay: 0.2, az: 0.3, aw: 0.9,
            rx: -1, ry: -2, rz: -3, ux: 1, uy: -1, uz: 0.5
        )
        let packet = PhonePacket(
            session: 7,
            sequence: 42,
            message: .motion(hand: .left, samples: [first, second])
        )
        let data = try Wire.encode(packet)
        #expect(data.count == 12 + 4 + 2 * 48)
        #expect(Array(data.prefix(16)) == header(type: 2, session: 7, sequence: 42) + [2, 1, 0, 0])
        #expect(Array(data[16..<64]) == [f64(1.5), f32(0), f32(0), f32(0), f32(1),
                                         f32(1), f32(2), f32(3),
                                         f32(0.25), f32(-0.5), f32(0.75)].flatMap { $0 })
        #expect(Array(data[64..<112]) == [f64(2.25), f32(0.1), f32(0.2), f32(0.3), f32(0.9),
                                          f32(-1), f32(-2), f32(-3),
                                          f32(1), f32(-1), f32(0.5)].flatMap { $0 })
        #expect(try Wire.decodePhone(data) == packet)
    }

    @Test("Motion with four samples fits in one datagram")
    func motionFourSamples() throws {
        let samples = (0..<4).map { sample(time: Double($0) * 0.01) }
        let packet = PhonePacket(session: 1, sequence: 5, message: .motion(hand: .right, samples: samples))
        let data = try Wire.encode(packet)
        #expect(data.count == 208)
        #expect(try Wire.decodePhone(data) == packet)
    }

    @Test("Button bytes")
    func buttonBytes() throws {
        let packet = PhonePacket(
            session: 5,
            sequence: 10,
            message: .button(eventId: 0x0A0B0C0D, button: .recentre)
        )
        let expected = header(type: 3, session: 5, sequence: 10) + [0x0D, 0x0C, 0x0B, 0x0A, 2]
        let data = try Wire.encode(packet)
        #expect(Array(data) == expected)
        #expect(try Wire.decodePhone(data) == packet)
    }

    @Test("Ping and Goodbye bytes")
    func pingAndGoodbyeBytes() throws {
        let ping = PhonePacket(session: 5, sequence: 11, message: .ping(phoneTime: 1.5))
        let pingData = try Wire.encode(ping)
        #expect(Array(pingData) == header(type: 4, session: 5, sequence: 11) + f64(1.5))
        #expect(try Wire.decodePhone(pingData) == ping)

        let goodbye = PhonePacket(session: 5, sequence: 12, message: .goodbye)
        let goodbyeData = try Wire.encode(goodbye)
        #expect(Array(goodbyeData) == header(type: 5, session: 5, sequence: 12))
        #expect(try Wire.decodePhone(goodbyeData) == goodbye)
    }

    @Test("Welcome and Refused bytes")
    func welcomeAndRefusedBytes() throws {
        let welcome = MacPacket(session: 0, sequence: 1, message: .welcome(newSession: 300, slot: 1))
        let welcomeData = try Wire.encode(welcome)
        let expectedWelcome = header(type: 16, session: 0, sequence: 1) + [0x2C, 0x01, 0x00, 0x00, 1]
        #expect(Array(welcomeData) == expectedWelcome)
        #expect(try Wire.decodeMac(welcomeData) == welcome)

        let refused = MacPacket(session: 0, sequence: 2, message: .refused(reason: .tooManyAttempts))
        let refusedData = try Wire.encode(refused)
        #expect(Array(refusedData) == header(type: 17, session: 0, sequence: 2) + [3])
        #expect(try Wire.decodeMac(refusedData) == refused)
    }

    @Test("Pong bytes")
    func pongBytes() throws {
        let pong = MacPacket(session: 9, sequence: 4, message: .pong(phoneTime: 1.5, macTime: 2.5))
        let data = try Wire.encode(pong)
        #expect(Array(data) == header(type: 18, session: 9, sequence: 4) + f64(1.5) + f64(2.5))
        #expect(try Wire.decodeMac(data) == pong)
    }

    @Test("Feedback bytes include three reserved zero bytes")
    func feedbackBytes() throws {
        let feedback = MacPacket(
            session: 0x11223344,
            sequence: 0x55667788,
            message: .feedback(eventId: 0x01020304, kind: .contact, strength: 0.5, sharpness: 1)
        )
        let expected: [UInt8] = [
            0x50, 0x54, 0x01, 0x13,
            0x44, 0x33, 0x22, 0x11,
            0x88, 0x77, 0x66, 0x55,
            0x04, 0x03, 0x02, 0x01,
            0x01, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x3F,
            0x00, 0x00, 0x80, 0x3F,
        ]
        let data = try Wire.encode(feedback)
        #expect(Array(data) == expected)
        #expect(try Wire.decodeMac(data) == feedback)
    }

    @Test("State bytes")
    func stateBytes() throws {
        let state = MacPacket(
            session: 2,
            sequence: 9,
            message: .state(phase: .rally, ownScore: 7, otherScore: 11, slot: 1)
        )
        let expected: [UInt8] = [
            0x50, 0x54, 0x01, 0x14,
            0x02, 0x00, 0x00, 0x00,
            0x09, 0x00, 0x00, 0x00,
            0x03, 0x07, 0x0B, 0x01,
        ]
        let data = try Wire.encode(state)
        #expect(Array(data) == expected)
        #expect(try Wire.decodeMac(data) == state)
    }

    @Test("ButtonAck bytes")
    func buttonAckBytes() throws {
        let ack = MacPacket(session: 2, sequence: 10, message: .buttonAck(eventId: 0x01020304))
        let data = try Wire.encode(ack)
        #expect(Array(data) == header(type: 21, session: 2, sequence: 10) + [0x04, 0x03, 0x02, 0x01])
        #expect(try Wire.decodeMac(data) == ack)
    }
}

@Suite("Round trips")
struct RoundTripTests {
    @Test("Every phone message round trips")
    func phoneRoundTrips() throws {
        let packets: [PhonePacket] = [
            PhonePacket(session: 0, sequence: 1, message: .hello(code: 0, name: "")),
            PhonePacket(session: 0, sequence: 2, message: .hello(code: 9999, name: "Phone 😀")),
            PhonePacket(session: 3, sequence: 4, message: .motion(hand: .right, samples: [sample()])),
            PhonePacket(session: 3, sequence: 5, message: .motion(hand: .left, samples: [sample(), sample(time: 2)])),
            PhonePacket(session: 3, sequence: 6, message: .motion(hand: .right, samples: (0..<4).map { sample(time: Double($0)) })),
            PhonePacket(session: 3, sequence: 7, message: .button(eventId: 1, button: .main)),
            PhonePacket(session: 3, sequence: 8, message: .button(eventId: 0xFFFFFFFF, button: .recentre)),
            PhonePacket(session: 3, sequence: 9, message: .button(eventId: 3, button: .pause)),
            PhonePacket(session: 3, sequence: 10, message: .ping(phoneTime: 1_700_000_000.125)),
            PhonePacket(session: 3, sequence: 11, message: .goodbye),
        ]
        for packet in packets {
            let data = try Wire.encode(packet)
            #expect(try Wire.decodePhone(data) == packet)
        }
    }

    @Test("Every Mac message round trips")
    func macRoundTrips() throws {
        let packets: [MacPacket] = [
            MacPacket(session: 0, sequence: 1, message: .welcome(newSession: 1, slot: 0)),
            MacPacket(session: 0, sequence: 2, message: .welcome(newSession: 0xFFFFFFFF, slot: 1)),
            MacPacket(session: 0, sequence: 3, message: .refused(reason: .wrongCode)),
            MacPacket(session: 0, sequence: 4, message: .refused(reason: .full)),
            MacPacket(session: 0, sequence: 5, message: .refused(reason: .tooManyAttempts)),
            MacPacket(session: 0, sequence: 6, message: .refused(reason: .wrongVersion)),
            MacPacket(session: 1, sequence: 7, message: .pong(phoneTime: 1.25, macTime: 99.5)),
            MacPacket(session: 1, sequence: 8, message: .feedback(eventId: 1, kind: .contact, strength: 0, sharpness: 0)),
            MacPacket(session: 1, sequence: 9, message: .feedback(eventId: 2, kind: .bounce, strength: 1, sharpness: 1)),
            MacPacket(session: 1, sequence: 10, message: .feedback(eventId: 3, kind: .miss, strength: 0.25, sharpness: 0.75)),
            MacPacket(session: 1, sequence: 11, message: .feedback(eventId: 4, kind: .pointWon, strength: 0.5, sharpness: 0.5)),
            MacPacket(session: 1, sequence: 12, message: .feedback(eventId: 5, kind: .pointLost, strength: 0.5, sharpness: 0.5)),
            MacPacket(session: 1, sequence: 13, message: .feedback(eventId: 6, kind: .yourServe, strength: 0.5, sharpness: 0.5)),
            MacPacket(session: 1, sequence: 14, message: .state(phase: .waiting, ownScore: 0, otherScore: 0, slot: 0)),
            MacPacket(session: 1, sequence: 15, message: .state(phase: .recentre, ownScore: 1, otherScore: 2, slot: 0)),
            MacPacket(session: 1, sequence: 16, message: .state(phase: .serve, ownScore: 3, otherScore: 4, slot: 1)),
            MacPacket(session: 1, sequence: 17, message: .state(phase: .rally, ownScore: 255, otherScore: 254, slot: 1)),
            MacPacket(session: 1, sequence: 18, message: .state(phase: .paused, ownScore: 5, otherScore: 6, slot: 0)),
            MacPacket(session: 1, sequence: 19, message: .state(phase: .result, ownScore: 11, otherScore: 9, slot: 1)),
            MacPacket(session: 1, sequence: 20, message: .buttonAck(eventId: 0xDEADBEEF)),
        ]
        for packet in packets {
            let data = try Wire.encode(packet)
            #expect(try Wire.decodeMac(data) == packet)
        }
    }
}

@Suite("Rejection and validation")
struct ValidationTests {
    private var phoneSamples: [(String, Data)] {
        [
        ("hello", encoded(PhonePacket(session: 0, sequence: 1, message: .hello(code: 1234, name: "Ana")))),
        ("motion 1", encoded(PhonePacket(session: 1, sequence: 2, message: .motion(hand: .right, samples: [sample()])))),
        ("motion 2", encoded(PhonePacket(session: 1, sequence: 3, message: .motion(hand: .right, samples: [sample(), sample()])))),
        ("button", encoded(PhonePacket(session: 1, sequence: 4, message: .button(eventId: 1, button: .main)))),
        ("ping", encoded(PhonePacket(session: 1, sequence: 5, message: .ping(phoneTime: 2)))),
        ("goodbye", encoded(PhonePacket(session: 1, sequence: 6, message: .goodbye))),
        ]
    }

    private var macSamples: [(String, Data)] {
        [
        ("welcome", encoded(MacPacket(session: 0, sequence: 1, message: .welcome(newSession: 1, slot: 0)))),
        ("refused", encoded(MacPacket(session: 0, sequence: 2, message: .refused(reason: .wrongCode)))),
        ("pong", encoded(MacPacket(session: 1, sequence: 3, message: .pong(phoneTime: 1, macTime: 2)))),
        ("feedback", encoded(MacPacket(session: 1, sequence: 4, message: .feedback(eventId: 1, kind: .contact, strength: 0.5, sharpness: 0.5)))),
        ("state", encoded(MacPacket(session: 1, sequence: 5, message: .state(phase: .rally, ownScore: 1, otherScore: 2, slot: 0)))),
        ("ack", encoded(MacPacket(session: 1, sequence: 6, message: .buttonAck(eventId: 1)))),
        ]
    }

    @Test("Every truncated or extended datagram is dropped")
    func exactLengthsEnforced() throws {
        for (_, data) in phoneSamples {
            for length in 0..<data.count {
                let prefix = data.prefix(length)
                #expect(throws: WireError.wrongLength) { try Wire.decodePhone(Data(prefix)) }
            }
            var extended = data
            extended.append(0)
            #expect(throws: WireError.wrongLength) { try Wire.decodePhone(extended) }
        }
        for (_, data) in macSamples {
            for length in 0..<data.count {
                let prefix = data.prefix(length)
                #expect(throws: WireError.wrongLength) { try Wire.decodeMac(Data(prefix)) }
            }
            var extended = data
            extended.append(0)
            #expect(throws: WireError.wrongLength) { try Wire.decodeMac(extended) }
        }
    }

    @Test("Header magic and version are checked")
    func headerChecks() throws {
        var badMagic = phoneSamples[0].1
        badMagic[0] = 0x51
        #expect(throws: WireError.invalidMagic) { try Wire.decodePhone(badMagic) }
        var badVersion = phoneSamples[0].1
        badVersion[2] = 2
        #expect(throws: WireError.unsupportedVersion) { try Wire.decodePhone(badVersion) }
        var badMacMagic = macSamples[0].1
        badMacMagic[1] = 0x00
        #expect(throws: WireError.invalidMagic) { try Wire.decodeMac(badMacMagic) }
    }

    @Test("Wrong direction and unknown types are dropped")
    func typeChecks() throws {
        #expect(throws: WireError.unknownType) { try Wire.decodePhone(macSamples[0].1) }
        #expect(throws: WireError.unknownType) { try Wire.decodeMac(phoneSamples[0].1) }
        var unknownPhone = phoneSamples[0].1
        unknownPhone[3] = 6
        #expect(throws: WireError.unknownType) { try Wire.decodePhone(unknownPhone) }
        var unknownMac = macSamples[0].1
        unknownMac[3] = 22
        #expect(throws: WireError.unknownType) { try Wire.decodeMac(unknownMac) }
    }

    @Test("Datagrams larger than 256 bytes are dropped")
    func datagramLimit() {
        let tooBig = Data([UInt8](repeating: 0, count: 257))
        #expect(throws: WireError.wrongLength) { try Wire.decodePhone(tooBig) }
        #expect(throws: WireError.wrongLength) { try Wire.decodeMac(tooBig) }
    }

    @Test("Hello validation")
    func helloValidation() throws {
        var badCode = Array(try Wire.encode(PhonePacket(session: 0, sequence: 1, message: .hello(code: 9999, name: "A"))))
        badCode[12] = 0x10
        badCode[13] = 0x27 // 10000
        #expect(throws: WireError.invalidValue) { try Wire.decodePhone(Data(badCode)) }

        var badLength = Array(header(type: 1) + [0, 0, 25] + [UInt8](repeating: 65, count: 25))
        #expect(throws: WireError.invalidValue) { try Wire.decodePhone(Data(badLength)) }

        badLength = Array(header(type: 1) + [0, 0, 1, 0xFF])
        #expect(throws: WireError.invalidValue) { try Wire.decodePhone(Data(badLength)) }

        #expect(throws: WireError.invalidValue) {
            try Wire.encode(PhonePacket(session: 0, sequence: 1, message: .hello(code: 10000, name: "A")))
        }
        #expect(throws: WireError.invalidValue) {
            try Wire.encode(PhonePacket(session: 0, sequence: 1, message: .hello(code: 1, name: String(repeating: "a", count: 25))))
        }
        #expect(throws: WireError.invalidValue) {
            try Wire.encode(PhonePacket(session: 0, sequence: 1, message: .hello(code: 1, name: String(repeating: "😀", count: 7))))
        }
        let boundary = PhonePacket(session: 0, sequence: 1, message: .hello(code: 1, name: String(repeating: "😀", count: 6)))
        let data = try Wire.encode(boundary)
        #expect(data.count == 12 + 3 + 24)
        #expect(try Wire.decodePhone(data) == boundary)
    }

    @Test("Motion validation rejects counts, hands and non-finite numbers")
    func motionValidation() throws {
        let good = try Wire.encode(PhonePacket(session: 1, sequence: 2, message: .motion(hand: .right, samples: [sample()])))

        var zeroCount = Array(good)
        zeroCount[12] = 0
        #expect(throws: WireError.invalidValue) { try Wire.decodePhone(Data(zeroCount)) }

        var fiveCount = Array(good)
        fiveCount[12] = 5
        #expect(throws: WireError.invalidValue) { try Wire.decodePhone(Data(fiveCount)) }

        var badHand = Array(good)
        badHand[13] = 2
        #expect(throws: WireError.invalidValue) { try Wire.decodePhone(Data(badHand)) }

        // Every numeric field of a sample is checked for finiteness.
        var nanTime = Array(good)
        writeU64(&nanTime, at: 16, Double.nan.bitPattern)
        #expect(throws: WireError.invalidValue) { try Wire.decodePhone(Data(nanTime)) }

        var infTime = Array(good)
        writeU64(&infTime, at: 16, Double.infinity.bitPattern)
        #expect(throws: WireError.invalidValue) { try Wire.decodePhone(Data(infTime)) }

        for field in 0..<10 {
            var bytes = Array(good)
            writeU32(&bytes, at: 24 + field * 4, Float.nan.bitPattern)
            #expect(throws: WireError.invalidValue) { try Wire.decodePhone(Data(bytes)) }
            bytes = Array(good)
            writeU32(&bytes, at: 24 + field * 4, Float.infinity.bitPattern)
            #expect(throws: WireError.invalidValue) { try Wire.decodePhone(Data(bytes)) }
        }

        let badSample = sample(ux: .nan)
        #expect(throws: WireError.invalidValue) {
            try Wire.encode(PhonePacket(session: 1, sequence: 1, message: .motion(hand: .right, samples: [badSample])))
        }
        #expect(throws: WireError.invalidValue) {
            try Wire.encode(PhonePacket(session: 1, sequence: 1, message: .motion(hand: .right, samples: [])))
        }
        #expect(throws: WireError.invalidValue) {
            try Wire.encode(PhonePacket(session: 1, sequence: 1, message: .motion(hand: .right, samples: Array(repeating: sample(), count: 5))))
        }
        #expect(throws: WireError.invalidValue) {
            try Wire.encode(PhonePacket(session: 1, sequence: 1, message: .motion(hand: .right, samples: [sample(time: .infinity)])))
        }
    }

    @Test("Reserved fields are ignored when decoding")
    func reservedIgnored() throws {
        var motion = Array(try Wire.encode(PhonePacket(session: 1, sequence: 2, message: .motion(hand: .right, samples: [sample()]))))
        motion[14] = 0xAA
        motion[15] = 0xBB
        #expect(try Wire.decodePhone(Data(motion)).message == .motion(hand: .right, samples: [sample()]))

        var feedback = Array(try Wire.encode(MacPacket(session: 1, sequence: 2, message: .feedback(eventId: 1, kind: .contact, strength: 0.5, sharpness: 0.5))))
        feedback[17] = 0xFF
        feedback[18] = 0xEE
        feedback[19] = 0xDD
        #expect(try Wire.decodeMac(Data(feedback)).message == .feedback(eventId: 1, kind: .contact, strength: 0.5, sharpness: 0.5))
    }

    @Test("Button, Ping and Goodbye validation")
    func buttonPingValidation() throws {
        var badButton = Array(try Wire.encode(PhonePacket(session: 1, sequence: 1, message: .button(eventId: 1, button: .main))))
        badButton[16] = 4
        #expect(throws: WireError.invalidValue) { try Wire.decodePhone(Data(badButton)) }

        var nanPing = Array(try Wire.encode(PhonePacket(session: 1, sequence: 1, message: .ping(phoneTime: 1))))
        writeU64(&nanPing, at: 12, Double.nan.bitPattern)
        #expect(throws: WireError.invalidValue) { try Wire.decodePhone(Data(nanPing)) }
        #expect(throws: WireError.invalidValue) {
            try Wire.encode(PhonePacket(session: 1, sequence: 1, message: .ping(phoneTime: .nan)))
        }
    }

    @Test("Mac message validation")
    func macValidation() throws {
        var welcome = Array(try Wire.encode(MacPacket(session: 0, sequence: 1, message: .welcome(newSession: 1, slot: 0))))
        welcome[16] = 2
        #expect(throws: WireError.invalidValue) { try Wire.decodeMac(Data(welcome)) }
        #expect(throws: WireError.invalidValue) {
            try Wire.encode(MacPacket(session: 0, sequence: 1, message: .welcome(newSession: 1, slot: 2)))
        }

        var refused = Array(try Wire.encode(MacPacket(session: 0, sequence: 1, message: .refused(reason: .wrongCode))))
        refused[12] = 0
        #expect(throws: WireError.invalidValue) { try Wire.decodeMac(Data(refused)) }
        refused[12] = 5
        #expect(throws: WireError.invalidValue) { try Wire.decodeMac(Data(refused)) }

        var pong = Array(try Wire.encode(MacPacket(session: 1, sequence: 1, message: .pong(phoneTime: 1, macTime: 2))))
        writeU64(&pong, at: 20, Double.nan.bitPattern)
        #expect(throws: WireError.invalidValue) { try Wire.decodeMac(Data(pong)) }
        #expect(throws: WireError.invalidValue) {
            try Wire.encode(MacPacket(session: 1, sequence: 1, message: .pong(phoneTime: .infinity, macTime: 2)))
        }

        let goodFeedback = try Wire.encode(MacPacket(session: 1, sequence: 1, message: .feedback(eventId: 1, kind: .contact, strength: 0.5, sharpness: 0.5)))
        var badKind = Array(goodFeedback)
        badKind[16] = 0
        #expect(throws: WireError.invalidValue) { try Wire.decodeMac(Data(badKind)) }
        badKind[16] = 7
        #expect(throws: WireError.invalidValue) { try Wire.decodeMac(Data(badKind)) }

        for offset in [20, 24] {
            var nan = Array(goodFeedback)
            writeU32(&nan, at: offset, Float.nan.bitPattern)
            #expect(throws: WireError.invalidValue) { try Wire.decodeMac(Data(nan)) }
            var inf = Array(goodFeedback)
            writeU32(&inf, at: offset, Float.infinity.bitPattern)
            #expect(throws: WireError.invalidValue) { try Wire.decodeMac(Data(inf)) }
            var over = Array(goodFeedback)
            writeU32(&over, at: offset, Float(1.01).bitPattern)
            #expect(throws: WireError.invalidValue) { try Wire.decodeMac(Data(over)) }
            var under = Array(goodFeedback)
            writeU32(&under, at: offset, Float(-0.01).bitPattern)
            #expect(throws: WireError.invalidValue) { try Wire.decodeMac(Data(under)) }
        }

        #expect(throws: WireError.invalidValue) {
            try Wire.encode(MacPacket(session: 1, sequence: 1, message: .feedback(eventId: 1, kind: .contact, strength: 1.5, sharpness: 0.5)))
        }
        #expect(throws: WireError.invalidValue) {
            try Wire.encode(MacPacket(session: 1, sequence: 1, message: .feedback(eventId: 1, kind: .contact, strength: 0.5, sharpness: -0.1)))
        }
        #expect(throws: WireError.invalidValue) {
            try Wire.encode(MacPacket(session: 1, sequence: 1, message: .feedback(eventId: 1, kind: .contact, strength: .nan, sharpness: 0.5)))
        }

        let goodState = try Wire.encode(MacPacket(session: 1, sequence: 1, message: .state(phase: .waiting, ownScore: 0, otherScore: 0, slot: 0)))
        var badPhase = Array(goodState)
        badPhase[12] = 6
        #expect(throws: WireError.invalidValue) { try Wire.decodeMac(Data(badPhase)) }
        var badSlot = Array(goodState)
        badSlot[15] = 2
        #expect(throws: WireError.invalidValue) { try Wire.decodeMac(Data(badSlot)) }
        #expect(throws: WireError.invalidValue) {
            try Wire.encode(MacPacket(session: 1, sequence: 1, message: .state(phase: .rally, ownScore: 0, otherScore: 0, slot: 2)))
        }
    }
}
