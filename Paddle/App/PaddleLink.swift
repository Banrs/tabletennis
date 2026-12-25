import Dispatch
import Foundation
import Network

struct CourtInfo: Identifiable, Hashable, Sendable {
    let id: String
    let name: String
}

struct Scoreboard: Equatable, Sendable {
    let phase: MatchPhase
    let ownScore: UInt8
    let otherScore: UInt8
    let slot: UInt8

    init(phase: MatchPhase = .waiting, ownScore: UInt8 = 0, otherScore: UInt8 = 0, slot: UInt8 = 0) {
        self.phase = phase
        self.ownScore = ownScore
        self.otherScore = otherScore
        self.slot = slot
    }
}

enum LinkEvent: Sendable {
    case courts([CourtInfo])
    case browserFailed(String)
    case connected(slot: UInt8, stream: UInt64)
    case refused(RefusalReason)
    case reconnecting
    case failed(String)
    case state(Scoreboard)
    case gripFlat(Bool)
    case feedback(kind: FeedbackKind, strength: Float, sharpness: Float)
}

/// One stream per Welcome, including a fresh stream if a timed-out transport rejoins.
/// UDP state can arrive out of order. A button ack or a copy of a hit is independent
/// of the sequence used to order scores. Always apply those to their own event IDs.
struct PaddleStream {
    let number: UInt64
    let session: UInt32
    let slot: UInt8
    private var lastState: UInt32?
    private var board: Scoreboard?
    private var flat = false
    private var played: [UInt32] = []
    private(set) var samples: [MotionSample] = []

    init(number: UInt64, session: UInt32, slot: UInt8) {
        self.number = number
        self.session = session
        self.slot = slot
        samples.reserveCapacity(4)
    }

    mutating func append(_ sample: MotionSample, from number: UInt64) -> Bool {
        guard number == self.number, sample.isFinite else { return false }
        if let previous = samples.last {
            let elapsed = sample.time - previous.time
            guard elapsed > 0 else { return false }
            if elapsed > 0.10 { samples.removeAll(keepingCapacity: true) }
        }
        if samples.count == 4 { samples.removeFirst() }
        samples.append(sample)
        return true
    }

    mutating func changed(_ next: Scoreboard, sequence: UInt32) -> Bool {
        guard next.slot == slot else { return false }
        if let lastState, Int32(bitPattern: sequence &- lastState) <= 0 { return false }
        lastState = sequence
        guard board != next else { return false }
        board = next
        return true
    }

    /// FSwingReader sets forward from the horizontal projection of the
    /// phone's back. Near a flat table that projection has no reliable yaw.
    /// Report only changes during setup, never a 100 Hz stream to the UI.
    mutating func gripChange() -> Bool? {
        let next: Bool
        if board?.phase == .recentre, let sample = samples.last {
            let x = sample.attitudeX, y = sample.attitudeY
            let normalZ = 1 - 2 * (x * x + y * y)
            next = abs(normalZ) > (flat ? 0.84 : 0.87)
        } else {
            next = false
        }
        guard flat != next else { return nil }
        flat = next
        return next
    }

    mutating func firstCopy(of id: UInt32) -> Bool {
        guard !played.contains(id) else { return false }
        if played.count == 64 { played.removeFirst() }
        played.append(id)
        return true
    }
}

/// Only the serial queue touches Network.framework objects and mutable session data.
/// UI callbacks are handed to the main actor in receive order. Motion skips the UI.
final class PaddleLink: @unchecked Sendable {
    private struct PendingButton {
        let button: PaddleButton
        let start: Double
    }

    private let queue = DispatchQueue(label: "com.danielho.rallypaddle.link", qos: .userInteractive)
    private let onEvent: @MainActor @Sendable (LinkEvent) -> Void
    private var browser: NWBrowser?
    private var courts: [String: NWEndpoint] = [:]
    private var connection: NWConnection?
    private var lastEndpoint: NWEndpoint?
    private var hello: PhoneMessage?
    private var welcomeBy: Double = 0
    private var lastReceived: Double = 0
    private var nextPing: Double = 0
    private var nextHello: Double = 0
    private var serial: UInt64 = 0
    private var stream: PaddleStream?
    private var sequence: UInt32 = 0
    private var nextButton: UInt32 = 0
    private var timer: DispatchSourceTimer?
    private var pending: [UInt32: PendingButton] = [:]
    private var now: Double { ProcessInfo.processInfo.systemUptime }

