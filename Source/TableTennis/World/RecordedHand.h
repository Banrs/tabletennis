#pragma once

#if !UE_BUILD_SHIPPING

#include "Match/Match.h"
#include "Misc/FileHelper.h"
#include "World/PaddleInput.h"

namespace Rally
{
	/**
	 * For checking what a person would see. Plays swings recorded on a real phone, each timed to meet the coming ball,
	 * through the same reader as a live phone. Runs on game time, so it gives the same result at any frame rate.
	 * Each row of the file is: clip, forehand, ball height, seconds from the peak, attitude, acceleration, rotation rate.
	 */
	class FRecordedHand
	{
	public:
		bool Load(const FString& Path, int32 Seed)
		{
			TArray<FString> Rows;
			if (!FFileHelper::LoadFileToStringArray(Rows, *Path)) return false;
			int32 Last = -1;
			for (const FString& Row : Rows)
			{
				TArray<FString> C;
				if (Row.ParseIntoArray(C, TEXT(",")) != 14) continue;
				double V[14];
				for (int32 I = 0; I < 14; ++I) V[I] = FCString::Atod(*C[I]);
				if (int32(V[0]) != Last) Clips.Add({ V[1] > 0., V[2] });
				Last = int32(V[0]);
				FPaddleMotionSample& S = Clips.Last().Samples.AddDefaulted_GetRef();
				S.Time = V[3];
				S.Attitude = FVector4f(V[4], V[5], V[6], V[7]);
				S.UserAcceleration = FVector3f(V[8], V[9], V[10]);
				S.RotationRate = FVector3f(V[11], V[12], V[13]);
			}
			Random.Initialize(Seed);
			Phone.Attach(1);
			return Clips.Num() > 0;
		}

		bool IsLoaded() const { return Clips.Num() > 0; }

		FPlayerInput Read(const FMatch& Match, int32 Player, double Delta, double DisplayDelay)
		{
			Now += Delta;
			const FPlayerBody& Me = Match.Bodies[Player];
			const bool bReturn = Match.Phase == EPhase::Rally && Match.Hitter != Player && Me.Plan.bValid;
			if (!bReturn) Planned = -1;
			else if (Planned != Match.RallyLength)
			{
				Planned = Match.RallyLength;
				Choose(Me.Plan, (Me.Plan.Position.Y - Me.Position.Y) * FMatch::Direction(Player) > .15);
				Peak = Now + FMath::Max(Match.Real(Me.Plan.Time), .30);
				Next = 0;
			}
			Phone.BeginFrame();
			for (; Clock + .01 <= Now; Clock += .01) Advance(Clock + .01);
			if (!Phone.IsReady() && Now > .3)
			{
				FPaddleButtonEvent Centre;
				Centre.Session = 1;
				Centre.ArrivalTime = Now;
				Centre.Button = EPaddleButton::Recentre;
				FPhoneButtons Edges;
				Phone.Button(Centre, Edges);
			}
			FPlayerInput Input = Phone.Read(Now, DisplayDelay);
			if (Input.Swing.Id) Input.Swing.Id += 100000;
			return Input;
		}

	private:
		struct FClip
		{
			bool bForehand;
			double Height;
			TArray<FPaddleMotionSample> Samples;
		};

		void Choose(const FIntercept& Ball, bool bForehand)
		{
			TArray<int32, TInlineAllocator<64>> Fit;
			for (double Margin = .10; Fit.IsEmpty() && Margin < 3.; Margin *= 2.)
			{
				for (int32 I = 0; I < Clips.Num(); ++I)
					if (FMath::Abs(Clips[I].Height - Ball.Position.Z) < Margin && (Clips[I].bForehand == bForehand || Margin > .3)) Fit.Add(I);
			}
			Clip = Fit.IsEmpty() ? 0 : Fit[Random.RandHelper(Fit.Num())];
		}

		void Advance(double To)
		{
			const TArray<FPaddleMotionSample>* Samples = Clip >= 0 ? &Clips[Clip].Samples : nullptr;
			if (Samples && Next < Samples->Num() && Peak + (*Samples)[0].Time <= To)
			{
				for (; Next < Samples->Num() && Peak + (*Samples)[Next].Time <= To; ++Next)
				{
					FPaddleMotionSample Sample = (*Samples)[Next];
					Sample.Time += Peak;
					Send(Sample);
				}
				return;
			}
			// Between two swings, turn slowly toward how the next one begins.
			static const FQuat Neutral(FMatrix(FVector(0., -1., 0.), FVector(0., 0., 1.), FVector(-1., 0., 0.), FVector::ZeroVector));
			const FVector4f Q = Samples && Next == 0 && Phone.IsReady() ? (*Samples)[0].Attitude : FVector4f(Neutral.X, Neutral.Y, Neutral.Z, Neutral.W);
			const FQuat Want = FQuat(Q.X, Q.Y, Q.Z, Q.W).GetNormalized();
			const FQuat Was = Held;
			Held = Phone.IsReady() ? FQuat::Slerp(Held, Want, .09).GetNormalized() : Neutral;
			FQuat Turn = Held * Was.Inverse();
			Turn.EnforceShortestArcWith(FQuat::Identity);
			FPaddleMotionSample Sample;
			Sample.Time = To;
			Sample.Attitude = FVector4f(Held.X, Held.Y, Held.Z, Held.W);
			Sample.UserAcceleration = FVector3f::ZeroVector;
			Sample.RotationRate = FVector3f(Held.UnrotateVector(Turn.ToRotationVector() / .01));
			Send(Sample);
		}

		void Send(const FPaddleMotionSample& Sample)
		{
			const FVector4f& Q = Sample.Attitude;
			Held = FQuat(Q.X, Q.Y, Q.Z, Q.W).GetNormalized();
			FPaddleMotionEvent Event;
			Event.Session = 1;
			Event.ArrivalTime = Sample.Time + .012;
			Event.Sample = Sample;
			Phone.Sample(Event, false);
		}

		TArray<FClip> Clips;
		FPhoneInput Phone;
		FRandomStream Random;
		FQuat Held = FQuat::Identity;
		double Now = 0., Clock = 0., Peak = 0.;
		int32 Clip = -1, Next = 0, Planned = -1;
	};
}

#endif
