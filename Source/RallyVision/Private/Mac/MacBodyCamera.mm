#include "BodyCamera.h"

#if PLATFORM_MAC

#include "HAL/PlatformTime.h"
#include "Mac/MacSystemIncludes.h"
#include "Misc/ScopeLock.h"

THIRD_PARTY_INCLUDES_START
#import <AVFoundation/AVFoundation.h>
#import <CoreImage/CoreImage.h>
#import <CoreML/CoreML.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <ImageIO/ImageIO.h>
#import <Vision/Vision.h>
THIRD_PARTY_INCLUDES_END

DEFINE_LOG_CATEGORY_STATIC(LogRallyCamera, Log, All);

namespace Rally
{
	namespace
	{
		/** Reads brightness and colour from a picture in memory. */
		struct FPixels
		{
			CVPixelBufferRef Buffer;
			const uint8* Luma = nullptr;
			const uint8* Chroma = nullptr;
			size_t W, H, LumaRow = 0, ChromaRow = 0;

			explicit FPixels(CVPixelBufferRef In) : Buffer(In), W(CVPixelBufferGetWidth(In)), H(CVPixelBufferGetHeight(In))
			{
				if (CVPixelBufferGetPlaneCount(Buffer) != 2 || CVPixelBufferLockBaseAddress(Buffer, kCVPixelBufferLock_ReadOnly) != kCVReturnSuccess) return;
				Luma = static_cast<const uint8*>(CVPixelBufferGetBaseAddressOfPlane(Buffer, 0));
				Chroma = static_cast<const uint8*>(CVPixelBufferGetBaseAddressOfPlane(Buffer, 1));
				LumaRow = CVPixelBufferGetBytesPerRowOfPlane(Buffer, 0);
				ChromaRow = CVPixelBufferGetBytesPerRowOfPlane(Buffer, 1);
			}
			~FPixels() { if (Luma) CVPixelBufferUnlockBaseAddress(Buffer, kCVPixelBufferLock_ReadOnly); }

			/** Brightness and the two colour differences at a place in picture heights from the middle. */
			bool At(const FVector2D& Place, FVector& Out) const
			{
				const int64 X = FMath::FloorToInt64(Place.X * H + .5 * W), Y = FMath::FloorToInt64((.5 - Place.Y) * H);
				if (!Luma || X < 0 || Y < 0 || X >= int64(W) || Y >= int64(H)) return false;
				const uint8* C = Chroma + (Y / 2) * ChromaRow + (X / 2) * 2;
				Out = FVector((Luma[Y * LumaRow + X] - 16) / 219., C[0] / 255., C[1] / 255.);
				return true;
			}

			double Light() const
			{
				double Sum = 0.;
				int32 Count = 0;
				for (int32 J = 0; J < 18; ++J)
				for (int32 I = 0; I < 32; ++I)
				{
					FVector Here;
					if (At(FVector2D((I + .5) / 32. - .5, (J + .5) / 18. - .5) * FVector2D(double(W) / H, 1.), Here)) { Sum += Here.X; ++Count; }
				}
				return Count ? FMath::Clamp(Sum / Count, 0., 1.) : .5;
			}

			void Shirt(FSeenBody& Body) const
			{
				const FSeenJoint& LS = Body[EJoint::LeftShoulder], & RS = Body[EJoint::RightShoulder];
				const FSeenJoint& LH = Body[EJoint::LeftHip], & RH = Body[EJoint::RightHip];
				if (FMath::Min(FMath::Min(LS.Confidence, RS.Confidence), FMath::Min(LH.Confidence, RH.Confidence)) < .3) return;
				FVector Sum = FVector::ZeroVector;
				int32 Count = 0;
				for (int32 J = 0; J < 6; ++J)
				for (int32 I = 0; I < 6; ++I)
				{
					const double U = .25 + .1 * I, V = .15 + .1 * J;
					FVector Here;
					if (At(FMath::Lerp(FMath::Lerp(LS.At, RS.At, U), FMath::Lerp(LH.At, RH.At, U), V), Here)) { Sum += Here; ++Count; }
				}
				if (Count < 18) return;
				Body.Shirt = Sum / Count;
				Body.bShirt = true;
			}
		};