    init(onEvent: @escaping @MainActor @Sendable (LinkEvent) -> Void) {
        self.onEvent = onEvent
    }

    func startBrowsing() {
        queue.async { [weak self] in self?.browse() }
    }

    func join(courtID: String, code: UInt16, phoneName: String) {
        queue.async { [weak self] in
            guard let self else { return }
            guard let endpoint = self.courts[courtID] else {
                self.emit(.failed("Court unavailable. Go back to find your Mac."))
                return
            }
            self.begin(endpoint, hello: .hello(code: code, name: phoneName))
        }
    }

    func shutdown() {
        // Retain the link until the final packets have been queued.
        queue.async { [self] in
            browser?.cancel()
            browser = nil
            courts.removeAll()
            if let stream {
                for _ in 0..<3 { send(.goodbye, to: stream.session) }
            }
            let previous = connection
            close(delayed: previous != nil)
            if let previous {
                queue.asyncAfter(deadline: .now() + .milliseconds(200)) { previous.cancel() }
            }
        }
    }

    func press(_ button: PaddleButton, in number: UInt64) {
        queue.async { [weak self] in
            guard let self, let stream = self.stream, stream.number == number else { return }
            // One in flight per action. Retransmit that ID until acknowledged.
            guard !self.pending.values.contains(where: { $0.button == button }) else { return }
            self.nextButton &+= 1
            if self.nextButton == 0 { self.nextButton = 1 }
            self.pending[self.nextButton] = PendingButton(button: button, start: self.now)
            self.send(.button(eventId: self.nextButton, button: button), to: stream.session)
            self.schedule(every: 50)
        }
    }

    func sendMotion(_ sample: MotionSample, in number: UInt64) {
        queue.async { [weak self] in
            guard let self, self.stream?.append(sample, from: number) == true else { return }
            if let stream = self.stream { self.send(.motion(hand: .right, samples: stream.samples), to: stream.session) }
            if let flat = self.stream?.gripChange() { self.emit(.gripFlat(flat)) }
        }
    }

    private func emit(_ event: LinkEvent) {
        let deliver = onEvent
        DispatchQueue.main.async { deliver(event) }
    }

    // MARK: Discovery

    private func browse() {
        guard browser == nil else { return }
        let search = NWBrowser(for: .bonjour(type: "_rallypaddle._udp", domain: nil), using: .udp)
        browser = search
        search.stateUpdateHandler = { [weak self, weak search] state in
            guard let self, let search, self.browser === search else { return }
            switch state {
            case .failed, .waiting:
                self.emit(.browserFailed("Check Wi-Fi and allow Local Network access in Settings."))
            case .ready:
                self.updateCourts(search.browseResults)
            default:
                break
            }
        }
        search.browseResultsChangedHandler = { [weak self, weak search] results, _ in
            guard let self, let search, self.browser === search else { return }
            self.updateCourts(results)
        }
        search.start(queue: queue)
    }

    private func updateCourts(_ results: Set<NWBrowser.Result>) {
        courts.removeAll(keepingCapacity: true)
        var found: [CourtInfo] = []
        for entry in results {
            guard case let .service(name, type, domain, _) = entry.endpoint else { continue }
            let id = "\(name)|\(type)|\(domain)"
            if courts.updateValue(entry.endpoint, forKey: id) == nil {
                found.append(CourtInfo(id: id, name: name))
            }
        }
        found.sort { $0.name.localizedStandardCompare($1.name) == .orderedAscending }
        emit(.courts(found))
    }

    // MARK: Connection

    private func begin(_ endpoint: NWEndpoint, hello: PhoneMessage) {
        close()
        self.hello = hello
        lastEndpoint = endpoint
        // Includes time spent resolving Bonjour and waiting for a path.
        welcomeBy = now + 6
        connect(to: endpoint)
        schedule(every: 50)
    }

    private func connect(to endpoint: NWEndpoint) {
        let parameters = NWParameters.udp
        parameters.serviceClass = .responsiveData
        let socket = NWConnection(to: endpoint, using: parameters)
        connection = socket
        socket.stateUpdateHandler = { [weak self, weak socket] state in
            guard let self, let socket, self.connection === socket else { return }
            #if RALLY_LINK_DIAGNOSTICS
            print("Socket", state, socket.currentPath?.remoteEndpoint?.debugDescription ?? "?")
            #endif
            switch state {
            case .ready:
                self.tick()
            case .failed:
                self.connectionFailed()
            default:
                break
            }
        }
        socket.start(queue: queue)
        receive(on: socket)
    }

