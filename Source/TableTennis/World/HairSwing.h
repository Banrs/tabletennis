#pragma once

#include "CoreMinimal.h"

namespace Rally
{
	/**
	 * Long hair that hangs from the head and trails the body. The skin carries it rigidly. This adds how far it has fallen
	 * behind, for the material to bend it by. Two points on light springs, the middle and the tip, are enough for a curve.
	 */
	struct FHairSwing
	{
		/** How far each point is from where the skin puts it, in centimetres and in the same axes as the input. */
		FVector Middle = FVector::ZeroVector, Tip = FVector::ZeroVector;

		void Reset() { *this = FHairSwing(); }

		/**
		 * Where the skin holds the two points now, which way the chest faces, and how far from there each would hang by its own weight.
		 * On someone who bends over, that is down onto the back.
		 */
		void Update(const FVector& MiddleRest, const FVector& TipRest, const FVector& Forward, double Delta,
			const FVector& MiddleFall = FVector::ZeroVector, const FVector& TipFall = FVector::ZeroVector)
		{
			// A cut or a new stance is not a movement.
			if (!bLive || Delta <= 0. || Delta > .1 || FVector::DistSquared(TipRest, LastTip) > FMath::Square(60.))
			{
				if (Delta <= 0. && bLive) return;
				Reset();
				LastMiddle = MiddleRest;
				LastTip = TipRest;
				bLive = true;
				MiddlePlace = Lie(MiddleFall, Forward, MiddleRoom);
				TipPlace = Lie(TipFall, Forward, TipRoom);
				Middle = Bound(MiddlePlace, Forward, 8., MiddleRoom);
				Tip = Bound(TipPlace, Forward, 16., TipRoom);
				return;
			}
			const FVector MiddleSpeed = (MiddleRest - LastMiddle) / Delta, TipSpeed = (TipRest - LastTip) / Delta;
			const FVector MiddleLie = Lie(MiddleFall, Forward, MiddleRoom), TipLie = Lie(TipFall, Forward, TipRoom);
			const int32 Steps = FMath::CeilToInt32(Delta * 240.);
			const double Step = Delta / Steps;
			for (int32 I = 0; I < Steps; ++I)
			{
				Pull(MiddleSpeed, MiddleLie, 12.5, MiddlePlace, MiddleMove, Step);
				Pull(TipSpeed, TipLie, 8.4, TipPlace, TipMove, Step);
			}
			LastMiddle = MiddleRest;
			LastTip = TipRest;
			Middle = Bound(MiddlePlace, Forward, 8., MiddleRoom);
			Tip = Bound(TipPlace, Forward, 16., TipRoom);
			// Only the swing lifts the tail. Measure from the same rest pose used on a cut.
			Middle.Z += (Middle - Bound(MiddleLie, Forward, 8., MiddleRoom)).SizeSquared2D() / (2. * 24.);
			Tip.Z += (Tip - Bound(TipLie, Forward, 16., TipRoom)).SizeSquared2D() / (2. * 48.);
		}

	private:
		/** How far each point can come forward before it lies on the back, in centimetres. */
		static constexpr double MiddleRoom = 4., TipRoom = 8.;
		bool bLive = false;
		FVector LastMiddle = FVector::ZeroVector, LastTip = FVector::ZeroVector;
		/** Kept relative to the skin, so the match can be anywhere. */
		FVector MiddlePlace = FVector::ZeroVector, MiddleMove = FVector::ZeroVector;
		FVector TipPlace = FVector::ZeroVector, TipMove = FVector::ZeroVector;

		/** Place is relative to the resting point, Move is the speed through the air. */
		static void Pull(const FVector& RestSpeed, const FVector& Rest, double Rate, FVector& Place, FVector& Move, double Step)
		{
			// Mostly held by the hair above, and slowed a little by the air.
			constexpr double Damping = .34, Air = .16;
			const FVector Relative = Move - RestSpeed;
			const FVector Force = -Rate * Rate * (Place - Rest) - 2. * Damping * Rate * ((1. - Air) * Relative + Air * Move);
			Move += Force * Step;
			Place += (Move - RestSpeed) * Step;
		}

		/** Falling, as far as the back lets it. It rests along the back, and slips a little to the lower side. */
		static FVector Lie(const FVector& Fall, const FVector& Forward, double Room)
		{
			const double Ahead = Fall | Forward;
			const FVector Side = FVector::CrossProduct(FVector::UpVector, Forward).GetSafeNormal();
			return FMath::Clamp(Ahead, -Room, 2. * Room) * Forward + Room * FMath::Tanh((Fall | Side) / (2. * Room)) * Side;
		}

		/** It never leaves by more than the limit, and the back is in the way in front. */
		static FVector Bound(const FVector& Place, const FVector& Forward, double Limit, double Room)
		{
			FVector Result = Place;
			const double Ahead = Result | Forward;
			if (Ahead > 0.) Result += (Room * FMath::Tanh(Ahead / Room) - Ahead) * Forward;
			const double Size = Result.Size();
			return Size > UE_SMALL_NUMBER ? Result * (Limit * FMath::Tanh(Size / Limit) / Size) : Result;
		}
	};
}