		VNDetectHumanBodyPoseRequest* MakeRequest()
		{
			VNDetectHumanBodyPoseRequest* Request = [[VNDetectHumanBodyPoseRequest alloc] init];
			// The Neural Engine leaves the graphics processor to the game.
			NSDictionary<VNComputeStage, NSArray<id<MLComputeDeviceProtocol>>*>* Stages = [Request supportedComputeStageDevicesAndReturnError:nil];
			for (id<MLComputeDeviceProtocol> Device in Stages[VNComputeStageMain])
				if ([Device isKindOfClass:[MLNeuralEngineComputeDevice class]]) [Request setComputeDevice:Device forComputeStage:VNComputeStageMain];
			return Request;
		}

		bool FindBodies(CVPixelBufferRef Picture, VNDetectHumanBodyPoseRequest* Request, FSeenFrame& Frame)
		{
			static VNHumanBodyPoseObservationJointName const Names[] = {
				VNHumanBodyPoseObservationJointNameNose, VNHumanBodyPoseObservationJointNameNeck, VNHumanBodyPoseObservationJointNameRoot,
				VNHumanBodyPoseObservationJointNameLeftShoulder, VNHumanBodyPoseObservationJointNameRightShoulder,
				VNHumanBodyPoseObservationJointNameLeftHip, VNHumanBodyPoseObservationJointNameRightHip,
				VNHumanBodyPoseObservationJointNameLeftElbow, VNHumanBodyPoseObservationJointNameRightElbow,
				VNHumanBodyPoseObservationJointNameLeftWrist, VNHumanBodyPoseObservationJointNameRightWrist,
				VNHumanBodyPoseObservationJointNameLeftKnee, VNHumanBodyPoseObservationJointNameRightKnee,
				VNHumanBodyPoseObservationJointNameLeftAnkle, VNHumanBodyPoseObservationJointNameRightAnkle };
			static_assert(UE_ARRAY_COUNT(Names) == int32(EJoint::Num));
			VNImageRequestHandler* Handler = [[VNImageRequestHandler alloc] initWithCVPixelBuffer:Picture options:@{}];
			if (![Handler performRequests:@[ Request ] error:nil]) return false;
			const FPixels Pixels(Picture);
			Frame.Width = double(Pixels.W) / Pixels.H;
			Frame.Light = Pixels.Light();
			for (VNHumanBodyPoseObservation* Seen in Request.results)
			{
				if (Frame.Bodies.Num() == 6) break;
				NSDictionary<VNHumanBodyPoseObservationJointName, VNRecognizedPoint*>* Points =
					[Seen recognizedPointsForJointsGroupName:VNHumanBodyPoseObservationJointsGroupNameAll error:nil];
				FSeenBody& Body = Frame.Bodies.AddDefaulted_GetRef();
				for (int32 J = 0; J < int32(EJoint::Num); ++J)
				{
					VNRecognizedPoint* Point = Points[Names[J]];
					if (!Point) continue;
					Body.Joints[J].At = FVector2D((Point.x - .5) * Frame.Width, Point.y - .5);
					Body.Joints[J].Confidence = Point.confidence;
				}
				Pixels.Shirt(Body);
			}
			return true;
		}

		/** Shared by the game, the thread that opens the camera and the thread that reads pictures. */
		struct FDesk
		{
			FCriticalSection Lock;
			FSeenFrame Frame;
			bool bFresh = false;
			ECameraState State = ECameraState::Off;
			/** Counts up with every start and stop, so late news from an old session is dropped. */
			int32 Session = 0;
			double LastPicture = 0., Opened = 0.;
			FCameraPace Pace;
			FString Device;
		};
		using FDeskRef = TSharedRef<FDesk, ESPMode::ThreadSafe>;
	}
}

@interface FSolisBodyReader : NSObject <AVCaptureVideoDataOutputSampleBufferDelegate>
- (instancetype)initWithDesk:(Rally::FDeskRef)Desk session:(int32)Number;
@property (nonatomic, strong) AVCaptureSession* Session;
@end

@implementation FSolisBodyReader
{
	TSharedPtr<Rally::FDesk, ESPMode::ThreadSafe> Desk;
	int32 Number;
	VNDetectHumanBodyPoseRequest* Request;
}

- (instancetype)initWithDesk:(Rally::FDeskRef)InDesk session:(int32)InNumber
{
	if ((self = [super init]))
	{
		Desk = InDesk;
		Number = InNumber;
		Request = Rally::MakeRequest();
	}
	return self;
}

