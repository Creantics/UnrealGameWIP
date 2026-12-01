#pragma once

// The time of day in a world: ticks ftcore::WorldClock and lights the map from it.
//
// It runs in game and PIE worlds whose look is Solhaven's (Data/Look/looks.json), or in any game world given
// -TimeOfDay. -TimeOfDay=<hours> sets the clock and pauses it (stills); -DayLength=<real minutes> sets the day length;
// -NoDayClock turns it off. A world-eye still (-WorldEyeShot) without -TimeOfDay leaves the map alone, so the world
// eye's own -WorldEyeNight look stands.
//
// From the clock: the map's directional lights follow the sun (and, once it is down, a cool moon opposite it), the sky
// lights fall to the night fill and take its cool tint, the height fog keeps a share of its own colour and takes the
// city's warm glow, the post-process volumes' white balance moves toward the night's, and from half night their auto
// exposure is held to the night's range (centre +- range); all by the one
// (and as the sun goes low, the dusk's magenta sky, warm sun, dim fill and lens flare under it: FTNight::FrameAt)
// night spec the world eye's night still reads too (FTNightLook.h: ftcore::NightLook and its -Night* switches), blended
// in by NightAmount (ftcore::nightFrame). The windows' Night (FTScene::WindowCollection) takes NightAmount. The street lamps and
// shop lights the massing build placed (FTScene::NightLampTag, NightShopTag) switch on as NightAmount passes 0.5, each
// at its own hashed point between 0.4 and 0.6 so a street doesn't light in one frame. The lights are touched only when
// the clock has moved a step (1/240 h) or a lamp crosses its point; nothing allocates per tick.
// On a map whose lights are data (AFTNightLights) there are no tagged lamps to switch: FTLampPoolSubsystem reads
// NightAmount and moves its pool of lights instead.
// A fresh clock (none fixed, set or loaded) starts at ftcore::kWorldClockStartHours, a low morning sun; the map builders
// bake that same sun (FTClock::StartSunRotation) and the world eye's day stills use it too.
//
// The plan frame's north is the engine's -Y, east +X (the massing tables' frame, ftcore::massingEnginePoint).
//
// Story and cutscene code set, pause and resume it; the save holds it (UFTStorySaveGame).
//
// The day's shadow floor (FTDayShade, ftcore::DayShade): by full day the sky light is scaled up and the unbound priority-0
// post-process volume's local exposure shadow contrast, Lumen diffuse colour boost and film toe move toward the day's,
// so shaded lanes read at about a third of the sunlit value. So a shaded lane's far end keeps its colour, the day also
// holds the auto exposure's floor (in a frame that is all shade the camera opens no further), pulls the highlights down
// (local exposure highlight contrast), caps the height fog's opacity and dims the sky's share of its colour to a
// grey-blue. Blended by ftcore::dayShadeAmount (eased out on the sun's elevation as it sets, 0 before the lamps start
// and through the night). Only in a world with a look (UFTLookSubsystem). Switches (read once):
//   -NoDayShade  off;  -DayShadeSky=<scale>  -DayShadeContrast=<0..1>  -DayShadeBoost=<1..4>  -DayShadeToe=<0..1>
//   -DayShadeHighlight=<0..1>  -DayShadeMinEV=<ev100>  -DayShadeFogCap=<0..1>  -DayShadeFogSky=<scale on the fog's sky share>
//   -DayShadeFadeHigh=<deg> -DayShadeFadeLow=<deg>  the sun's elevations the fade runs between (full above, gone below)
// and r.FT.DayShade 0/1 at run time. A day world-eye still with no running clock gets the full day's (or
// -WorldEyeSunHour's) shade from the look subsystem once the look is written (FTDayShade::StillAmount).
//
// The day's own look (FTDayLook, ftcore::DayLook; -DayLook, off by default, read once from FTLookSwitches, so in
// Shipping only from the demo boot row): by full day the world stops wearing the night's settings. Keyed to the sun's
// elevation by the shadow floor's eased amount (ftcore::dayShadeAmount, computed whether or not the floor is on), never
// to an hour on the command line; at amount 0 every lever hands back the row's own:
//   the shadow floor's bracket step (-DayLookStep=1..3, 2 by default; the -DayShade* switches still go over it) and the
//     fog's cap; the look row blended toward the day (UFTLookSubsystem::SetDayLook): fog density, split tone, sun
//     colour temperature; the wind and the cloud cover held at every hour (ftcore/DayLook.h says why);
//   the sun's contact shadows (its own length by night); its cloud shadows (on until the night is full, then the map's
//     own); the far signs keyed to the shop lights' share (UFTFarSignsSubsystem::SetDayLight).
// Nothing is written while a world wave runs (it writes the look itself); all of it is written again after.
//   -DayLookStep=<1..3>  -DayLookFog=<density>  -DayLookKelvin=<K>  -DayLookWind=<m/s>  -DayLookCover=<0..1>
//   -DayLookContact=<screen share>  -DayLookSigns=<times a sunlit white>  -DayLookShadowTint=<chroma>
//   -DayLookOff=<shade,fog,cap,tone,sun,wind,clouds,contact,signs>  drops those levers (each keeps its own value)

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Tickable.h"
#include "FTNightLook.h"

