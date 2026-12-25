import Foundation

/// Wire format for the Paddle protocol, version 1.
/// Little endian, packed, one message per datagram (at most 256 bytes).
/// This file deliberately imports only Foundation so it can be tested on its own.

public enum WireError: Error, Equatable, Sendable {
    case invalidMagic
    case unsupportedVersion
    case unknownType
    case wrongLength
    case invalidValue
}

public enum Hand: UInt8, Equatable, Sendable {
    case right = 0
    case left = 1
}

public enum PaddleButton: UInt8, Equatable, Sendable {
    case main = 1
    case recentre = 2
    case pause = 3
}

public enum RefusalReason: UInt8, Equatable, Sendable {
    case wrongCode = 1
    case full = 2
    case tooManyAttempts = 3
    case wrongVersion = 4
}

public enum FeedbackKind: UInt8, Equatable, Sendable {
    case contact = 1
    case bounce = 2
    case miss = 3
    case pointWon = 4
    case pointLost = 5
    case yourServe = 6
}

public enum MatchPhase: UInt8, Equatable, Sendable {
    case waiting = 0
    case recentre = 1
    case serve = 2
    case rally = 3
    case paused = 4
    case result = 5
}

public struct MotionSample: Equatable, Sendable {
    public var time: Double
    public var attitudeX: Float
    public var attitudeY: Float
    public var attitudeZ: Float
    public var attitudeW: Float
    public var rotationRateX: Float
    public var rotationRateY: Float
    public var rotationRateZ: Float
    public var userAccelerationX: Float
    public var userAccelerationY: Float
    public var userAccelerationZ: Float

    public init(
        time: Double,
        attitudeX: Float, attitudeY: Float, attitudeZ: Float, attitudeW: Float,
        rotationRateX: Float, rotationRateY: Float, rotationRateZ: Float,
        userAccelerationX: Float, userAccelerationY: Float, userAccelerationZ: Float
    ) {
        self.time = time
        self.attitudeX = attitudeX
        self.attitudeY = attitudeY
        self.attitudeZ = attitudeZ
        self.attitudeW = attitudeW
        self.rotationRateX = rotationRateX
        self.rotationRateY = rotationRateY
        self.rotationRateZ = rotationRateZ
        self.userAccelerationX = userAccelerationX
        self.userAccelerationY = userAccelerationY
        self.userAccelerationZ = userAccelerationZ
    }

    public var isFinite: Bool {
        time.isFinite
            && attitudeX.isFinite && attitudeY.isFinite && attitudeZ.isFinite && attitudeW.isFinite
            && rotationRateX.isFinite && rotationRateY.isFinite && rotationRateZ.isFinite
            && userAccelerationX.isFinite && userAccelerationY.isFinite && userAccelerationZ.isFinite
    }
}

public struct PhonePacket: Equatable, Sendable {
    public var session: UInt32
    public var sequence: UInt32
    public var message: PhoneMessage

    public init(session: UInt32, sequence: UInt32, message: PhoneMessage) {
        self.session = session
        self.sequence = sequence
        self.message = message
    }
}

public enum PhoneMessage: Equatable, Sendable {
    case hello(code: UInt16, name: String)
    case motion(hand: Hand, samples: [MotionSample])
    case button(eventId: UInt32, button: PaddleButton)
    case ping(phoneTime: Double)
    case goodbye
}

public struct MacPacket: Equatable, Sendable {
    public var session: UInt32
    public var sequence: UInt32
    public var message: MacMessage

    public init(session: UInt32, sequence: UInt32, message: MacMessage) {
        self.session = session
        self.sequence = sequence
        self.message = message
    }
}

public enum MacMessage: Equatable, Sendable {
    case welcome(newSession: UInt32, slot: UInt8)
    case refused(reason: RefusalReason)
    case pong(phoneTime: Double, macTime: Double)
    case feedback(eventId: UInt32, kind: FeedbackKind, strength: Float, sharpness: Float)
    case state(phase: MatchPhase, ownScore: UInt8, otherScore: UInt8, slot: UInt8)
    case buttonAck(eventId: UInt32)
}

