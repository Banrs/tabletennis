#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_MAC

#include "BodyCamera.h"
#include "BodyTracker.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

using namespace Rally;

namespace
{
	constexpr auto TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;

	/** Numbers of a trace by the name of their column. */
	struct FTraceFile
	{
		TMap<FString, int32> Names;
		TArray<TArray<FString>> Rows;

		bool Load(const FString& Path)
		{
			TArray<FString> Lines;
			if (!FFileHelper::LoadFileToStringArray(Lines, *Path) || Lines.Num() < 2) return false;
			TArray<FString> Head;
			Lines[0].ParseIntoArray(Head, TEXT(","), false);
			for (int32 I = 0; I < Head.Num(); ++I) Names.Add(Head[I], I);
			for (int32 I = 1; I < Lines.Num(); ++I) Lines[I].ParseIntoArray(Rows.AddDefaulted_GetRef(), TEXT(","), false);
			return true;
		}
		double Number(int32 Row, const FString& Name) const { return FCString::Atod(*Rows[Row][Names[Name]]); }
		FVector Vector(int32 Row, const FString& Name) const
		{
			return { Number(Row, Name + TEXT(".x")), Number(Row, Name + TEXT(".y")), Number(Row, Name + TEXT(".z")) };
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNoCameraTest, "Rally.Camera.NeverInTests", TestFlags)
bool FNoCameraTest::RunTest(const FString&)
{
	TestFalse(TEXT("A test run may not use the camera"), MayUseCamera());
	TestTrue(TEXT("And cannot get hold of one"), MakeBodyCamera() == nullptr);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBodyStillsTest, "Rally.Camera.Stills", TestFlags)
bool FBodyStillsTest::RunTest(const FString&)
{
	// Pictures the game took of its own players with Rally.Inspect 28 or 29, and the trace that says where they stood.
	const FString Folder = FPlatformMisc::GetEnvironmentVariable(TEXT("RALLY_STILLS"));
	if (Folder.IsEmpty())
	{
		AddWarning(TEXT("Set RALLY_STILLS to a Saved folder made by Scripts/camera-stills.sh to check real poses"));
		return true;
	}
	FTraceFile Trace;
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *(Folder / TEXT("Review/Frame*.png")), true, false);
	Files.Sort();
	if (!TestTrue(TEXT("There are pictures and a trace"), Files.Num() > 0 && Trace.Load(Folder / TEXT("Trace.csv")))) return false;
	const int32 P = FPlatformMisc::GetEnvironmentVariable(TEXT("RALLY_STILLS_PLAYER")) == TEXT("1") ? 1 : 0;
	const double Dir = P ? -1. : 1.;