#include "ftcore/DayLook.h"
#include "ftcore/DayShade.h"
#include "ftcore/SceneLook.h"
#include "ftcore/WorldClock.h"

#include "FTWorldClockSubsystem.generated.h"

class APostProcessVolume;
class UExponentialHeightFogComponent;
class UMaterialParameterCollectionInstance;
class UWorld;
class ULightComponent;
class USkyLightComponent;
class FFTExposureProbe;

namespace FTClock
{
// The map's directional light rotation for the sun (or, once it is down, the moon opposite it) at Hours.
FORGOTTENTHIRD_API FRotator SunRotation(const ftcore::WorldClockSpec& Spec, double Hours);
// The start hour's sun with the city's spec: what the builders bake and the day stills use.
inline FRotator StartSunRotation()
{
	return SunRotation(ftcore::WorldClockSpec{}, ftcore::kWorldClockStartHours);
}
} // namespace FTClock

namespace FTDayShade
{
// The day's values: ftcore::DayShadeLook's defaults with the -DayShade* switches over them.
FORGOTTENTHIRD_API const ftcore::DayShadeLook& Look();
// False with -NoDayShade or r.FT.DayShade 0.
FORGOTTENTHIRD_API bool Enabled();
// What the world look writes (the night keeps it).
FORGOTTENTHIRD_API ftcore::DayShadeBase BaseFor(const ftcore::SceneLook& WorldLook);
// The fade's span: ftcore::DayShadeFade's defaults with -DayShadeFadeHigh= / -DayShadeFadeLow= over them.
FORGOTTENTHIRD_API const ftcore::DayShadeFade& Fade();
// The day amount at a sky frame with the sun at SunElevationDeg (0 when off).
FORGOTTENTHIRD_API float AmountAt(const FTNight::FSkyFrame& Sky, float SunElevationDeg);
// Writes the frame's shadow and highlight contrast, diffuse colour boost and film toe into World's unbound priority-0
// post-process volume (the look's), and with bExposure its auto exposure floor (left alone while the night's exposure
// range holds it). False when there is none.
FORGOTTENTHIRD_API bool WritePost(UWorld& World, const ftcore::DayShadeFrame& Frame, bool bExposure = true);
// Writes the frame's fog cap and the sky's share of the fog's colour into a height fog.
FORGOTTENTHIRD_API void WriteFog(UExponentialHeightFogComponent& Fog, const ftcore::DayShadeFrame& Frame);
// A world-eye day still with no running clock (-WorldEyeShot without -TimeOfDay, -WorldEyeNight or -WorldEyeDusk): the
// day amount at the start hour or -WorldEyeSunHour. Negative when this run is no such still or the hour is not full day.
FORGOTTENTHIRD_API float StillAmount();
} // namespace FTDayShade

namespace FTDayLook
{
// -DayLook given (read once).
FORGOTTENTHIRD_API bool Enabled();
// ftcore::DayLookSpec's defaults with the -DayLook* switches over them (read once).
FORGOTTENTHIRD_API const ftcore::DayLookSpec& Spec();
// Whether the sun's cloud shadows stand by day under Look: it has a cloud cover and the clouds lever is on.
FORGOTTENTHIRD_API bool CloudShadows(const ftcore::SceneLook& Look);
} // namespace FTDayLook

UCLASS()
class FORGOTTENTHIRD_API UFTWorldClockSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickable() const override { return bActive; }

	// For story and cutscene code. Hours 0..24 (wrapped); SetTimeOfDay keeps the day count, AdvanceTo counts the days
	// it passes.
	UFUNCTION(BlueprintCallable, Category = "FT|Time")
	void SetTimeOfDay(float Hours);
	UFUNCTION(BlueprintCallable, Category = "FT|Time")
	void AdvanceTo(float Hours);
	UFUNCTION(BlueprintCallable, Category = "FT|Time")
	void PauseClock();
	UFUNCTION(BlueprintCallable, Category = "FT|Time")
	void ResumeClock();
	UFUNCTION(BlueprintCallable, Category = "FT|Time")
	void SetDayLength(float RealMinutes);

	UFUNCTION(BlueprintPure, Category = "FT|Time")
	float GetHours() const { return static_cast<float>(Clock.hours); }
	UFUNCTION(BlueprintPure, Category = "FT|Time")
	int32 GetDay() const { return static_cast<int32>(FMath::Min<uint32>(Clock.day, MAX_int32)); }
	UFUNCTION(BlueprintPure, Category = "FT|Time")
	bool IsClockPaused() const { return Clock.paused; }
	// True when -TimeOfDay= fixed the clock for a capture: that pause is not saved, and a load keeps it.
	bool IsFixedByCommandLine() const { return bFixedByCommandLine; }
	UFUNCTION(BlueprintPure, Category = "FT|Time")
	float GetNightAmount() const { return Night; }
	// The street lamps' switch-on, 0 by day to 1 once all are on (ftcore::nightLampFraction, on the sun's elevation).
	float GetLampFraction() const { return LampFraction; }
	// The sky frame's daylight (FTNight::FrameAt: ftcore::duskDaylight on the sun's elevation times 1 - the night's
	// amount): 1 by full day, 0 by night. The sea's underwater fog reads it (UFTWaterSubsystem, its Lum ceiling).
	float GetDaylight() const { return Daylight; }
	// The time curves (Data/time_curves.csv): the share of the daytime crowd out now, and how dangerous the streets are.
	UFUNCTION(BlueprintPure, Category = "FT|Time")
	float GetCrowdDensity() const;
	UFUNCTION(BlueprintPure, Category = "FT|Time")
	float GetDanger() const;

	// The whole clock, for the save.
	const ftcore::WorldClock& GetClock() const { return Clock; }
	void SetClock(const ftcore::WorldClock& InClock);
	bool IsRunning() const { return bActive; }

