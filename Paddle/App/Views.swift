import SwiftUI
import UIKit

struct RootView: View {
    @ObservedObject var model: PaddleModel
    @State private var askingToLeave = false

    var body: some View {
        VStack(spacing: 14) {
            HStack {
                ClubMark()
                Spacer()
                switch model.route {
                case .courts: EmptyView()
                case .code:
                    RoundButton(symbol: "xmark", label: "Back to courts") { model.leave() }
                case .paddle:
                    RoundButton(symbol: "xmark", label: "Leave match") { askingToLeave = true }
                }
            }
            .frame(minHeight: 46)
            switch model.route {
            case .courts: CourtsView(model: model)
            case let .code(court): CodeView(model: model, court: court)
            case .paddle: MatchView(model: model)
            }
        }
        .padding(.horizontal, 22)
        .padding(.vertical, 10)
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .top)
        .background { CourtBackground() }
        .foregroundStyle(Color.salt)
        .tint(Color.foam)
        .confirmationDialog("Leave this match?", isPresented: $askingToLeave, titleVisibility: .visible) {
            Button("Disconnect paddle", role: .destructive) { model.leave() }
            Button("Keep playing", role: .cancel) {}
        } message: {
            Text("The game will pause on your Mac.")
        }
    }
}

private struct Heading: View {
    let title: LocalizedStringKey
    let detail: LocalizedStringKey

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            Text(title)
                .font(.club(45)).tracking(-1)
                .lineLimit(1).minimumScaleFactor(0.58)
                .accessibilityAddTraits(.isHeader)
            Text(detail)
                .font(.body.weight(.medium))
                .lineSpacing(3)
                .foregroundStyle(Color.mist)
        }
        .frame(maxWidth: .infinity, alignment: .leading)
        .fixedSize(horizontal: false, vertical: true)
    }
}

private struct CourtsView: View {
    @ObservedObject var model: PaddleModel

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 24) {
                Bay().padding(.horizontal, -22)
                Heading(title: "FIND YOUR COURT", detail: "Open Table Tennis on your Mac and connect both devices to the same Wi-Fi.")
                if let message = model.browserMessage {
                    Label(message, systemImage: "wifi.exclamationmark")
                        .font(.body.weight(.medium))
                        .foregroundStyle(Color.sun)
                    Button("Open Settings") {
                        if let url = URL(string: UIApplication.openSettingsURLString) { UIApplication.shared.open(url) }
                    }
                    .buttonStyle(CourtButtonStyle())
                    Button("Try again") { model.leave() }.frame(minHeight: 44)
                } else if model.courts.isEmpty {
                    HStack(spacing: 14) {
                        ProgressView()
                        Text("Looking for a Mac…").font(.headline)
                    }
                    .padding(.vertical, 22)
                    .accessibilityElement(children: .combine)
                } else {
                    ForEach(model.courts) { court in
                        let returning = model.rejoinID == court.id
                        Button { model.selectCourt(court) } label: {
                            HStack(spacing: 13) {
                                Image(systemName: returning ? "arrow.clockwise" : "desktopcomputer")
                                Text(returning ? "Rejoin \(court.name)" : court.name)
                                Spacer(minLength: 0)
                                Image(systemName: "arrow.right")
                            }
                        }
                        .buttonStyle(CourtButtonStyle())
                        .accessibilityHint(returning ? "Reconnect this paddle" : "Enter the code on this Mac")
                    }
                }
                VibrationSwitch(model: model)
            }
        }
        .scrollBounceBehavior(.basedOnSize)
        .safeAreaInset(edge: .bottom) {
            Label("Motion stays on your local network.", systemImage: "wifi")
                .font(.footnote)
                .foregroundStyle(Color.mist)
                .frame(maxWidth: .infinity, alignment: .leading)
                .padding(.vertical, 10)
        }
    }
}

private struct VibrationSwitch: View {
    @ObservedObject var model: PaddleModel

    var body: some View {
        Toggle(isOn: Binding(get: { model.vibration }, set: model.setVibration)) {
            Label("Paddle vibration", systemImage: "waveform")
                .font(.body.weight(.semibold))
        }
        .frame(minHeight: 44)
        .accessibilityHint("Feel ball contact, points and your turn to serve")
    }
}