public enum Wire {
    public static let magic: UInt16 = 0x5450
    public static let version: UInt8 = 1
    public static let headerLength = 12
    public static let motionSampleLength = 48
    public static let maxDatagramLength = 256

    // MARK: Phone to Mac

    public static func encode(_ packet: PhonePacket) throws -> Data {
        var writer = ByteWriter()
        let type: UInt8
        switch packet.message {
        case .hello: type = 1
        case .motion: type = 2
        case .button: type = 3
        case .ping: type = 4
        case .goodbye: type = 5
        }
        writer.header(type: type, session: packet.session, sequence: packet.sequence)

        switch packet.message {
        case let .hello(code, name):
            guard code <= 9999 else { throw WireError.invalidValue }
            let nameBytes = Array(name.utf8)
            guard nameBytes.count <= 24 else { throw WireError.invalidValue }
            writer.u16(code)
            writer.u8(UInt8(nameBytes.count))
            writer.bytes(nameBytes)

        case let .motion(hand, samples):
            guard (1...4).contains(samples.count) else { throw WireError.invalidValue }
            guard samples.allSatisfy(\.isFinite) else { throw WireError.invalidValue }
            writer.u8(UInt8(samples.count))
            writer.u8(hand.rawValue)
            writer.u16(0)
            for sample in samples {
                writer.f64(sample.time)
                writer.f32(sample.attitudeX)
                writer.f32(sample.attitudeY)
                writer.f32(sample.attitudeZ)
                writer.f32(sample.attitudeW)
                writer.f32(sample.rotationRateX)
                writer.f32(sample.rotationRateY)
                writer.f32(sample.rotationRateZ)
                writer.f32(sample.userAccelerationX)
                writer.f32(sample.userAccelerationY)
                writer.f32(sample.userAccelerationZ)
            }

        case let .button(eventId, button):
            writer.u32(eventId)
            writer.u8(button.rawValue)

        case let .ping(phoneTime):
            guard phoneTime.isFinite else { throw WireError.invalidValue }
            writer.f64(phoneTime)

        case .goodbye:
            break
        }

        return try writer.finish()
    }

    public static func decodePhone(_ data: Data) throws -> PhonePacket {
        let reader = try ByteReader(data)
        let type = try reader.header(expectedTypes: 1...5)
        let session = reader.u32(at: 4)
        let sequence = reader.u32(at: 8)
        let message: PhoneMessage

        switch type {
        case 1:
            guard reader.count >= headerLength + 3 else { throw WireError.wrongLength }
            let code = reader.u16(at: 12)
            let nameLength = Int(reader.u8(at: 14))
            guard nameLength <= 24 else { throw WireError.invalidValue }
            guard reader.count == headerLength + 3 + nameLength else { throw WireError.wrongLength }
            guard code <= 9999 else { throw WireError.invalidValue }
            let nameBytes = Array(reader.bytes[(headerLength + 3)...])
            guard let name = String(bytes: nameBytes, encoding: .utf8) else {
                throw WireError.invalidValue
            }
            message = .hello(code: code, name: name)

        case 2:
            guard reader.count >= headerLength + 4 else { throw WireError.wrongLength }
            let sampleCount = Int(reader.u8(at: 12))
            guard (1...4).contains(sampleCount) else { throw WireError.invalidValue }
            guard let hand = Hand(rawValue: reader.u8(at: 13)) else {
                throw WireError.invalidValue
            }
            guard reader.count == headerLength + 4 + sampleCount * motionSampleLength else {
                throw WireError.wrongLength
            }
            var samples: [MotionSample] = []
            samples.reserveCapacity(sampleCount)
            var offset = headerLength + 4
            for _ in 0..<sampleCount {
                let sample = MotionSample(
                    time: reader.f64(at: offset),
                    attitudeX: reader.f32(at: offset + 8),
                    attitudeY: reader.f32(at: offset + 12),
                    attitudeZ: reader.f32(at: offset + 16),
                    attitudeW: reader.f32(at: offset + 20),
                    rotationRateX: reader.f32(at: offset + 24),
                    rotationRateY: reader.f32(at: offset + 28),
                    rotationRateZ: reader.f32(at: offset + 32),
                    userAccelerationX: reader.f32(at: offset + 36),
                    userAccelerationY: reader.f32(at: offset + 40),
                    userAccelerationZ: reader.f32(at: offset + 44)
                )
                guard sample.isFinite else { throw WireError.invalidValue }
                samples.append(sample)
                offset += motionSampleLength
            }
            message = .motion(hand: hand, samples: samples)

        case 3:
            guard reader.count == headerLength + 5 else { throw WireError.wrongLength }
            guard let button = PaddleButton(rawValue: reader.u8(at: 16)) else {
                throw WireError.invalidValue
            }
            message = .button(eventId: reader.u32(at: 12), button: button)

        case 4:
            guard reader.count == headerLength + 8 else { throw WireError.wrongLength }
            let phoneTime = reader.f64(at: 12)
            guard phoneTime.isFinite else { throw WireError.invalidValue }
            message = .ping(phoneTime: phoneTime)

        default:
            guard reader.count == headerLength else { throw WireError.wrongLength }
            message = .goodbye
        }

        return PhonePacket(session: session, sequence: sequence, message: message)
    }

