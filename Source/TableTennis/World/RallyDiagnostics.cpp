#include "World/RallyCourt.h"

#if !UE_BUILD_SHIPPING
#include "AudioMixerBlueprintLibrary.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#include "World/RallyAnim.h"
#include "World/RallyMenu.h"
#include "World/RallyPlayer.h"
#if WITH_EDITOR
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkinWeightVertexBuffer.h"
#endif

using namespace Rally;

static TAutoConsoleVariable<int32> CVarReviewUI(TEXT("Rally.ReviewUI"), 0, TEXT("During a trace, 1 tests navigation, 2 selects two phones and 3 selects solo pairing."));

static TAutoConsoleVariable<int32> CVarTrace(TEXT("Rally.Trace"), 0, TEXT("Record poses until 0 or exit. Use -1 to capture every frame or >1 for every Nth frame in Saved/Review."));
static TAutoConsoleVariable<int32> CVarTraceSkip(TEXT("Rally.TraceSkip"), 0, TEXT("Skip this many initial screenshots in frames. Keep the complete motion trace."));
static TAutoConsoleVariable<int32> CVarInspect(TEXT("Rally.Inspect"), 0, TEXT("Trace camera. 1/2 sideline supports, 3 end support, 4/5 side, 6 court, 7/8 feet overhead, 9/10 front, 11 pool, 12 bay, 13 club, 14/15 shoes, 16/17 palm, 18 clamp, 19 undercarriage, 20/21 grip, 22/23 racket side, 24/25 behind server, 26/27 playing arm, 28/29 what a webcam facing either player would see."));
static TAutoConsoleVariable<int32> CVarAudioFrames(TEXT("Rally.AudioFrames"), 0, TEXT("Record this many traced frames of the game's own audio. Use -DeterministicAudio and allow time to export before exiting."));
static FAutoConsoleCommandWithWorldAndArgs OpenPage(TEXT("Rally.Page"), TEXT("For testing. Opens a menu page: 0 none, 1 title, 2 pairing, 3 pause, 4 settings, 5 help, 6 results, 7 step camera."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Arguments, UWorld* World)
	{
		if (ARallyCourt* Court = Cast<ARallyCourt>(UGameplayStatics::GetActorOfClass(World, ARallyCourt::StaticClass()))) Court->OpenMenu(Arguments.Num() ? ERallyPage(FCString::Atoi(*Arguments[0])) : ERallyPage::Title);
	}));

#if WITH_EDITOR
// Test the finished skin, including the split influence of toe and ankle.
// LOD0 source buffers stay resident in the editor. Cooked games need no
// extra copy of the vertex data or readback from the renderer.
static FVector2D SoleClearance(USkeletalMeshComponent* Body, double Floor)
{
	const FSkeletalMeshRenderData* Data = Body->GetSkeletalMeshRenderData();
	if (!Data || !Data->LODRenderData.IsValidIndex(0)) return FVector2D(999.);
	const FSkeletalMeshLODRenderData& LOD = Data->LODRenderData[0];
	const auto& Bind = LOD.StaticVertexBuffers.PositionVertexBuffer;
	FSkinWeightVertexBuffer* Weights = Body->GetSkinWeightBuffer(0);
	if (!Bind.GetVertexData() || !Weights || !Weights->GetDataVertexBuffer()->GetWeightData()) return FVector2D(999.);
	TArray<FMatrix44f> Matrices;
	Body->GetCurrentRefToLocalMatrices(Matrices, 0);
	const FVector Left = Body->GetSocketLocation(TEXT("ball_l")), Right = Body->GetSocketLocation(TEXT("ball_r"));
	FVector2D Minimum(999.);
	for (uint32 V = 0; V < Bind.GetNumVertices(); ++V)
	{
		if (Bind.VertexPosition(V).Z > 5.f) continue;
		const FVector Local(USkinnedMeshComponent::GetSkinnedVertexPosition(Body, V, LOD, *Weights, Matrices));
		const FVector World = Body->GetComponentTransform().TransformPosition(Local);
		const int32 Side = FVector::DistSquared2D(World, Left) < FVector::DistSquared2D(World, Right) ? 0 : 1;
		Minimum[Side] = FMath::Min(Minimum[Side], World.Z - Floor);
	}
	return Minimum;
}
#endif

