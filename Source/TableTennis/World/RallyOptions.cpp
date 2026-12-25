#include "World/RallyOptions.h"

#include "Engine/Engine.h"
#include "GameFramework/GameUserSettings.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"

namespace
{
	const TCHAR* Section = TEXT("Rally");

	void SetConsole(const TCHAR* Name, float Value)
	{
		if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name)) Variable->Set(Value, ECVF_SetByGameSetting);
	}

	/** Nothing in the editor, which keeps its own window and quality, or at a size forced from the command line. */
	UGameUserSettings* DisplaySettings()
	{
		if (GIsEditor || !GEngine || FParse::Param(FCommandLine::Get(), TEXT("ForceRes"))) return nullptr;
		return GEngine->GetGameUserSettings();
	}
}

const TArray<float>& FRallyOptions::Paces() { static const TArray<float> List{ 0.52f, 0.62f, 0.74f }; return List; }
const TArray<int32>& FRallyOptions::Lengths() { static const TArray<int32> List{ 5, 7, 11 }; return List; }

void FRallyOptions::Load()
{
	const auto Read = [](const TCHAR* Key, int32& Value, int32 Low, int32 High)
	{
		GConfig->GetInt(Section, Key, Value, GGameUserSettingsIni);
		Value = FMath::Clamp(Value, Low, High);
	};
	Read(TEXT("Music"), Music, 0, 10);
	Read(TEXT("Sound"), Sound, 0, 10);
	Read(TEXT("Pace"), Pace, 0, Paces().Num() - 1);
	Read(TEXT("Rival"), Rival, 0, 2);
	Read(TEXT("RivalStyle"), RivalStyle, 0, 3);
	Read(TEXT("ReturnCue"), ReturnCue, 0, 2);
	Read(TEXT("Length"), Length, 0, Lengths().Num() - 1);
	Read(TEXT("Picture"), Picture, 0, 2);
	GConfig->GetBool(Section, TEXT("FullScreen"), bFullScreen, GGameUserSettingsIni);
}

void FRallyOptions::Save() const
{
	GConfig->SetInt(Section, TEXT("Music"), Music, GGameUserSettingsIni);
	GConfig->SetInt(Section, TEXT("Sound"), Sound, GGameUserSettingsIni);
	GConfig->SetInt(Section, TEXT("Pace"), Pace, GGameUserSettingsIni);
	GConfig->SetInt(Section, TEXT("Rival"), Rival, GGameUserSettingsIni);
	GConfig->SetInt(Section, TEXT("RivalStyle"), RivalStyle, GGameUserSettingsIni);
	GConfig->SetInt(Section, TEXT("ReturnCue"), ReturnCue, GGameUserSettingsIni);
	GConfig->SetInt(Section, TEXT("Length"), Length, GGameUserSettingsIni);
	GConfig->SetInt(Section, TEXT("Picture"), Picture, GGameUserSettingsIni);
	GConfig->SetBool(Section, TEXT("FullScreen"), bFullScreen, GGameUserSettingsIni);
	GConfig->Flush(false, GGameUserSettingsIni);
}

void FRallyOptions::Apply() const
{
	SetConsole(TEXT("Rally.Music"), 0.1f * Music);
	SetConsole(TEXT("Rally.Sound"), 0.1f * Sound);
	SetConsole(TEXT("Rally.BallSpeed"), Paces()[Pace]);
	SetConsole(TEXT("Rally.Rival"), float(Rival));
	SetConsole(TEXT("Rally.RivalStyle"), float(RivalStyle));
	SetConsole(TEXT("Rally.ReturnCue"), float(ReturnCue));
	SetConsole(TEXT("Rally.Points"), float(Lengths()[Length]));
}

float FRallyOptions::SceneScale(FIntPoint Display, bool bSplit) const
{
	// Two cameras share the pixels but each has its own visibility, shadow
	// and lighting passes. Budget their combined cost, including on Retina
	// and external displays. No supersampling on smaller windows.
	constexpr double Solo[]  = { .68, .79, .88 };
	constexpr double Split[] = { .58, .66, .73 };
	const double At1080p = bSplit ? Split[Picture] : Solo[Picture];
	const double Pixels = double(FMath::Max(Display.X, 1)) * FMath::Max(Display.Y, 1);
	return float(FMath::Clamp(100. * At1080p * FMath::Sqrt(1920. * 1080. / Pixels), 35., 100.));
}

void FRallyOptions::ApplyPicture(bool bSplit, bool bUpdateDisplay) const
{
	UGameUserSettings* Settings = DisplaySettings();
	if (!Settings) return;
	if (bUpdateDisplay)
	{
		Settings->SetOverallScalabilityLevel(Picture == 0 ? 1 : 2);
		Settings->SetShadowQuality(Picture < 2 ? 1 : 2);
		Settings->SetGlobalIlluminationQuality(Picture == 0 ? 0 : 1);
		Settings->SetReflectionQuality(Picture == 0 ? 0 : 1);
		Settings->SetFullscreenMode(bFullScreen ? EWindowMode::WindowedFullscreen : EWindowMode::Windowed);
		Settings->SetScreenResolution(bFullScreen ? Settings->GetDesktopResolution() : FIntPoint(1440, 900));
	}
	Settings->SetResolutionScaleValueEx(SceneScale(Settings->GetScreenResolution(), bSplit));
	if (bUpdateDisplay) Settings->ApplySettings(false);
	else Settings->ApplyNonResolutionSettings();
}

void FRallyOptions::ApplyFrameLimit(bool bPlaying) const
{
	const UGameUserSettings* Settings = DisplaySettings();
	if (!Settings) return;

	// Keep real render headroom for a second view, a meeting at the net
	// and a burst of input. The performance preset can use a fast display.
	// Do not persist a menu limit or override a lower user-supplied ceiling.
	const float Budget = bPlaying ? (Picture == 0 ? 120.f : 60.f) : 30.f;
	const float Limit = Settings->GetFrameRateLimit();
	SetConsole(TEXT("t.MaxFPS"), Limit > 0.f ? FMath::Min(Limit, Budget) : Budget);
}