private:
	void Gather(UWorld& World);
	void Apply(bool bForce);
	// MPC_Look Wetness: the world look's wetness times the night frame's wetShare.
	void WriteWetness();

	struct FLit
	{
		TWeakObjectPtr<ULightComponent> Light;
		float Intensity = 0.f;
		FLinearColor Color = FLinearColor::White;
		float ContactShadow = 0.f; // the light's own contact shadow length (the day look's goes over it by day)
	};
	struct FSky
	{
		TWeakObjectPtr<USkyLightComponent> Light;
		float Intensity = 0.f;
		FLinearColor Color = FLinearColor::White;
		bool bRealTime = false;
	};
	struct FExposure
	{
		TWeakObjectPtr<APostProcessVolume> Volume;
		bool bMin = false, bMax = false;
		float Min = 0.f, Max = 0.f;
		bool bWhite = false;
		float White = 6500.f;
	};
	struct FFog
	{
		TWeakObjectPtr<UExponentialHeightFogComponent> Fog;
		FLinearColor Color = FLinearColor::White;
		float StartDistance = 0.f; // the map's own (cm), put back when the day look's fog start reaches amount 0
		float VolumetricStart = 0.f;
	};
	struct FLamp
	{
		TWeakObjectPtr<ULightComponent> Light;
		uint32 Key = 0; // its place's hash: where in the lamps' switch-on it comes on (ftcore::nightLampOn)
		bool bOn = false;
	};

	ftcore::WorldClock Clock;
	ftcore::WorldClockSpec Spec;
	ftcore::TimeCurves Curves;
	bool bCurves = false;
	bool bFixedByCommandLine = false;
	bool bActive = false;
	double AppliedHours = -1.0;
	float Night = 0.f;
	float Daylight = 1.f;
	bool bExposureLocked = false;
	// The exposure blend last written to the volumes (-1: write on the next step), and the lamps' switch-on now.
	float AppliedExposureBlend = -1.f;
	float LampFraction = 0.f;
	float AppliedWhiteMix = 0.f;
	bool bClockGiven = false;

	TArray<FLit> Suns;
	TArray<FSky> Skies;
	TArray<FFog> Fogs;
	TArray<FExposure> Exposures;
	TArray<FLamp> Lamps;
	TWeakObjectPtr<UMaterialParameterCollectionInstance> Windows;
	TWeakObjectPtr<UMaterialParameterCollectionInstance> LookParams;
	float WetShare = 1.f;
	// Written again once the look subsystem has settled, so its own full-value write doesn't stand.
	bool bWetPending = true;
	// The dusk's sky and lens (FTNightLook.h), written as the sun goes low.
	FTNight::FDuskScene DuskScene;
	// The day's shadow floor last written to the post-process volume (-1: write on the next step).
	float AppliedDayShade = -1.f;
	// The day look's amount last given to the look subsystem and the sun (-1: on the next step); the sun's cloud shadows
	// last set by it (-1: none yet) and the map's own, put back when they go.
	float AppliedDayLook = -1.f;
	int32 AppliedCloudShadows = -1;
	int32 MapCloudShadows = -1;
	// One DayLight line (sun, sky, exposure, white balance, clouds) 12 s in, flag on or off, for before/after reads.
	bool bDayLightLogged = false;
	// The settled exposure for those lines: the game view's eye adaptation, read back on the game thread, and a second
	// line 20 s in (the stills' window) so a still's exposure is in its log, not only the limits.
	bool bDayExposureLogged = false;
	TSharedPtr<FFTExposureProbe, ESPMode::ThreadSafe> ExposureProbe;
	// The lights' share last written to the proof bay's fixtures (FTNight::WriteBayLights; -1: write on the next step).
	float AppliedBayLights = -1.f;
	// A level streamed in (the hero corner sub-level) brings fixtures the last write missed: written again on the next tick.
	FDelegateHandle LevelAddedHandle;
};