void ARallyCourt::StartMotionRecording()
{
	RecordingDir = FPaths::ProjectSavedDir() / TEXT("Motion") /
		(FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S-")) + FGuid::NewGuid().ToString().Left(8));
	MotionRows = TEXT("time,qx,qy,qz,qw,gx,gy,gz,ax,ay,az,rx,ry,rz\n");
	TimingRows = TEXT("time,arrival,processed,trace_frame,hand\n");
	ControlRows = TEXT("trace_frame,recentre,main,pause\n");
	FlushRecording();
	if (!RecordingDir.IsEmpty())
		UE_LOG(LogTemp, Display, TEXT("Recording player 1 motion in %s"), *FPaths::ConvertRelativePathToFull(RecordingDir));
}

void ARallyCourt::RecordMotion(const FPaddleMotionEvent& Event)
{
	const FPaddleMotionSample& S = Event.Sample;
	const FVector4f& Q = S.Attitude;
	// The wire format omits gravity. Derive it in device axes for the
	// original 14-column replay format. Preserve the raw attitude itself.
	const FVector G = FQuat(Q.X, Q.Y, Q.Z, Q.W).GetNormalized().UnrotateVector(-FVector::UpVector);
	const FVector3f& A = S.UserAcceleration;
	const FVector3f& R = S.RotationRate;
	MotionRows += FString::Printf(TEXT("%.9f,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g\n"),
		S.Time, Q.X, Q.Y, Q.Z, Q.W, G.X, G.Y, G.Z, A.X, A.Y, A.Z, R.X, R.Y, R.Z);
	// Trace samples the prior pose before PollControls. This input is
	// applied to the pose at the next zero-based trace row.
	TimingRows += FString::Printf(TEXT("%.9f,%.9f,%.9f,%d,%d\n"), S.Time, Event.ArrivalTime,
		FPlatformTime::Seconds(), TraceFrame, int32(Event.Hand));
}

void ARallyCourt::FlushRecording()
{
	if (RecordingDir.IsEmpty()) return;
	const auto Append = [this](FString& Rows, const TCHAR* Name)
	{
		if (Rows.IsEmpty()) return true;
		if (!FFileHelper::SaveStringToFile(Rows, *(RecordingDir / Name),
			FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_Append)) return false;
		Rows.Reset();
		return true;
	};
	if (!Append(MotionRows, TEXT("samples.csv")) || !Append(TimingRows, TEXT("timing.csv")) ||
		!Append(ControlRows, TEXT("controls.csv")) || !Append(Traced, TEXT("Trace.csv")))
	{
		UE_LOG(LogTemp, Error, TEXT("Cannot write motion recording in %s"), *RecordingDir);
		RecordingDir.Reset();
		Traced.Reset();
	}
	LastRecordingWrite = FPlatformTime::Seconds();
}

void ARallyCourt::FinishTrace()
{
	FlushRecording();
	if (!Traced.IsEmpty())
	{
		FFileHelper::SaveStringToFile(Traced, *(FPaths::ProjectSavedDir() / TEXT("Trace.csv")));
		Traced.Reset();
	}
	TraceTime = 0.;
	TraceFrame = 0;
}

void ARallyCourt::InspectCourt()
{
	const int32 Angle = CVarInspect.GetValueOnGameThread();
	if (!Angle || !CVarTrace.GetValueOnGameThread() || bTwoPlayers) return;
	const auto SetView = [this](FVector Eye, FVector Target, float Fov)
	{
		const FTransform& Court = GetActorTransform();
		const FVector From = Court.TransformPosition(Eye);
		Cameras[0]->SetActorLocationAndRotation(From, (Court.TransformPosition(Target) - From).Rotation());
		Cameras[0]->GetCameraComponent()->SetFieldOfView(Fov);
	};
	// Distances in centimetres from the middle of the table surface.
	if (Angle == 1) SetView({230, -303, -54}, {297, -383, -65}, 45.f);
	else if (Angle == 2) SetView({501, -427, -54}, {587, -387, -66}, 39.f);
	else if (Angle == 3) SetView({554, -129, -47}, {663, -168, -62}, 46.f);
	else if (Angle == 6) SetView({0., 0., 940.}, {0., 0., 0.}, 55.f);
	else if (Angle == 11) SetView({947., 40., 147.}, {1700., 565., -63.}, 72.f);
	else if (Angle == 12) SetView({2310., 60., 82.}, {6081., 910., -142.}, 60.f);
	else if (Angle == 13) SetView({592., -231., 108.}, {-512., 57., 45.}, 63.f);
	else if (Angle == 18) SetView({-103., 151., 14.}, {0., 80., -3.}, 31.f);
	else if (Angle == 19) SetView({-56., -235., -41.}, {-33., -36., -45.}, 48.f);
	else if ((Angle == 20 || Angle == 21) && Players.IsValidIndex(0) && Players[0])
	{
		Players[0]->SetClear(false, 0.f);
		const FTransform& Grip = Players[0]->Paddle->GetComponentTransform();
		const FVector Target = Grip.TransformPositionNoScale(FVector(0., 0., 3.));
		const FVector Eye = Target + Grip.TransformVectorNoScale(FVector(Angle == 20 ? 61. : -61., 9., 8.));
		Cameras[0]->SetActorLocationAndRotation(Eye, FRotationMatrix::MakeFromXZ(Target - Eye, Grip.GetUnitAxis(EAxis::Z)).Rotator());
		Cameras[0]->GetCameraComponent()->SetFieldOfView(38.f);
	}
	else if (Angle == 28 || Angle == 29)
	{
		// A laptop on the table, for checking the body tracking against a known place.
		const double Sign = Angle == 28 ? 1. : -1.;
		if (Players.IsValidIndex(Angle - 28) && Players[Angle - 28]) Players[Angle - 28]->SetClear(false, 0.f);
		SetView({34. * Sign, 0., 36.}, {-200. * Sign, 0., 36.}, 68.f);
	}
	else if (Angle == 26 || Angle == 27)
	{
		// Keep the elbow, hitting shoulder and racket on the near side
		// of the camera even when the player moves out to a wide ball.
		const int32 Side = Angle - 26;
		if (!Players.IsValidIndex(Side) || !Players[Side]) return;
		Players[Side]->SetClear(false, 0.f);
		const double Sign = Side ? -1. : 1.;
		FVector Aim = GetActorTransform().InverseTransformPosition(Players[Side]->GetActorLocation());
		Aim += FVector(12. * Sign, 9. * Sign, 80.);
		SetView(Aim + FVector(360. * Sign, 246. * Sign, 94.), Aim, 42.f);
	}
	else if (Angle == 24 || Angle == 25)
	{
		// Keep the end line, sideline and both shoes visible from behind the server.
		if (Players.IsValidIndex(0) && Players[0]) Players[0]->SetClear(false, 0.f);
		const double Sign = Angle == 24 ? 1. : -1.;
		SetView({-522. * Sign, -123. * Sign, 167.}, {-186. * Sign, -68. * Sign, -4.}, 50.f);
	}
	else if (Angle == 22 || Angle == 23)
	{
		if (Players.IsValidIndex(0) && Players[0]) Players[0]->SetClear(false, 0.f);
		const double Sign = Angle == 22 ? 1. : -1.;
		// Include the rear shoe when the server steps out towards the camera.
		SetView({-447. * Sign, 223. * Sign, 94.}, {-182. * Sign, -58. * Sign, -4.}, 50.f);
	}
	else if ((Angle >= 4 && Angle <= 5) || (Angle >= 7 && Angle <= 10) || (Angle >= 14 && Angle <= 17))
	{
		// Overhead the head and shoulder can hide the handle at impact.
		// Keep the match material so the entire sweep remains visible.
		if (Angle != 7 && Angle != 8 && Players.IsValidIndex(0) && Players[0]) Players[0]->SetClear(false, 0.f);
		const double Sign = Angle == 4 || Angle == 7 || Angle == 9 || Angle == 14 || Angle == 16 ? 1. : -1.;
		const FVector Aim(-198. * Sign, -46. * Sign, 7.);
		if (Angle < 6) SetView(Aim + FVector(62. * Sign, 529. * Sign, 41.), Aim, 42.f);
		else if (Angle < 9) SetView(Aim + FVector(-1. * Sign, 0., 434.), Aim, 37.f);
		else if (Angle < 11) SetView(Aim + FVector(377. * Sign, -266. * Sign, 48.), Aim, 45.f);
		else if (Angle < 16) SetView({-127. * Sign, -262. * Sign, -44.}, {-205. * Sign, -75. * Sign, -53.}, 36.f);
		else SetView({-93. * Sign, 70. * Sign, 79.}, {-169. * Sign, -56. * Sign, 30.}, 33.f);
	}
}

void ARallyCourt::Trace(float Delta)
{
	if (!CVarTrace.GetValueOnGameThread() && RecordingDir.IsEmpty())
	{
		TraceContact = FVector2D::ZeroVector;
		if (TraceFrame) FinishTrace();
		return;
	}
	if (!Players.IsValidIndex(1) || !Players[0] || !Players[1]) return;
	const int32 Every = CVarTrace.GetValueOnGameThread();
	++TraceFrame;
	const int32 Frames = CVarAudioFrames.GetValueOnGameThread();
	if (Frames > 0 && GetWorld()->GetAudioDeviceRaw())
	{
		if (TraceFrame == 1) UAudioMixerBlueprintLibrary::StartRecordingOutput(this, Frames / 60.f);
		if (TraceFrame == Frames + 1)
		{
			const FString Name = FString::Printf(TEXT("Solis-%u"), FPlatformProcess::GetCurrentProcessId());
			UAudioMixerBlueprintLibrary::StopRecordingOutput(this, EAudioRecordingExportType::WavFile, Name, FString());
			UE_LOG(LogTemp, Display, TEXT("Rally sound exported to BouncedWavFiles/%s.wav"), *Name);
		}
	}
	const int32 Review = CVarReviewUI.GetValueOnGameThread();
	if (Review) ReviewNavigation(Review);
	if (TraceFrame > CVarTraceSkip.GetValueOnGameThread() && (Every == -1 || (Every > 1 && TraceFrame % Every == 0)))
	{
		const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / FString::Printf(TEXT("Review/Frame%06d.png"), TraceFrame));
		// Isolated inspection shots need the whole frame, including the
		// shoes under the timing prompt. Keep the HUD in match recordings.
		const bool bShowUI = bTwoPlayers || !CVarInspect.GetValueOnGameThread();
		FScreenshotRequest::RequestScreenshot(Path, bShowUI, false);
	}
	const TCHAR* Bones[] = {
		TEXT("pelvis"), TEXT("spine_03"), TEXT("neck_01"), TEXT("head"),
		TEXT("upperarm_l"), TEXT("lowerarm_l"), TEXT("hand_l"), TEXT("upperarm_r"), TEXT("lowerarm_r"), TEXT("hand_r"),
		TEXT("middle_01_l"), TEXT("ring_01_l"), TEXT("index_01_l"), TEXT("pinky_01_l"),
		TEXT("middle_03_l"), TEXT("ring_03_l"), TEXT("index_03_l"), TEXT("pinky_03_l"),
		TEXT("ball_l"), TEXT("ball_r"), TEXT("calf_l"), TEXT("calf_r"), TEXT("foot_l"), TEXT("foot_r"),
		TEXT("thigh_l"), TEXT("thigh_r")
	};
	if (TraceFrame == 1)
	{
		Traced = TEXT("time,delta,phase,hitter,ball.x,ball.y,ball.z,eye.x,eye.y,eye.z,aim.x,aim.y,aim.z");
		for (int32 P = 0; P < 2; ++P)
		{
			for (const TCHAR* Name : Bones) Traced += FString::Printf(TEXT(",%s%d.x,%s%d.y,%s%d.z"), Name, P, Name, P, Name, P);
			Traced += FString::Printf(TEXT(",blade%d.x,blade%d.y,blade%d.z,normal%d.x,normal%d.y,normal%d.z,wrist%d,gap%d,raiseL%d,raiseR%d,palm%d,doing%d"), P, P, P, P, P, P, P, P, P, P, P, P);
#if WITH_EDITOR
			Traced += FString::Printf(TEXT(",soleL%d,soleR%d"), P, P);
#endif
		}
		Traced += TEXT(",freeWrist0,freeWrist1,hfov,shaft0.x,shaft0.y,shaft0.z,shaft1.x,shaft1.y,shaft1.z");
		Traced += TEXT(",target0.x,target0.y,target0.z,target1.x,target1.y,target1.z");
		Traced += TEXT(",velocity.x,velocity.y,velocity.z,spin.x,spin.y,spin.z,closing,slip,impact.x,impact.y,impact.z");
		if (!RecordingDir.IsEmpty())
		{
			// The displayed ball is interpolated. Save the independent
			// fixed-step state and receiver's forecast in metres as well.
			Traced += TEXT(",owed,pace,phase_time,demo,paused,server,rally,score0,score1,sim.x,sim.y,sim.z");
			Traced += TEXT(",root0.x,root0.y,root1.x,root1.y,forecast,opens,ideal,closes,plan.x,plan.y,plan.z,leaves,under");
			Traced += TEXT(",swing,peak,hand.x,hand.y,hand.z,meeting,until,stroke,wing,used_peak");
		}
		Traced += TEXT(",strike_side,tracked,face.x,face.y,face.z,along.x,along.y,along.z,offset.x,offset.y,offset.z,until0,since0,run0.x,run0.y,want.x,want.y,want.z,wantface.x,wantface.y,wantface.z");
		Traced += LINE_TERMINATOR;
	}
	const auto Put = [this](const FVector& V) { Traced += FString::Printf(TEXT(",%.3f,%.3f,%.3f"), V.X, V.Y, V.Z); };
	// The moment that was drawn last, which is the one before this frame's time is added.
	Traced += FString::Printf(TEXT("%.5f,%.5f,%d,%d"), TraceTime, Delta, int32(Match->Phase), Match->Hitter);
	TraceTime += Delta;
	Put(BallMesh->Bounds.Origin);
	Put(Cameras[0]->GetActorLocation());
	Put(Cameras[0]->GetActorForwardVector() * 100.);
	for (int32 P = 0; P < 2; ++P)
	{
		for (const TCHAR* Name : Bones) Put(Players[P]->Body->GetSocketLocation(Name));
		const FTransform& Grip = Players[P]->Paddle->GetComponentTransform();
		Put(Grip.GetLocation() + Grip.GetUnitAxis(EAxis::Z) * (100. * Court::GripToBlade));
		Put(Grip.GetUnitAxis(EAxis::X));
		const URallyAnim* Anim = Cast<URallyAnim>(Players[P]->Body->GetAnimInstance());
		if (Anim)
		{
			Traced += FString::Printf(TEXT(",%.2f,%.3f,%.2f,%.2f,%.3f"), Anim->WristBend(), Anim->GripGap(),
				Anim->Footwork.Feet[0].Raised, Anim->Footwork.Feet[1].Raised, Players[P]->PalmWeight);
		}
		else Traced += TEXT(",0,0,0,0,0");
		Traced += TEXT(",") + Players[P]->Describe().Replace(TEXT(","), TEXT(";"));
#if WITH_EDITOR
		if (Match->Hitter == P && (Match->Phase == EPhase::Toss || TraceContact.X > 0.))
		{
			const FVector2D Soles = SoleClearance(Players[P]->Body, GetActorLocation().Z + 100. * Court::FloorZ);
			Traced += FString::Printf(TEXT(",%.4f,%.4f"), Soles.X, Soles.Y);
		}
		else Traced += TEXT(",,");
#endif
	}
	for (const ARallyPlayer* Player : Players)
	{
		const URallyAnim* Anim = Cast<URallyAnim>(Player->Body->GetAnimInstance());
		Traced += FString::Printf(TEXT(",%.2f"), Anim ? Anim->WristBend(false) : 0.);
	}
	Traced += FString::Printf(TEXT(",%.4f"), Cameras[0]->GetCameraComponent()->FieldOfView);
	for (int32 P = 0; P < 2; ++P) Put(Players[P]->Paddle->GetComponentTransform().GetUnitAxis(EAxis::Z));
	for (int32 P = 0; P < 2; ++P) Put(Players[P]->PaddleTarget.GetUnitAxis(EAxis::Z));
	// Match velocities in m/s, rotation in rad/s. Closing and slip are
	// sampled on the contact tick, even if several ticks led to this pose.
	Put(Match->Ball.Velocity);
	Put(Match->Ball.Spin);
	Traced += FString::Printf(TEXT(",%.3f,%.3f"), TraceContact.X, TraceContact.Y);
	Put(TraceContact.X > 0. ? GetActorTransform().TransformPosition(Match->Bodies[Match->Hitter].StrikePoint * 100.) : FVector::ZeroVector);
	if (!RecordingDir.IsEmpty())
	{
		const FPlayerBody& Near = Match->Bodies[0];
		const FVector2D& Far = Match->Bodies[1].Position;
		const FIntercept& Plan = Match->Bodies[1 - Match->Hitter].Plan;
		const FSwing& Hand = Inputs[0].Swing;
		const FVector& Sim = Match->Ball.Position;
		Traced += FString::Printf(TEXT(",%.9f,%.6f,%.6f,%d,%d,%d,%d,%d,%d,%.9f,%.9f,%.9f"),
			Owed, Match->BallSeconds(1.), Match->PhaseTime, int32(bDemo), int32(GetWorld()->IsPaused()),
			Match->Server, Match->RallyLength, Match->Score[0], Match->Score[1], Sim.X, Sim.Y, Sim.Z);
		Traced += FString::Printf(TEXT(",%.6f,%.6f,%.6f,%.6f,%d,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%d,%d"),
			Near.Position.X, Near.Position.Y, Far.X, Far.Y, int32(Plan.bValid), Match->Real(Plan.Opens),
			Match->Real(Plan.Time), Match->Real(Plan.Closes), Plan.Position.X, Plan.Position.Y, Plan.Position.Z,
			int32(Plan.bLeavesTable), int32(Plan.bUnderspin));
		Traced += FString::Printf(TEXT(",%d,%.9f,%.6f,%.6f,%.6f,%d,%.6f,%d,%d,%.9f"),
			Hand.Id, Hand.PeakTime, Hand.Velocity.X, Hand.Velocity.Y, Hand.Velocity.Z, int32(Near.Meeting.bValid),
			Near.Meeting.In, int32(Near.Stroke), int32(Near.bForehand), Near.StrikePeakTime);
	}
	// The actual rubber that struck the ball, for either end. The
	// current guard may already be changing for the next reception.
	Traced += TraceContact.X <= 0. ? TEXT(",0") :
		Match->Bodies[Match->Hitter].Path.bForehand ? TEXT(",1") : TEXT(",-1");
	// What the near player's phone is doing, to compare with the paddle drawn above.
	const FPaddlePose& Held = Inputs[0].Pose;
	Traced += FString::Printf(TEXT(",%d"), int32(Held.bTracked));
	Put(Held.Face);
	Put(Held.Along);
	Put(Held.Offset);
	const FPlayerBody& Near = Match->Bodies[0];
	Traced += FString::Printf(TEXT(",%.4f,%.4f,%.3f,%.3f"), Near.Meeting.bValid ? Near.Meeting.In : -1., Near.SinceStrike, Near.Velocity.X, Near.Velocity.Y);
	const FTransform& Aim = Players[0]->PaddleTarget;
	Put(Aim.GetLocation() + Aim.GetUnitAxis(EAxis::Z) * (100. * Court::GripToBlade));
	Put(Aim.GetUnitAxis(EAxis::X));
	Traced += LINE_TERMINATOR;
	TraceContact = FVector2D::ZeroVector;
	if (!RecordingDir.IsEmpty())
	{
		// The local controller test feeds recorded motions in real time.
		static const double FlushInterval = FParse::Param(FCommandLine::Get(), TEXT("RallyLoopback")) ? .033 : .25;
		if (FPlatformTime::Seconds() - LastRecordingWrite >= FlushInterval) FlushRecording();
	}
}