    // MARK: Mac to phone

    public static func encode(_ packet: MacPacket) throws -> Data {
        var writer = ByteWriter()
        let type: UInt8
        switch packet.message {
        case .welcome: type = 16
        case .refused: type = 17
        case .pong: type = 18
        case .feedback: type = 19
        case .state: type = 20
        case .buttonAck: type = 21
        }
        writer.header(type: type, session: packet.session, sequence: packet.sequence)

        switch packet.message {
        case let .welcome(newSession, slot):
            guard slot <= 1 else { throw WireError.invalidValue }
            writer.u32(newSession)
            writer.u8(slot)

        case let .refused(reason):
            writer.u8(reason.rawValue)

        case let .pong(phoneTime, macTime):
            guard phoneTime.isFinite, macTime.isFinite else { throw WireError.invalidValue }
            writer.f64(phoneTime)
            writer.f64(macTime)

        case let .feedback(eventId, kind, strength, sharpness):
            guard strength.isFinite, sharpness.isFinite,
                  (0...1).contains(strength), (0...1).contains(sharpness) else {
                throw WireError.invalidValue
            }
            writer.u32(eventId)
            writer.u8(kind.rawValue)
            writer.u8(0)
            writer.u8(0)
            writer.u8(0)
            writer.f32(strength)
            writer.f32(sharpness)

        case let .state(phase, ownScore, otherScore, slot):
            guard slot <= 1 else { throw WireError.invalidValue }
            writer.u8(phase.rawValue)
            writer.u8(ownScore)
            writer.u8(otherScore)
            writer.u8(slot)

        case let .buttonAck(eventId):
            writer.u32(eventId)
        }

        return try writer.finish()
    }

    public static func decodeMac(_ data: Data) throws -> MacPacket {
        let reader = try ByteReader(data)
        let type = try reader.header(expectedTypes: 16...21)
        let session = reader.u32(at: 4)
        let sequence = reader.u32(at: 8)
        let message: MacMessage

        switch type {
        case 16:
            guard reader.count == headerLength + 5 else { throw WireError.wrongLength }
            let newSession = reader.u32(at: 12)
            let slot = reader.u8(at: 16)
            guard slot <= 1 else { throw WireError.invalidValue }
            message = .welcome(newSession: newSession, slot: slot)

        case 17:
            guard reader.count == headerLength + 1 else { throw WireError.wrongLength }
            guard let reason = RefusalReason(rawValue: reader.u8(at: 12)) else {
                throw WireError.invalidValue
            }
            message = .refused(reason: reason)

        case 18:
            guard reader.count == headerLength + 16 else { throw WireError.wrongLength }
            let phoneTime = reader.f64(at: 12)
            let macTime = reader.f64(at: 20)
            guard phoneTime.isFinite, macTime.isFinite else { throw WireError.invalidValue }
            message = .pong(phoneTime: phoneTime, macTime: macTime)

        case 19:
            guard reader.count == headerLength + 16 else { throw WireError.wrongLength }
            let eventId = reader.u32(at: 12)
            guard let kind = FeedbackKind(rawValue: reader.u8(at: 16)) else {
                throw WireError.invalidValue
            }
            let strength = reader.f32(at: 20)
            let sharpness = reader.f32(at: 24)
            guard strength.isFinite, sharpness.isFinite,
                  (0...1).contains(strength), (0...1).contains(sharpness) else {
                throw WireError.invalidValue
            }
            message = .feedback(eventId: eventId, kind: kind, strength: strength, sharpness: sharpness)

        case 20:
            guard reader.count == headerLength + 4 else { throw WireError.wrongLength }
            guard let phase = MatchPhase(rawValue: reader.u8(at: 12)) else {
                throw WireError.invalidValue
            }
            let ownScore = reader.u8(at: 13)
            let otherScore = reader.u8(at: 14)
            let slot = reader.u8(at: 15)
            guard slot <= 1 else { throw WireError.invalidValue }
            message = .state(phase: phase, ownScore: ownScore, otherScore: otherScore, slot: slot)

        default:
            guard reader.count == headerLength + 4 else { throw WireError.wrongLength }
            message = .buttonAck(eventId: reader.u32(at: 12))
        }

        return MacPacket(session: session, sequence: sequence, message: message)
    }
}

