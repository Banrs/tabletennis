#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "SwingReader.h"
#include "HAL/PlatformMisc.h"
#include "Misc/FileHelper.h"
#include "Tests/TestFlags.h"

namespace Rally::Replay
{
	enum class EShot { Drive, Push, Flick, Block, Open, Chop, Lob, Smash, CutServe, SideServe, PlainServe };

	struct FBlock
	{
		const TCHAR* Name;
		EShot Shot;
		bool bForehand;
		/** 1 down the line, -1 crosscourt, 0 to the middle. */
		int32 Aim;
		/** Phone seconds, marked in the raw capture. A detector that fires on recovery can pass every count-only check. */
		TArray<double> Peaks;
		bool IsServe() const { return Shot >= EShot::CutServe; }
	};

	/** The block session of 20 December 2026. The phone connected twice, and faced another way the second time. */
	inline constexpr double SecondConnection = 322600.;

	/** Whether the player has held the phone upright yet, ready to be centred. */
	inline bool CanCentre(double Time) { return Time >= (Time < SecondConnection ? 321565.467 : 322700.100); }

	inline TConstArrayView<FBlock> Blocks()
	{
		static const FBlock All[] = {
			{ TEXT("forehand loop"), EShot::Drive, true, 0, { 321705.54, 321706.40, 321707.23, 321708.01, 321708.81, 321709.65 } },
			{ TEXT("backhand loop"), EShot::Drive, false, 0, { 321712.00, 321712.71, 321713.42, 321714.16, 321714.91, 321715.63 } },
			{ TEXT("forehand loop down the line"), EShot::Drive, true, 1, { 321717.97, 321718.81, 321719.64, 321720.55, 321721.44, 321722.29, 321723.14, 321724.04 } },
			{ TEXT("backhand loop down the line"), EShot::Drive, false, 1, { 321726.51, 321727.31, 321728.05, 321728.80, 321729.54, 321730.29, 321731.09, 321731.87 } },
			{ TEXT("forehand loop crosscourt"), EShot::Drive, true, -1, { 321734.64, 321735.39, 321736.20, 321737.00, 321737.81, 321738.58, 321739.43, 321740.25 } },
			{ TEXT("backhand loop crosscourt"), EShot::Drive, false, -1, { 321741.51, 321742.28, 321743.00, 321743.75, 321744.56, 321745.29, 321746.06 } },
			{ TEXT("forehand push"), EShot::Push, true, 0, { 321750.09, 321751.69, 321753.39, 321755.19, 321756.79, 321758.55 } },
			{ TEXT("backhand push"), EShot::Push, false, 0, { 321760.47, 321762.05, 321763.68, 321765.49, 321767.08 } },
			{ TEXT("forehand flick"), EShot::Flick, true, 0, { 321866.22, 321867.65, 321869.20, 321870.73, 321872.15, 321873.64 } },
			{ TEXT("backhand flick"), EShot::Flick, false, 0, { 321875.36, 321876.90, 321878.55, 321880.14, 321881.73, 321883.33 } },
			{ TEXT("forehand block"), EShot::Block, true, 0, { 322020.36, 322021.03, 322021.69, 322022.37, 322023.00, 322023.68, 322024.31 } },
			{ TEXT("backhand block"), EShot::Block, false, 0, { 322025.42, 322026.04, 322026.67, 322027.29, 322027.87, 322028.50 } },
			{ TEXT("forehand drive"), EShot::Drive, true, 0, { 322135.09, 322135.85, 322136.61, 322137.36, 322138.13, 322138.91, 322139.69, 322140.43, 322141.15, 322141.92 } },
			{ TEXT("backhand drive"), EShot::Drive, false, 0, { 322143.60, 322144.29, 322144.99, 322145.72, 322146.42, 322147.12, 322147.81, 322148.49 } },
			{ TEXT("forehand loop again"), EShot::Drive, true, 0, { 322151.60, 322152.42, 322153.17, 322153.93, 322154.69, 322155.43, 322156.20, 322157.00 } },
			{ TEXT("backhand loop again"), EShot::Drive, false, 0, { 322158.51, 322159.20, 322159.90, 322160.65, 322161.37, 322162.09, 322162.78, 322163.47 } },
			{ TEXT("forehand opening loop"), EShot::Open, true, 0, { 322201.62, 322202.98, 322204.25, 322205.43, 322206.77, 322208.01, 322209.29, 322210.51 } },
			{ TEXT("backhand opening loop"), EShot::Open, false, 0, { 322216.99, 322217.93, 322219.69, 322221.62, 322223.07, 322224.38, 322225.77, 322227.06, 322229.09, 322230.35 } },
			{ TEXT("forehand chop"), EShot::Chop, true, 0, { 322254.67, 322256.54, 322258.30, 322260.14, 322261.99, 322263.88 } },
			{ TEXT("backhand chop"), EShot::Chop, false, 0, { 322268.85, 322270.61, 322272.53, 322274.33, 322276.20 } },
			{ TEXT("forehand lob"), EShot::Lob, true, 0, { 322279.39, 322281.30, 322283.19, 322285.07 } },
			{ TEXT("backhand lob"), EShot::Lob, false, 0, { 322286.94, 322288.71, 322290.48, 322292.01 } },
			{ TEXT("forehand smash"), EShot::Smash, true, 0, { 322706.70, 322707.96, 322709.10, 322710.21, 322711.35, 322712.44, 322713.46 } },
			{ TEXT("backhand smash"), EShot::Smash, false, 0, { 322715.53, 322716.50, 322717.38, 322718.25, 322719.13, 322719.99 } },
			{ TEXT("forehand counterloop"), EShot::Smash, true, 0, { 322733.10, 322733.81, 322734.50, 322735.37, 322736.14, 322736.91 } },
			{ TEXT("backhand counterloop"), EShot::Smash, false, 0, { 322738.55, 322739.36, 322740.15, 322740.98, 322741.75, 322742.56 } },
			{ TEXT("forehand backspin serve"), EShot::CutServe, true, 0, { 322761.53, 322767.23, 322769.15, 322770.93, 322772.60, 322774.33 } },
			{ TEXT("fast long serve"), EShot::PlainServe, true, 0, { 322777.62, 322779.03, 322780.50, 322781.97, 322783.25 } },
			{ TEXT("pendulum serve"), EShot::SideServe, true, 0, { 322786.57, 322787.88, 322789.25, 322790.55, 322791.75, 322792.96 } },
			{ TEXT("reverse pendulum serve"), EShot::SideServe, true, 0, { 322795.27, 322796.68, 322797.95, 322799.20, 322800.45 } },
			{ TEXT("no-spin serve"), EShot::PlainServe, true, 0, { 322807.61, 322808.82, 322809.97, 322811.10 } },
			{ TEXT("backhand backspin serve"), EShot::CutServe, false, 0, { 322823.30, 322824.59, 322826.11, 322827.47, 322828.80, 322830.02 } },
			// Meant as sidespin, but the hand comes down at least as much as across.
			{ TEXT("backhand side serve"), EShot::PlainServe, false, 0, { 322834.05, 322835.44, 322836.60, 322837.97, 322839.29, 322840.40 } },
		};
		return All;
	}