- (void)captureOutput:(AVCaptureOutput*)Output didOutputSampleBuffer:(CMSampleBufferRef)Sample fromConnection:(AVCaptureConnection*)Connection
{
	using namespace Rally;
	CVPixelBufferRef Picture = CMSampleBufferGetImageBuffer(Sample);
	if (!Picture) return;
	@autoreleasepool
	{
		// Time stamps are on the clock of the session. Work out how old the picture is and count back from now.
		const CMClockRef Host = CMClockGetHostTimeClock();
		CMTime Stamp = CMSampleBufferGetPresentationTimeStamp(Sample);
		if (CMClockRef Clock = self.Session.synchronizationClock) Stamp = CMSyncConvertTime(Stamp, Clock, Host);
		const double Age = CMTimeGetSeconds(CMTimeSubtract(CMClockGetTime(Host), Stamp));
		const double Started = FPlatformTime::Seconds();
		FSeenFrame Frame;
		Frame.Taken = Started - (FMath::IsFinite(Age) ? FMath::Clamp(Age, 0., .5) : .05);
		if (!FindBodies(Picture, Request, Frame)) return;
		Frame.Ready = FPlatformTime::Seconds();
		const FScopeLock Hold(&Desk->Lock);
		if (Desk->Session != Number) return;
		const double Gap = Frame.Ready - Desk->LastPicture;
		FCameraPace& Pace = Desk->Pace;
		if (Desk->LastPicture > 0. && Gap < 1.)
		{
			const double Share = Pace.Rate > 0. ? .05 : 1.;
			Pace.Rate = 1. / FMath::Lerp(Pace.Rate > 0. ? 1. / Pace.Rate : Gap, Gap, Share);
			Pace.Delay = FMath::Lerp(Pace.Delay, Frame.Ready - Frame.Taken, Share);
			Pace.Work = FMath::Lerp(Pace.Work, Frame.Ready - Started, Share);
		}
		Desk->LastPicture = Frame.Ready;
		Desk->State = ECameraState::Running;
		Desk->Frame = MoveTemp(Frame);
		Desk->bFresh = true;
	}
}
@end

namespace Rally
{
	namespace
	{
		NSArray<AVCaptureDevice*>* FindDevices()
		{
			// The one in the lid first, then one on a cable, then a phone on a stand. A paddle phone is no use as a camera.
			AVCaptureDeviceDiscoverySession* Search = [AVCaptureDeviceDiscoverySession discoverySessionWithDeviceTypes:@[
				AVCaptureDeviceTypeBuiltInWideAngleCamera, AVCaptureDeviceTypeExternal, AVCaptureDeviceTypeContinuityCamera ]
				mediaType:AVMediaTypeVideo position:AVCaptureDevicePositionUnspecified];
			return Search.devices;
		}

		/** At least 720 lines and no more than 1080, as fast as it goes up to 60 a second. */
		void ChooseFormat(AVCaptureDevice* Device)
		{
			AVCaptureDeviceFormat* Best = nil;
			AVFrameRateRange* BestRange = nil;
			double BestScore = -1.;
			for (AVCaptureDeviceFormat* Format in Device.formats)
			{
				const CMVideoDimensions Size = CMVideoFormatDescriptionGetDimensions(Format.formatDescription);
				if (Size.height < 700 || Size.height > 1100 || Size.width < Size.height) continue;
				for (AVFrameRateRange* Range in Format.videoSupportedFrameRateRanges)
				{
					const double Rate = FMath::Min(60., Range.maxFrameRate);
					if (Range.minFrameRate > 60.) continue;
					const double Score = Rate - .01 * Size.height;
					if (Score <= BestScore) continue;
					BestScore = Score;
					Best = Format;
					BestRange = Range;
				}
			}
			if (!Best) return;
			Device.activeFormat = Best;
			const CMTime Duration = BestRange.maxFrameRate > 60.5 ? CMTimeMake(1, 60) : BestRange.minFrameDuration;
			Device.activeVideoMinFrameDuration = Duration;
			Device.activeVideoMaxFrameDuration = Duration;
		}

		class FMacBodyCamera final : public IBodyCamera
		{
		public:
			FMacBodyCamera()
				: Desk(MakeShared<FDesk, ESPMode::ThreadSafe>())
			{
				Control = dispatch_queue_create("solis.camera.control", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INITIATED, 0));
				Pictures = dispatch_queue_create("solis.camera.pictures", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0));
			}

			virtual ~FMacBodyCamera() override { Stop(); }

