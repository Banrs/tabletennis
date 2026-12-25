#pragma once

#include "CoreMinimal.h"

// Metres, seconds and radians. The origin is the centre of the table's playing
// surface. +X points from the first player to the opponent, +Y right, +Z up.
// Only the presentation layer converts to Unreal's centimetres.
namespace Rally::Court
{
	inline constexpr double HalfLength = 1.37;
	inline constexpr double HalfWidth = 0.7625;
	inline constexpr double TableThickness = 0.03;
	inline constexpr double FloorZ = -0.76;
	inline constexpr double NetHeight = 0.1525;
	inline constexpr double NetHalfWidth = HalfWidth + 0.1525;
	inline constexpr double NetHalfThickness = 0.002;
	/** The rendered sphere and contact tests share the same 60 mm diameter. */
	inline constexpr double BallRadius = 0.030;
	inline constexpr double BladeRadius = 0.094;
	inline constexpr double BladeHalfThickness = 0.0075;
	inline constexpr double GripToBlade = 0.149;
	inline constexpr double ContactOffset = BallRadius + BladeHalfThickness;
	/** A real 40 mm ball. Drag, lift and spin were measured on one, so flight and bounce still use it. */
	inline constexpr double FlightRadius = 0.02;
	inline constexpr double BallMass = 0.0027;
	inline constexpr double Gravity = 9.81;
	inline constexpr double AirDensity = 1.204;
}
