import CoreMotion
import Foundation

/// Samples device motion at 100 Hz on a dedicated serial queue with no filtering.
@MainActor
final class MotionSampler {
    private let manager = CMMotionManager()
    private let queue: OperationQueue = {
        let queue = OperationQueue()
        queue.name = "com.danielho.rallypaddle.motion"
        queue.maxConcurrentOperationCount = 1
        queue.qualityOfService = .userInteractive
        return queue
    }()

    @discardableResult
    func start(onError: @escaping @MainActor @Sendable () -> Void = {},
               onSample: @escaping @Sendable (MotionSample) -> Void) -> Bool {
        stop()
        guard manager.isDeviceMotionAvailable else { return false }
        manager.deviceMotionUpdateInterval = 0.01
        // Core Motion delivers on the operation queue. Don't inherit MainActor here.
        manager.startDeviceMotionUpdates(
            using: .xArbitraryZVertical,
            to: queue
        ) { @Sendable motion, error in
            if error != nil {
                DispatchQueue.main.async(execute: onError)
                return
            }
            guard let motion else { return }
            let quaternion = motion.attitude.quaternion
            let sample = MotionSample(
                time: motion.timestamp,
                attitudeX: Float(quaternion.x),
                attitudeY: Float(quaternion.y),
                attitudeZ: Float(quaternion.z),
                attitudeW: Float(quaternion.w),
                rotationRateX: Float(motion.rotationRate.x),
                rotationRateY: Float(motion.rotationRate.y),
                rotationRateZ: Float(motion.rotationRate.z),
                userAccelerationX: Float(motion.userAcceleration.x),
                userAccelerationY: Float(motion.userAcceleration.y),
                userAccelerationZ: Float(motion.userAcceleration.z)
            )
            onSample(sample)
        }
        return true
    }

    func stop() {
        manager.stopDeviceMotionUpdates()
    }
}