			virtual void Start(const FString& Id, bool bMayAsk) override
			{
				if (!MayUseCamera()) return;
				const AVAuthorizationStatus Status = [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeVideo];
				if (Status == AVAuthorizationStatusAuthorized)
				{
					const FScopeLock Hold(&Desk->Lock);
					const bool bOpen = Desk->State == ECameraState::Starting || Desk->State == ECameraState::Running;
					if (bOpen && Id == Wanted) return;
				}
				Wanted = Id;
				bWanted = true;
				if (Status == AVAuthorizationStatusAuthorized) Open();
				else if (Status == AVAuthorizationStatusNotDetermined)
				{
					if (!bMayAsk)
					{
						Set(ECameraState::Off);
						return;
					}
					Set(ECameraState::Asking);
					if (bAsked) return;
					bAsked = true;
					FDeskRef Mine = Desk;
					[AVCaptureDevice requestAccessForMediaType:AVMediaTypeVideo completionHandler:^(BOOL bYes)
					{
						const FScopeLock Hold(&Mine->Lock);
						// The game opens it on its next look, if the player still wants it.
						if (Mine->State == ECameraState::Asking) Mine->State = bYes ? ECameraState::Off : ECameraState::Denied;
					}];
				}
				else Set(ECameraState::Denied);
			}

			virtual void Stop() override
			{
				bWanted = false;
				Close();
				Set(ECameraState::Off);
			}

			virtual ECameraState State() override
			{
				ECameraState Now;
				double Quiet, Opened;
				{
					const FScopeLock Hold(&Desk->Lock);
					Now = Desk->State;
					Opened = FPlatformTime::Seconds() - Desk->Opened;
					Quiet = FPlatformTime::Seconds() - FMath::Max(Desk->LastPicture, Desk->Opened);
				}
				if (!bWanted) return Now;
				// Permission has just been given, or a camera may have been plugged in again.
				if (Now == ECameraState::Off && [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeVideo] == AVAuthorizationStatusAuthorized) Open();
				else if ((Now == ECameraState::Missing && Opened > 2.) || (Now == ECameraState::Running && Quiet > 5.)) Open();
				else if (Now == ECameraState::Running && Quiet > 1.) return ECameraState::Stalled;
				// Open, but nothing has come from it yet.
				else if (Now == ECameraState::Starting && Opened > 6.) return ECameraState::Stalled;
				return Now;
			}

			virtual bool Take(FSeenFrame& Frame) override
			{
				const FScopeLock Hold(&Desk->Lock);
				if (!Desk->bFresh) return false;
				Desk->bFresh = false;
				Frame = Desk->Frame;
				return true;
			}

			virtual TArray<FCameraName> List() override
			{
				TArray<FCameraName> Names;
				@autoreleasepool
				{
					for (AVCaptureDevice* Device in FindDevices()) Names.Add({ FString(Device.uniqueID), FString(Device.localizedName) });
				}
				return Names;
			}

			virtual FString Current() const override
			{
				const FScopeLock Hold(&Desk->Lock);
				return Desk->Device;
			}

			virtual FCameraPace Pace() const override
			{
				const FScopeLock Hold(&Desk->Lock);
				return Desk->Pace;
			}

		private:
			void Set(ECameraState State)
			{
				const FScopeLock Hold(&Desk->Lock);
				Desk->State = State;
			}

			void Close()
			{
				{
					const FScopeLock Hold(&Desk->Lock);
					++Desk->Session;
					Desk->bFresh = false;
					Desk->Pace = {};
					Desk->LastPicture = 0.;
					Desk->Device.Reset();
				}
				FSolisBodyReader* Old = Reader;
				Reader = nil;
				// Stopping waits for the hardware. Not on the game thread.
				if (Old) dispatch_async(Control, ^{ [Old.Session stopRunning]; });
			}

			void Open()
			{
				Close();
				int32 Number;
				{
					const FScopeLock Hold(&Desk->Lock);
					Desk->State = ECameraState::Starting;
					Desk->Opened = FPlatformTime::Seconds();
					Number = Desk->Session;
				}
				FSolisBodyReader* Made = [[FSolisBodyReader alloc] initWithDesk:Desk session:Number];
				Made.Session = [[AVCaptureSession alloc] init];
				Reader = Made;
				FDeskRef Mine = Desk;
				NSString* Id = Wanted.GetNSString();
				dispatch_queue_t Queue = Pictures;
				dispatch_async(Control, ^{
					@autoreleasepool
					{
						FString Name;
						const bool bOpened = Connect(Made, Id, Queue, Name);
						const FScopeLock Hold(&Mine->Lock);
						if (Mine->Session != Number) return;
						Mine->Device = Name;
						if (!bOpened) Mine->State = ECameraState::Missing;
					}
				});
			}