void ARallyCourt::Survey(float Delta)
{
	for (int32 P = 0; P < Players.Num(); ++P)
	{
		const URallyAnim* Anim = Players[P] ? Cast<URallyAnim>(Players[P]->Body->GetAnimInstance()) : nullptr;
		if (!Anim) return;
		const double Gap = Anim->GripGap();
		SurveyGap[P] += Gap;
		SurveyWorst[P] = FMath::Max(SurveyWorst[P], Gap);
		SurveyLoose[P] += Gap > 3.;
		if (Gap > 15. && Gap >= SurveyWorst[P]) UE_LOG(LogTemp, Display, TEXT("Rally survey: %s paddle %.0f cm off, %s"), P == 0 ? TEXT("near") : TEXT("far"), Gap, *Players[P]->Describe());
		if (Players[P]->ContactError >= 0.) { SurveyMiss[P] += Players[P]->ContactError; ++SurveyHits[P]; }
	}
	++SurveyFrames;
	if ((SurveyTime += Delta) < 10.) return;
	for (int32 P = 0; P < 2; ++P)
	{
		UE_LOG(LogTemp, Display, TEXT("Rally survey %s: %.1f fps. Paddle off its path %.1f cm on average, %.1f at worst, over 3 cm in %.1f%% of frames. At contact %.1f cm from the ball over %d hits. Score %d:%d"),
			P == 0 ? TEXT("near") : TEXT("far"), SurveyFrames / SurveyTime, SurveyGap[P] / SurveyFrames, SurveyWorst[P], 100. * SurveyLoose[P] / SurveyFrames,
			SurveyHits[P] ? SurveyMiss[P] / SurveyHits[P] : 0., SurveyHits[P], Match->Score[0], Match->Score[1]);
		SurveyGap[P] = SurveyWorst[P] = SurveyMiss[P] = 0.;
		SurveyLoose[P] = SurveyHits[P] = 0;
	}
	SurveyTime = 0.;
	SurveyFrames = 0;
}

#endif