	FBodyTracker Tracker;
	Tracker.Begin(1);
	int32 Found = 0, Several = 0, Steady = 0, Read = 0;
	double Work = 0., Processor = 0., Slowest = 0., HipOff = 0., Light = 0.;
	TArray<double> Side, Back, SideOnly, Trust, NeckHip, Focal;
	FVector2D Home = FVector2D::ZeroVector, Sum = FVector2D::ZeroVector;
	TArray<FVector2D> Before;
	bool bHome = false;
	FString Table = TEXT("time,true.side,true.back,seen.side,seen.back,weight,torso,shoulders,confidence\n");
	for (const FString& File : Files)
	{
		// The row after a picture holds the pose that was drawn in it.
		const int32 Row = FCString::Atoi(*File.Mid(5));
		if (!Trace.Rows.IsValidIndex(Row) || Trace.Rows[Row].Num() < 40) continue;
		FSeenFrame Frame;
		double Took = 0., Used = 0.;
		if (!ReadBodies(Folder / TEXT("Review") / File, Frame, &Took, &Used)) continue;
		++Read;
		// The first call loads the model.
		if (Read > 3) { Work += Took; Processor += Used; Slowest = FMath::Max(Slowest, Took); }
		Light += Frame.Light;
		const double Time = Trace.Number(Row, TEXT("time"));
		Frame.Taken = Frame.Ready = Time + 1.;
		const FString Me = FString::FromInt(P);
		const FVector Eye = Trace.Vector(Row, TEXT("eye"));
		const FVector Pelvis = (Trace.Vector(Row, TEXT("pelvis") + Me) - Eye) / 100.;
		const FVector Neck = (Trace.Vector(Row, TEXT("neck_01") + Me) - Eye) / 100.;
		const double Lens = .5 * Frame.Width / FMath::Tan(FMath::DegreesToRadians(.5 * Trace.Number(Row, TEXT("hfov"))));
		// In the player's own axes. The lens looks along the court.
		const FVector2D True(Pelvis.Y * Dir, -Pelvis.X * Dir);
		Tracker.Lens = Lens;
		Found += Frame.Bodies.Num() > 0;
		Several += Frame.Bodies.Num() > 1;
		if (Frame.Bodies.Num())
		{
			const FSeenBody& Body = Frame.Bodies[0];
			const FVector2D Drawn(-True.X * Lens / True.Y, Pelvis.Z * Lens / True.Y);
			if (Body[EJoint::Root].Confidence > .15) { HipOff += FVector2D::Distance(Body[EJoint::Root].At, Drawn); ++Steady; }
			Trust.Add(FMath::Min(Body[EJoint::Root].Confidence, Body[EJoint::Neck].Confidence));
			NeckHip.Add((Neck - Pelvis).Size());
		}
		Tracker.See(Frame);
		Before.Add(True);
		const FBodyReading Now = Tracker.Read(0, Frame.Taken);
		if (Tracker.IsReady() && !bHome)
		{
			bHome = true;
			int32 Count = 0;
			for (int32 I = FMath::Max(0, Before.Num() - 30); I < Before.Num(); ++I, ++Count) Sum += Before[I];
			Home = Sum / Count;
			AddInfo(FString::Printf(TEXT("Stood still at %.1f s, %.2f m from the camera"), Time, Home.Y));
		}
		if (bHome && Now.Weight > .9)
		{
			Side.Add(FMath::Abs(Now.Metres.X - (True.X - Home.X)));
			Back.Add(FMath::Abs(Now.Metres.Y - (True.Y - Home.Y)));
		}
		const FSeenBody Blank;
		const FSeenBody& First = Frame.Bodies.Num() ? Frame.Bodies[0] : Blank;
		Table += FString::Printf(TEXT("%.3f,%.4f,%.4f,%.4f,%.4f,%.2f,%.4f,%.4f,%.2f\n"), Time, True.X - Home.X, True.Y - Home.Y, Now.Metres.X, Now.Metres.Y, Now.Weight,
			FVector2D::Distance(First[EJoint::Neck].At, First[EJoint::Root].At), FVector2D::Distance(First[EJoint::LeftShoulder].At, First[EJoint::RightShoulder].At),
			FMath::Min(First[EJoint::Root].Confidence, First[EJoint::Neck].Confidence));
	}
	FFileHelper::SaveStringToFile(Table, *(Folder / TEXT("Seen.csv")));
	const auto Share = [](TArray<double>& Values, double At) { Values.Sort(); return Values.IsEmpty() ? -1. : Values[FMath::Min(Values.Num() - 1, int32(At * Values.Num()))]; };
	const auto Mean = [](const TArray<double>& Values) { double S = 0.; for (double V : Values) S += V; return Values.IsEmpty() ? -1. : S / Values.Num(); };
	AddInfo(FString::Printf(TEXT("%d pictures, somebody found in %d, more than one in %d. Confidence %.2f, light %.2f, neck to pelvis %.2f m"),
		Read, Found, Several, Share(Trust, .5), Light / FMath::Max(1, Read), Mean(NeckHip)));
	AddInfo(FString::Printf(TEXT("%.1f ms a picture, %.1f at most, %.1f ms of processor time. Hips %.1f%% of the picture height from where they were drawn"),
		1000. * Work / FMath::Max(1, Read - 3), 1000. * Slowest, 1000. * Processor / FMath::Max(1, Read - 3), 100. * HipOff / FMath::Max(1, Steady)));
	AddInfo(FString::Printf(TEXT("Side: mean %.1f cm, 95%% under %.1f cm. Front to back: mean %.1f cm, 95%% under %.1f cm. %d readings"),
		100. * Mean(Side), 100. * Share(Side, .95), 100. * Mean(Back), 100. * Share(Back, .95), Side.Num()));
	TestTrue(TEXT("The players are recognised"), Found > .95 * Read);
	return true;
}

#endif
