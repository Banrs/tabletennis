import SwiftUI

extension Color {
    static let ink = Color(red: 7/255, green: 25/255, blue: 43/255)
    static let sun = Color(red: 1, green: 223/255, blue: 77/255)
    static let foam = Color(red: 101/255, green: 234/255, blue: 212/255)
    static let coral = Color(red: 1, green: 102/255, blue: 98/255)
    static let salt = Color(red: 251/255, green: 252/255, blue: 247/255)
    static let mist = Color(red: 194/255, green: 219/255, blue: 226/255)
    static let ocean = Color(red: 0.05, green: 0.25, blue: 0.34)
}

extension Font {
    static func club(_ size: CGFloat) -> Font {
        .system(size: size, weight: .black).width(.condensed).italic()
    }
}

struct CourtBackground: View {
    var body: some View {
        LinearGradient(colors: [.ocean, .ink, .ink], startPoint: .topLeading, endPoint: .bottomTrailing)
            .ignoresSafeArea()
    }
}

struct ClubMark: View {
    var body: some View {
        HStack(spacing: 9) {
            Canvas { context, size in
                let d = size.width
                context.clip(to: Path(CGRect(x: 0, y: 0, width: d, height: d * 0.44)))
                context.fill(Path(ellipseIn: CGRect(x: 0.1*d, y: 0.04*d, width: 0.8*d, height: 0.8*d)), with: .color(.sun))
            }
            .overlay(alignment: .bottom) {
                VStack(spacing: 3) {
                    Rectangle().frame(width: 36, height: 3)
                    Rectangle().frame(width: 23, height: 2)
                }
                .foregroundStyle(Color.sun)
            }
            .frame(width: 36, height: 27)
            Text("SOLIS").font(.system(size: 20, weight: .black)).tracking(-0.6)
            Rectangle().fill(.white.opacity(0.35)).frame(width: 1, height: 14).padding(.horizontal, 3)
            Text("TT PADDLE").font(.system(size: 11, weight: .bold)).tracking(1.1).foregroundStyle(Color.mist)
        }
        .lineLimit(1)
        .minimumScaleFactor(0.72)
        .accessibilityElement(children: .ignore)
        .accessibilityLabel("Solis, Table Tennis Paddle")
    }
}

/// A small cut-paper view across the same bay as the playable court.
struct Bay: View {
    var body: some View {
        Canvas { context, size in
            context.scaleBy(x: size.width / 360, y: size.height / 196)
            func shape(_ points: [CGPoint], _ color: Color) {
                var path = Path()
                path.addLines(points)
                path.closeSubpath()
                context.fill(path, with: .color(color))
            }
            func p(_ x: Double, _ y: Double) -> CGPoint { CGPoint(x: x, y: y) }
            let disc = CGRect(x: 174, y: 22, width: 131, height: 131)
            context.fill(Path(ellipseIn: disc), with: .linearGradient(
                Gradient(colors: [.sun, .coral]), startPoint: p(240, 22), endPoint: p(240, 140)))
            shape([p(0,112),p(48,86),p(82,98),p(107,76),p(148,87),p(189,73),
                   p(214,105),p(233,117),p(0,125)], Color(red: 0.09, green: 0.51, blue: 0.54))
            shape([p(0,48),p(76,80),p(92,101),p(126,93),p(164,106),p(186,118),
                   p(0,123)], Color(red: 0.06, green: 0.35, blue: 0.42))
            shape([p(278,120),p(319,86),p(332,89),p(360,64),p(360,125)], .ocean)
            shape([p(0,116),p(360,116),p(360,183),p(0,195)], .foam)
            shape([p(0,122),p(360,119),p(360,196),p(0,196)], .ocean)
            shape([p(0,130),p(187,135),p(0,151)], .foam.opacity(0.6))
            for i in 0..<5 {
                let span = Double(48 - i * 8)
                let y = 120 + Double(i * 9)
                let x = 239 + sin(Double(i) * 5) * 9
                shape([p(x-span,y),p(x+span,y-2),p(x+span-12,y+3),p(x-span-9,y+5)], .sun)
            }
            // Sail and wake
            shape([p(101,121),p(152,39),p(148,121)], .salt)
            shape([p(154,121),p(158,62),p(178,121)], .coral)
            shape([p(108,110),p(149,80),p(150,66),p(119,93)], .foam)
            shape([p(91,125),p(183,125),p(173,135),p(105,135)], .ink)
            shape([p(42,126),p(124,138),p(109,139)], .salt)
            shape([p(0,196),p(0,144),p(116,164),p(278,184),p(360,154),p(360,196)], .ink)
        }
        .aspectRatio(360/196, contentMode: .fit)
        .accessibilityHidden(true)
    }
}

struct Slope: Shape {
    func path(in rect: CGRect) -> Path {
        let inset = min(rect.height * 0.12, 12)
        var path = Path()
        path.addLines([
            .init(x: rect.minX + inset, y: rect.minY), .init(x: rect.maxX, y: rect.minY),
            .init(x: rect.maxX - inset, y: rect.maxY), .init(x: rect.minX, y: rect.maxY)
        ])
        path.closeSubpath()
        return path
    }
}

struct CourtButtonStyle: ButtonStyle {
    @Environment(\.isEnabled) private var enabled

    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .font(.headline.weight(.bold))
            .multilineTextAlignment(.leading)
            .padding(.horizontal, 22)
            .padding(.vertical, 14)
            .frame(maxWidth: .infinity, minHeight: 64)
            .foregroundStyle(enabled ? Color.ink : .mist)
            .background(enabled ? Color.sun : .white.opacity(0.1), in: Slope())
            .opacity(configuration.isPressed ? 0.75 : 1)
            .contentShape(Rectangle())
    }
}

struct RoundButton: View {
    let symbol: String
    let label: LocalizedStringKey
    let action: () -> Void

    var body: some View {
        Button(action: action) {
            Image(systemName: symbol)
                .font(.headline)
                .frame(width: 46, height: 46)
                .background(.white.opacity(0.10), in: Circle())
                .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .accessibilityLabel(label)
    }
}