	/** What became of the recorded serves. */
	struct FServeStats
	{
		int32 Serves = 0, Legal = 0, Timely = 0, Cuts = 0, CutServes = 0, Sides = 0, SideServes = 0;
		/** The ball has bounced on the server's own half. */
		bool bOwn = false;

		void Begin()
		{
			++Serves;
			bOwn = false;
		}

		void Strike(const FBlock& Block, const FVector& Spin, double Late)
		{
			Timely += FMath::Abs(Late) < .24;
			if (Block.Shot == EShot::CutServe) { ++CutServes; Cuts += Spin.Y < -15.; }
			if (Block.Shot == EShot::SideServe) { ++SideServes; Sides += FMath::Abs(Spin.Z) > 50.; }
		}

		/** Where it bounced, metres past the net. */
		void Bounce(double Past)
		{
			if (Past < 0.) bOwn = true;
			else if (bOwn && Past > 0.) { ++Legal; bOwn = false; }
		}

		void Check(FAutomationTestBase& Test, const TCHAR* Name) const
		{
			Test.AddInfo(FString::Printf(TEXT("%s: %d/%d in, %d on time, %d/%d cuts, %d/%d sidespin"), Name, Legal, Serves, Timely, Cuts, CutServes, Sides, SideServes));
			Test.TestEqual(TEXT("All serves bounce on both halves"), Legal, Serves);
			Test.TestTrue(TEXT("Hit near the actual stroke"), Timely >= .95 * Serves);
			Test.TestTrue(TEXT("Cuts generate backspin"), Cuts >= .9 * CutServes);
			Test.TestTrue(TEXT("Side serves generate sidespin"), Sides >= .9 * SideServes);
		}
	};

	/** Reads one of the two connections. Without a recording it says so, and the test has nothing to do. */
	inline bool Load(FAutomationTestBase& Test, TArray<FPaddleSample>& Result, bool bSecond)
	{
		const auto Missing = [&Test] { Test.AddWarning(TEXT("NOT RUN: set RALLY_RECORDING to a recording")); return false; };
		const FString Path = FPlatformMisc::GetEnvironmentVariable(TEXT("RALLY_RECORDING"));
		TArray<FString> Lines;
		if (Path.IsEmpty() || !FFileHelper::LoadFileToStringArray(Lines, *Path)) return Missing();
		Result.Reserve(Lines.Num());
		for (int32 L = 1; L < Lines.Num(); ++L)
		{
			TArray<FString> Cells;
			if (Lines[L].ParseIntoArray(Cells, TEXT(",")) != 14) continue;
			double V[14];
			for (int32 I = 0; I < 14; ++I) V[I] = FCString::Atod(*Cells[I]);
			if ((V[0] >= SecondConnection) != bSecond) continue;
			Result.Add(FPaddleSample::FromCoreMotion(V[0], FQuat(V[1], V[2], V[3], V[4]),
				FVector(V[11], V[12], V[13]), FVector(V[8], V[9], V[10])));
		}
		return !Result.IsEmpty() || Missing();
	}
}
#endif