			static bool Connect(FSolisBodyReader* Made, NSString* Id, dispatch_queue_t Queue, FString& Name)
			{
				@try
				{
					NSArray<AVCaptureDevice*>* All = FindDevices();
					AVCaptureDevice* Device = All.firstObject;
					for (AVCaptureDevice* Each in All) if ([Each.uniqueID isEqualToString:Id]) Device = Each;
					if (!Device) return false;
					// Center Stage moves and zooms the picture to follow people, which would hide exactly what is measured here.
					AVCaptureDevice.centerStageControlMode = AVCaptureCenterStageControlModeApp;
					AVCaptureDevice.centerStageEnabled = NO;
					NSError* Error = nil;
					AVCaptureDeviceInput* Input = [AVCaptureDeviceInput deviceInputWithDevice:Device error:&Error];
					AVCaptureVideoDataOutput* Output = [[AVCaptureVideoDataOutput alloc] init];
					AVCaptureSession* Session = Made.Session;
					if (!Input || ![Session canAddInput:Input] || ![Session canAddOutput:Output]) return false;
					Output.videoSettings = @{ (id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange) };
					// Always the newest picture. Anything that arrives during the work on the last one is dropped.
					Output.alwaysDiscardsLateVideoFrames = YES;
					[Output setSampleBufferDelegate:Made queue:Queue];
					[Session beginConfiguration];
					[Session addInput:Input];
					[Session addOutput:Output];
					AVCaptureConnection* Link = [Output connectionWithMediaType:AVMediaTypeVideo];
					if (Link.supportsVideoMirroring)
					{
						Link.automaticallyAdjustsVideoMirroring = NO;
						Link.videoMirrored = NO;
					}
					[Session commitConfiguration];
					// On the Mac the session picks its own format unless the device stays locked until it runs.
					const bool bLocked = [Device lockForConfiguration:&Error];
					if (bLocked) ChooseFormat(Device);
					[Session startRunning];
					if (bLocked) [Device unlockForConfiguration];
					Name = FString(Device.uniqueID);
					const CMVideoDimensions Size = CMVideoFormatDescriptionGetDimensions(Device.activeFormat.formatDescription);
					UE_LOG(LogRallyCamera, Display, TEXT("Camera on, %d by %d. Pictures stay in memory"), Size.width, Size.height);
					return Session.running;
				}
				@catch (NSException* Problem)
				{
					UE_LOG(LogRallyCamera, Warning, TEXT("The camera could not be opened: %s"), *FString(Problem.reason));
					return false;
				}
			}

			FDeskRef Desk;
			FSolisBodyReader* Reader = nil;
			dispatch_queue_t Control, Pictures;
			FString Wanted;
			bool bWanted = false, bAsked = false;
		};
	}

	TUniquePtr<IBodyCamera> MakeBodyCamera()
	{
		if (!MayUseCamera()) return nullptr;
		return MakeUnique<FMacBodyCamera>();
	}

#if !UE_BUILD_SHIPPING
	bool ReadBodies(const FString& File, FSeenFrame& Frame, double* Work, double* Processor)
	{
		@autoreleasepool
		{
			CIImage* Image = [CIImage imageWithContentsOfURL:[NSURL fileURLWithPath:File.GetNSString()]];
			if (!Image) return false;
			CVPixelBufferRef Picture = nullptr;
			NSDictionary* Options = @{ (id)kCVPixelBufferIOSurfacePropertiesKey : @{} };
			if (CVPixelBufferCreate(nullptr, size_t(Image.extent.size.width), size_t(Image.extent.size.height),
				kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, (__bridge CFDictionaryRef)Options, &Picture) != kCVReturnSuccess) return false;
			static CIContext* Context = [CIContext context];
			[Context render:Image toCVPixelBuffer:Picture];
			static VNDetectHumanBodyPoseRequest* Request = MakeRequest();
			const double Start = FPlatformTime::Seconds();
			const uint64 Used = clock_gettime_nsec_np(CLOCK_PROCESS_CPUTIME_ID);
			const bool bRead = FindBodies(Picture, Request, Frame);
			if (Processor) *Processor = 1.e-9 * double(clock_gettime_nsec_np(CLOCK_PROCESS_CPUTIME_ID) - Used);
			if (Work) *Work = FPlatformTime::Seconds() - Start;
			CVPixelBufferRelease(Picture);
			return bRead;
		}
	}
#endif
}

#endif
