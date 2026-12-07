#pragma once

// A grey map's made light under a look that carries a grey_night block (Data/Look/looks.json; ftcore::GreyNight). The
// grey build (FTBuildMassingWorld -Grey) draws each box as an engine cube instance wearing its class's tint,
// MI_Grey_<Class>, saved in the map; that tint and the instance's pose and size are all this reads. When the look
// subsystem has written a look, it calls Apply with the look's id, and this lays, once:
//   windows, lamps and edges: thin lit boxes and dots (/Game/Look/M_Look_Sign, SignColor x SignStrength = rgb x nits) on
//     the boxes of the block's classes, as instanced meshes on one transient holder actor (tagged FTGreyNight), casting no
//     shadow and with no collision; the lamps and edges are emissive light sources in the bounce lighting, the windows
//     (far more of them) are in ray tracing only, so reflections still show them;
//   the lamps' light, when the lamps sub-block sets it (spotCandela, poolNits; ftcore::greyLampLight): an unshadowed
//     spot light under each kept dot pointing down (candela units, the lamps' rgb, drawn to spotDrawM and faded over
//     spotFadeM), and a flat disc on the ground under it (/Engine/BasicShapes/Cylinder, 2 cm thick, 1 cm up) wearing
//     /Game/Look/M_Look_Pool, which fades in as the spot fades out (PoolDrawM and PoolFadeM, times the engine's
//     r.LightMaxDrawDistanceScale as the spot's own fade is) or, with no spot over it, glows at full. The leak rule
//     narrows or drops a spot near a room (a box wearing MI_Grey_EnterableRoom, ftcore::greyIsRoom; climbed pieces are left out); a dead lamp's spot is laid at 0
//     and hidden, its disc not laid, its dot laid dark (GreyNightLampsDead, 0 nits). All on the same holder actor, so Clear takes them with the rest;
//
//   water: the boxes wearing MI_Grey_Water take a dynamic instance of it with the block's Color and Roughness; with
//     "sea": 1, so do the sea plane and its far skirt (MI_Massing_Sea).
// Clear (called before every look switch) takes all of it away and gives the fogs and the water what they had. A map
// with no MI_Grey_* box, or a look with no block, gets nothing. Nothing per tick; the pieces are built once per apply.
//
// Log lines (LogForgottenThird, Display), one per part that is on, then one summary:
//   GreyNight: <look> windows on <classes>: <n> boxes, <cells> cells, <lit> lit (cell W x H m, pitch W x H m, share S), rgb R G B, N nits
//   GreyNight: <look> lamps on <classes>: <n> boxes, <dots> dots (pitch P m, dot D m, H m up, inset I m, two rows from T m), rgb R G B, N nits
//   with the lamps' light set, three more, counted from the spot lights and discs laid (not from the table):
//   GreyNight: <look> spots: N on, M narrowed, K off (of L kept lamps, D laid at 0 for dead ones), C cd, cones I / O deg, reach R m, draw distance W m fade F m (r.LightMaxDrawDistanceScale S), fog scatter V
//   GreyNight: <look> lamps: n alive, m dead, draw distance d m; discs: f fading in, u at full, P nits
//   GreyNight: <look> narrowed sample: the lamp at (x, y, z) m, outer O deg inner I deg, pool P m, beside the room box centred (x, y, z) m, C m clear   (or "narrowed sample: none (<n> room boxes)")
//   GreyNight: <look> edges on <classes>: <n> boxes, <strips> strips (W m wide, T m high), rgb R G B, N nits
//   GreyNight: <look> sky night: volumetric fog emissive R G B, density D (or "the look's"), on <n> fogs
//   GreyNight: <look> sky overcast: volumetric fog albedo R G B on <n> fogs
//   GreyNight: <look> water: <n> boxes on <c> components, rgb R G B, roughness X
//   GreyNight: <look> sea: <n> planes wearing MI_Massing_Sea, rgb R G B, roughness X   (with "sea": 1 only)
//   GreyNight: <look> laid: grey boxes ground <n>, building <n>, landmark <n>, enterable <n>, route <n>, skiff <n>, water <n>; <pieces> pieces
// or, when nothing is laid: "GreyNight: <look> has no grey_night block; nothing laid." / "GreyNight: <look>: no grey
// boxes in this map; nothing laid."

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"

#include "FTGreyNightSubsystem.generated.h"

class AActor;
class UExponentialHeightFogComponent;
class UMaterialInterface;
class UStaticMeshComponent;

UCLASS()
class FORGOTTENTHIRD_API UFTGreyNightSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Deinitialize() override;

	static constexpr const TCHAR* HolderTag = TEXT("FTGreyNight");

	// Lays the block of the look LookId (a looks.json world id), after clearing what was laid before. Returns the pieces
	// laid (windows, lamps and edges), or 0.
	int32 Apply(const FString& LookId);
	// Takes the pieces away and gives the fogs and the water what they had.
	void Clear();

	// What the last Apply laid (for tests and logs).
	int32 GetPieces() const { return Pieces; }

private:
	struct FFogWas
	{
		TWeakObjectPtr<UExponentialHeightFogComponent> Fog;
		FLinearColor Emissive;
		float Density = 0.f;
		FColor Albedo;
	};
	struct FWaterWas
	{
		TWeakObjectPtr<UStaticMeshComponent> Component;
		int32 Slot = 0;
		TWeakObjectPtr<UMaterialInterface> Material;
	};

	TWeakObjectPtr<AActor> Holder;
	TArray<FFogWas> Fogs;
	TArray<FWaterWas> Waters;
	int32 Pieces = 0;
};