private struct CodeView: View {
    @ObservedObject var model: PaddleModel
    let court: CourtInfo
    @State private var code = ""
    @FocusState private var focused: Bool

    var body: some View {
        ScrollView {
            VStack(spacing: 20) {
                Heading(title: "COURT CODE", detail: "Enter the four digits shown on \(court.name).")
                TextField("Court code", text: $code, prompt: Text(verbatim: "0000").foregroundStyle(.white.opacity(0.3)))
                    .keyboardType(.numberPad)
                    .focused($focused)
                    .multilineTextAlignment(.center)
                    .font(.system(size: 52, weight: .black, design: .rounded))
                    .monospacedDigit()
                    .tracking(14)
                    .padding(.vertical, 10)
                    .foregroundStyle(Color.sun)
                    .background(.white.opacity(0.07), in: Slope())
                    .accessibilityLabel("Court code")
                    .accessibilityHint("Four digits, shown on the Mac")
                    .disabled(model.connecting)
                    .onChange(of: code) { _, new in
                        let valid = PaddleModel.digits(new)
                        if valid != new { code = valid }
                    }
                if let problem = model.failureMessage {
                    Label(problem, systemImage: "exclamationmark.triangle.fill")
                        .font(.callout.weight(.medium))
                        .foregroundStyle(Color.sun)
                        .frame(maxWidth: .infinity, alignment: .leading)
                }
                Button {
                    focused = false
                    model.join(codeString: code)
                } label: {
                    HStack {
                        Text(model.connecting ? "Connecting…" : "Connect paddle")
                        Spacer()
                        if model.connecting { ProgressView() }
                        else { Image(systemName: "arrow.right") }
                    }
                }
                .buttonStyle(CourtButtonStyle())
                .disabled(code.count != 4 || model.connecting)
            }
            .padding(.top, 10)
        }
        .scrollBounceBehavior(.basedOnSize)
        .scrollDismissesKeyboard(.interactively)
        .onAppear { focused = !model.connecting }
        .onChange(of: model.failureMessage) { _, failure in
            if failure != nil { code = ""; focused = true }
        }
    }
}

private struct MatchView: View {
    @ObservedObject var model: PaddleModel
    @Environment(\.accessibilityReduceMotion) private var reduceMotion

    private struct Prompt {
        let title: LocalizedStringKey
        let detail: LocalizedStringKey
        let symbol: String
    }

    private var prompt: Prompt {
        if model.sensorIssue {
            return Prompt(title: "NO MOTION", detail: "Motion is unavailable. Leave and reconnect on an iPhone.", symbol: "iphone.slash")
        }
        if model.linkStatus == .reconnecting {
            return Prompt(title: "RECONNECTING", detail: "Check your Wi-Fi connection.", symbol: "wifi.exclamationmark")
        }
        guard let controls = model.controls else {
            return Prompt(title: "CONNECTED", detail: "Waiting for the Mac", symbol: "wifi")
        }
        switch controls.phase {
        case .recentre:
            if controls.flat {
                return Prompt(title: "LIFT YOUR PHONE", detail: "Hold it upright, screen facing you. The pad turns yellow when it’s ready.", symbol: "iphone")
            }
            return Prompt(title: "SET YOUR GRIP", detail: "Hold the phone upright, screen facing you. Tap here to set.", symbol: "scope")
        case .serve:
            return Prompt(title: "TAP TO TOSS", detail: "Swing as the ball drops.", symbol: "hand.tap.fill")
        case .rally:
            return Prompt(title: "IN PLAY", detail: "Watch the ball on your Mac.", symbol: "figure.table.tennis")
        case .result:
            let won = model.scoreboard.ownScore > model.scoreboard.otherScore
            return Prompt(title: won ? "YOU WON" : "GAME OVER", detail: "Tap for a rematch.", symbol: won ? "trophy.fill" : "arrow.clockwise")
        case .waiting:
            return Prompt(title: "GET READY", detail: "Watch your Mac.", symbol: "eye.fill")
        case .paused:
            return Prompt(title: "PAUSED", detail: "Tap to resume once both sides are ready.", symbol: "play.fill")
        }
    }