    private func close(delayed: Bool = false) {
        if !delayed { connection?.cancel() }
        connection = nil
        lastEndpoint = nil
        timer?.cancel()
        timer = nil
        hello = nil
        stream = nil
        nextHello = 0
        pending.removeAll()
    }

    private func send(_ message: PhoneMessage, to session: UInt32) {
        guard let connection else { return }
        sequence &+= 1
        let packet = PhonePacket(session: session, sequence: sequence, message: message)
        guard let data = try? Wire.encode(packet) else { return }
        connection.send(content: data, completion: .contentProcessed { error in
            #if RALLY_LINK_DIAGNOSTICS
            if let error { print("UDP error", error) }
            #endif
        })
    }

    private func receive(on socket: NWConnection) {
        socket.receiveMessage { [weak self, weak socket] data, _, _, error in
            guard let self, let socket, self.connection === socket else { return }
            if let data, let packet = try? Wire.decodeMac(data) {
                self.handle(packet)
            }
            guard self.connection === socket else { return }
            if error == nil { self.receive(on: socket) }
            else { self.connectionFailed() }
        }
    }

    private func connectionFailed() {
        if stream != nil, let lastEndpoint, let hello {
            emit(.reconnecting)
            begin(lastEndpoint, hello: hello)
        } else {
            close()
            emit(.failed("Couldn’t reach the Mac. Check Wi-Fi and try again."))
        }
    }

    private func handle(_ packet: MacPacket) {
        if stream == nil {
            switch packet.message {
            case let .welcome(id, slot) where id != 0 && (packet.session == 0 || packet.session == id):
                serial &+= 1
                stream = PaddleStream(number: serial, session: id, slot: slot)
                lastReceived = now
                nextPing = now
                schedule(every: 100)
                emit(.connected(slot: slot, stream: serial))
            case let .refused(reason) where packet.session == 0:
                close()
                emit(.refused(reason))
            default:
                break
            }
            return
        }
        guard packet.session == stream?.session else { return }
        lastReceived = now
        switch packet.message {
        case let .feedback(id, kind, strength, sharpness):
            if stream?.firstCopy(of: id) == true {
                emit(.feedback(kind: kind, strength: strength, sharpness: sharpness))
            }
        case let .state(phase, own, other, slot):
            let board = Scoreboard(phase: phase, ownScore: own, otherScore: other, slot: slot)
            if stream?.changed(board, sequence: packet.sequence) == true { emit(.state(board)) }
        case let .buttonAck(id):
            if pending.removeValue(forKey: id) != nil && pending.isEmpty { schedule(every: 100) }
        default:
            break
        }
    }

    // MARK: Reliability

    private func schedule(every milliseconds: Int) {
        if timer == nil {
            let source = DispatchSource.makeTimerSource(queue: queue)
            source.setEventHandler { [weak self] in self?.tick() }
            timer = source
            source.activate()
        }
        let interval = DispatchTimeInterval.milliseconds(milliseconds)
        timer?.schedule(deadline: .now() + interval, repeating: interval, leeway: .milliseconds(2))
    }

    private func tick() {
        guard let hello else { return }
        let time = now
        guard let session = stream?.session else {
            if time >= welcomeBy {
                close()
                emit(.failed("No reply from the Mac. Check the code and Wi-Fi, then try again."))
            } else if time >= nextHello, connection?.state == .ready {
                send(hello, to: 0)
                nextHello = time + 0.245
            }
            return
        }
        if time - lastReceived >= 3 {
            // Keep the socket so a one-way interruption recovers the same slot.
            stream = nil
            pending.removeAll()
            welcomeBy = time + 6
            nextHello = 0
            schedule(every: 50)
            emit(.reconnecting)
            return
        }
        if time >= nextPing {
            send(.ping(phoneTime: time), to: session)
            nextPing = time + 0.495
        }
        guard !pending.isEmpty else { return }
        for (id, action) in pending {
            let age = time - action.start
            if age >= 1 { pending.removeValue(forKey: id) }
            else if age >= 0.045 { send(.button(eventId: id, button: action.button), to: session) }
        }
        if pending.isEmpty { schedule(every: 100) }
    }
}