// MARK: - Byte helpers

private struct ByteWriter {
    private var storage: [UInt8] = []

    mutating func u8(_ value: UInt8) {
        storage.append(value)
    }

    mutating func u16(_ value: UInt16) {
        storage.append(UInt8(truncatingIfNeeded: value))
        storage.append(UInt8(truncatingIfNeeded: value >> 8))
    }

    mutating func u32(_ value: UInt32) {
        storage.append(UInt8(truncatingIfNeeded: value))
        storage.append(UInt8(truncatingIfNeeded: value >> 8))
        storage.append(UInt8(truncatingIfNeeded: value >> 16))
        storage.append(UInt8(truncatingIfNeeded: value >> 24))
    }

    mutating func f32(_ value: Float) {
        u32(value.bitPattern)
    }

    mutating func f64(_ value: Double) {
        let bits = value.bitPattern
        for shift in stride(from: 0, through: 56, by: 8) {
            storage.append(UInt8(truncatingIfNeeded: bits >> UInt64(shift)))
        }
    }

    mutating func bytes(_ values: [UInt8]) {
        storage.append(contentsOf: values)
    }

    mutating func header(type: UInt8, session: UInt32, sequence: UInt32) {
        u16(Wire.magic)
        u8(Wire.version)
        u8(type)
        u32(session)
        u32(sequence)
    }

    func finish() throws -> Data {
        guard storage.count <= Wire.maxDatagramLength else { throw WireError.wrongLength }
        return Data(storage)
    }
}

private struct ByteReader {
    let bytes: [UInt8]
    let count: Int

    init(_ data: Data) throws {
        guard data.count <= Wire.maxDatagramLength else { throw WireError.wrongLength }
        bytes = Array(data)
        count = bytes.count
        guard count >= Wire.headerLength else { throw WireError.wrongLength }
    }

    /// Checks the fixed header prefix and returns the message type.
    func header(expectedTypes: ClosedRange<UInt8>) throws -> UInt8 {
        let magic = u16(at: 0)
        guard magic == Wire.magic else { throw WireError.invalidMagic }
        guard u8(at: 2) == Wire.version else { throw WireError.unsupportedVersion }
        let type = u8(at: 3)
        guard expectedTypes.contains(type) else { throw WireError.unknownType }
        return type
    }

    func u8(at offset: Int) -> UInt8 {
        bytes[offset]
    }

    func u16(at offset: Int) -> UInt16 {
        UInt16(bytes[offset]) | (UInt16(bytes[offset + 1]) << 8)
    }

    func u32(at offset: Int) -> UInt32 {
        UInt32(bytes[offset])
            | (UInt32(bytes[offset + 1]) << 8)
            | (UInt32(bytes[offset + 2]) << 16)
            | (UInt32(bytes[offset + 3]) << 24)
    }

    func f32(at offset: Int) -> Float {
        Float(bitPattern: u32(at: offset))
    }

    func f64(at offset: Int) -> Double {
        var bits: UInt64 = 0
        for index in 0..<8 {
            bits |= UInt64(bytes[offset + index]) << UInt64(index * 8)
        }
        return Double(bitPattern: bits)
    }
}