    var body: some View {
        VStack(spacing: 18) {
            ScoreStrip(board: model.scoreboard)
            if model.controls?.primary != nil {
                Button(action: model.pressMain) { pad(active: true) }.buttonStyle(.plain)
            } else {
                pad(active: false)
            }
            if model.controls?.phase == .paused {
                VibrationSwitch(model: model)
            }
            HStack(spacing: 15) {
                accessory("Reset grip", symbol: "scope", enabled: model.controls?.canReset == true,
                          action: model.pressRecentre)
                    .accessibilityHint("Hold the phone upright with the screen facing you first")
                accessory("Pause", symbol: "pause.fill", enabled: model.controls?.canPause == true,
                          action: model.pressPause)
            }
        }
        .animation(reduceMotion ? nil : .easeOut(duration: 0.12), value: model.controls)
    }

    private func accessory(_ label: LocalizedStringKey, symbol: String, enabled: Bool,
                           action: @escaping () -> Void) -> some View {
        Button(action: action) {
            Label(label, systemImage: symbol)
                .font(.subheadline.weight(.bold))
                .frame(maxWidth: .infinity, minHeight: 52)
                .background(.white.opacity(0.08), in: Slope())
                .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .foregroundStyle(Color.mist)
        .opacity(enabled ? 1 : 0.32)
        .disabled(!enabled)
        .accessibilityHidden(!enabled)
    }

    private func pad(active: Bool) -> some View {
        VStack(spacing: 14) {
            Spacer(minLength: 0)
            Image(systemName: prompt.symbol)
                .font(.system(size: 49, weight: .semibold))
                .accessibilityHidden(true)
                .foregroundStyle(active ? Color.ink : .foam)
            Text(prompt.title)
                .font(.club(42))
                .tracking(-0.8)
                .lineLimit(1)
                .minimumScaleFactor(0.52)
            Text(prompt.detail)
                .font(.headline)
                .lineSpacing(3)
                .foregroundStyle(active ? Color.ink : .mist)
                .minimumScaleFactor(0.65)
            Spacer(minLength: 0)
        }
        .multilineTextAlignment(.center)
        .padding(23)
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .foregroundStyle(active ? Color.ink : .salt)
        .background {
            ZStack {
                LinearGradient(colors: active ? [.sun, Color(red: 1, green: 0.74, blue: 0.18)] :
                                  [.ocean, Color(red: 0.055, green: 0.18, blue: 0.26)],
                               startPoint: .topLeading, endPoint: .bottomTrailing)
                Canvas { context, size in
                    let centre = CGPoint(x: size.width * 0.88, y: size.height * 1.02)
                    for i in 1...6 {
                        let radius = min(size.width, size.height) * (0.15 + 0.12 * Double(i))
                        let circle = Path(ellipseIn: .init(x: centre.x - radius, y: centre.y - radius,
                                                          width: 2 * radius, height: 2 * radius))
                        context.stroke(circle, with: .color((active ? Color.ink : .foam).opacity(0.085)), lineWidth: 1.2)
                    }
                }
            }
            .clipShape(RoundedRectangle(cornerRadius: 26))
        }
        .contentShape(Rectangle())
        .accessibilityElement(children: .combine)
    }
}

private struct ScoreStrip: View {
    let board: Scoreboard

    var body: some View {
        HStack(spacing: -3) {
            side(board.slot, score: board.ownScore, own: true)
            side(1 - board.slot, score: board.otherScore, own: false)
        }
        .accessibilityElement(children: .ignore)
        .accessibilityLabel("You are \(board.slot == 0 ? "Noa" : "Teo"). \(board.scoreText)")
    }

    private func side(_ slot: UInt8, score: UInt8, own: Bool) -> some View {
        let name = slot == 0 ? "NOA" : "TEO"
        let tint = slot == 0 ? Color.coral : Color.foam
        return HStack(spacing: 6) {
            if !own { number(score, color: tint) }
            Text(own ? "\(name) · YOU" : name)
                .font(.club(18))
                .lineLimit(1)
                .minimumScaleFactor(0.64)
                .frame(maxWidth: .infinity)
            if own { number(score, color: tint) }
        }
        .padding(3)
        .background(.white.opacity(0.06), in: Slope())
    }

    private func number(_ score: UInt8, color: Color) -> some View {
        Text(verbatim: String(score))
            .font(.club(32).monospacedDigit())
            .lineLimit(1)
            .minimumScaleFactor(0.62)
            .frame(width: 58, height: 52)
            .foregroundStyle(Color.ink)
            .background(color, in: Slope())
    }
}
