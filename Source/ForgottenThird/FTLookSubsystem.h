#pragma once

// The per-world photoreal look at run time. The maps are built with the shared default look (FTScene::SpawnLook), so
// once a game world's look actors exist this writes the world's own look into them in place (FTScene::ApplyLook) and
// hands the after-tonemap grade its constants (the FTLook plugin), and fills the look's material parameters (a world's
// wetness, water and glow; FTScene::ApplyLookParameters). Once per run it also sets the render settings looks.json lists
// (console variables, under the ini and the command line). The world comes from Data/Look/looks.json, picked by
// the map's name (Solhaven, Lattice or Unwritten in it) or by -Look=<world>. -LookOff, or r.FT.Look 0 at start, applies
// nothing, so the scene renders exactly as the shared look does. ft.Look <world|off> switches it while playing.
//
// A fight's hot accent is set here too (SetFightAccent): the grade keeps that hue's chroma while the world around it
// is desaturated. See docs/PHOTOREAL_LOOK.md.

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Tickable.h"

#include "ftcore/LookGrade.h"
#include "ftcore/SceneLook.h"

#include "FTLookSubsystem.generated.h"

class FFTLookGradeExtension;
class UDirectionalLightComponent;
class USkyLightComponent;
namespace ftcore
{
struct LookTable;
}

namespace FTLook
{
// Data/Look/looks.json, read once (empty when it is missing or refused; the problems are logged).
FORGOTTENTHIRD_API const ftcore::LookTable& Table();
// Sets looks.json's render tier for this use ("play" or "cutscene": the table's pick for it), or the tier named by
// -LookTier= when given, at the game-setting priority (a -dpcvars= value keeps its own). False when there's no such tier.
// The look subsystem calls it for "play" only on a map renderTiers.maps names (or with -LookTier=); every other map gets
// the values from before the run's first tier back. Nothing calls it for "cutscene" yet.
FORGOTTENTHIRD_API bool ApplyRenderTierFor(const TCHAR* Use);
// Sets the render tier of this name; false when looks.json has no such tier.
FORGOTTENTHIRD_API bool ApplyRenderTier(const FString& Tier);
} // namespace FTLook

UCLASS()
class FORGOTTENTHIRD_API UFTLookSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickable() const override { return bWaiting; }

	// Switches to World's look ("solhaven", "lattice", "unwritten"), or back to the shared look with "off". False, with
	// nothing changed, when Data/Look/looks.json has no such world.
	bool SetWorldLook(const FString& World);
	// The world whose look is on, or empty when it's the shared look.
	const FString& GetWorldLook() const { return WorldId; }
	// The look wanted on the scene, and whether it (and its material parameters) has been written or given up on.
	const ftcore::SceneLook& GetLook() const { return Wanted; }
	bool IsSettled() const { return !bWaiting; }
	// -DayLook (FTDayLook): the world's row blended toward the day by Amount (0..1, the clock's day amount), written
	// through the same diff as a switch. Nothing without the flag or with the shared look on; nothing when the blend
	// equals what's wanted already.
	void SetDayLook(float Amount);
	// Whether the day look holds the day's wind and cover this session (latched; see bDayHeld).
	bool IsDayHeld() const { return bDayHeld; }
	// The tag of the night fill's moon (ApplyNightFill): a plain actor carrying a directional light.
	static constexpr const TCHAR* MoonTag = TEXT("FTLookMoon");

	// The fight's accent: the grade keeps the chroma of hues within WidthDegrees of HueDegrees (OKLab hue) at Chroma
	// times their own. ClearFightAccent turns it off.
	void SetFightAccent(float HueDegrees, float WidthDegrees, float Chroma);
	void ClearFightAccent();

private:
	void PushGrade();
	// A grey map's night pieces (UFTGreyNightSubsystem) for the look just written, when a switch left them pending.
	void ApplyGreyNight();
	// The flat dome (FTScene::SetSkyDome) for the look just written, once the world has begun play: put in when the look's
	// skyFlat is above 0, taken away when it is 0.
	void ApplySkyDome();
	// A day world-eye still (FTDayShade::StillAmount): the day's shadow floor over the look just written.
	void ApplyStillDayShade();
	// The look's night fill, once the world has begun play, only where no world clock runs (ftcore::nightFillApplies):
	// its moon (a directional light of its own, tagged MoonTag, out of the sky, casting shadows) and its sky floor (the sky
	// light's lower half). Then one line reads both back from the scene:
	//   Look: <id> night fill: moon L lux K K at pitch P yaw Y, sky floor R G B (no clock in play).
	//   Look: <id> night fill: none (the clock runs in play | -TimeOfDay | the look sets none).
	// A part the look wants but the scene could not take reads "NOT SPAWNED" or "NOT SET" (a warning).
	void ApplyNightFill();

	TSharedPtr<FFTLookGradeExtension, ESPMode::ThreadSafe> Grade;
	FString WorldId;
	// What the scene's actors carry now, so a switch rewrites only what differs.
	ftcore::SceneLook Applied;
	ftcore::SceneLook Wanted;
	// The world's own row (Wanted without the day's blend) and the last day amount the clock gave.
	ftcore::SceneLook Row;
	float DayAmount = 0.f;
	// The day look's held wind and cover (ftcore::dayLookScene's heldDay): latched from the first day amount the clock
	// gives after a world look is set (or from the known one when it is set), so a night start keeps the row's own.
	bool bDayKnown = false;
	bool bDayLatched = false;
	bool bDayHeld = false;
	ftcore::FightAccent Accent;
	// Waiting for the level's look actors (the arena spawns them after the world begins).
	bool bWaiting = false;
	float Waited = 0.f;
	// The look's material parameters still to write (the world's collection instance may not be there yet).
	bool bParametersPending = false;
	int32 ParametersWritten = 0;
	// A look switch whose grey night pieces are still to lay, and whether the world has begun play.
	bool bGreyNightPending = false;
	bool bBegun = false;
	// The night fill's moon once a look wanted one (kept at 0 and hidden after a later look drops it), and the sky light
	// whose lower half the fill took, with what that carried before, given back when a later look sets no floor.
	TWeakObjectPtr<UDirectionalLightComponent> Moon;
	TWeakObjectPtr<USkyLightComponent> FloorSky;
	FLinearColor FloorWas = FLinearColor::Black;
	bool bFloorWasSolid = true;
};
