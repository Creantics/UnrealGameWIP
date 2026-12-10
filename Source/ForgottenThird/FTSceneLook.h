#pragma once

// The scene's photographic base, spawned from one ftcore::SceneLook: a movable sun, a sky light that
// captures the atmosphere in real time, the sky atmosphere, exponential height fog (volumetric when the
// look has it), the engine's volumetric cloud layer, and an unbound post-process volume at priority 0
// that carries the camera finish (exposure range and bias, white balance, saturation, contrast, bloom,
// vignette, grain). Every map builder lights its scene through SpawnLook and keeps only its own sun angle
// and local lamps, so all the worlds share one look until each gets its own. The builders' blocks and props
// are tints of one surface master, loaded with LoadSurface; a world map's shapes wear the photographed
// surfaces Data/Field/surfaces.json gives their role instead (LoadSurfaceTable, LoadSurfaceFor). See
// docs/SCENE_LOOK.md.

#include "CoreMinimal.h"

#include "ftcore/SceneLook.h"
#include "ftcore/SeaWaves.h"
#include "ftcore/SurfaceTable.h"

class UMaterialInterface;
class UTexture;
class UTexture2D;
class UWorld;
struct FActorSpawnParameters;

namespace FTScene
{
// The world surface master's package, built by FTBuildWorldMaterials.
inline constexpr const TCHAR* SurfaceMaterial = TEXT("/Game/Rendering/M_WorldSurface");
// The photographed surfaces' master and the folder of their textures and instances, built by FTBuildSurfaces.
inline constexpr const TCHAR* SurfaceTexMaterial = TEXT("/Game/Rendering/M_WorldSurfaceTex");
inline constexpr const TCHAR* SurfaceFolder = TEXT("/Game/Rendering/Surfaces");
// The interior-mapped windows, built by FTBuildSurfaces -Windows: the room and curtain atlases, the window master (the
// photographed master's surface with WindowInterior's openings over it), a parameter collection whose Night (0 day .. 1
// night) the master reads, and one instance per building surface, MIW_<surface id>. The atlases are private art, so the
// folder stays out of the repo.
inline constexpr const TCHAR* WindowFolder = TEXT("/Game/Rendering/Windows");
inline constexpr const TCHAR* WindowMaterial = TEXT("/Game/Rendering/Windows/M_WorldSurfaceWin");
inline constexpr const TCHAR* WindowCollection = TEXT("/Game/Rendering/Windows/MPC_Windows");
inline constexpr const TCHAR* WindowRoomsTexture = TEXT("/Game/Rendering/Windows/T_Window_Rooms");
inline constexpr const TCHAR* WindowCurtainsTexture = TEXT("/Game/Rendering/Windows/T_Window_Curtains");
// A building box's custom primitive data, which the window master reads: its seed (a whole number under 2^24), its
// street faces (bit f: face f of ftcore's boxFace order fronts a street) and each face's street floor over its bottom
// in metres (ftcore::MassingWindowData).
inline constexpr int32 WindowDataSeed = 0;
inline constexpr int32 WindowDataStreet = 1;
inline constexpr int32 WindowDataBase = 2;
inline constexpr int32 WindowDataCount = 6;
// Round 5 (FTBuildSurfaces -Windows -FacadeR5, FTBuildMassingWorld -FacadeR5): the r5 master reads three more, the
// box's window type, wall tint and roof finish (ftcore::MassingFacadeData). The r4 master reads only the first six.
inline constexpr int32 WindowDataType = 6;
inline constexpr int32 WindowDataTint = 7;
inline constexpr int32 WindowDataRoof = 8;
inline constexpr int32 WindowDataCountR5 = 9;
// The street lamps' heads, built by FTBuildSurfaces -Windows beside the windows: a pale shade by day, glowing by the window
// collection's Night.
inline constexpr const TCHAR* NightLampMaterial = TEXT("/Game/Rendering/Windows/M_NightLamp");
// The tag of a street lamp's light, off by default: the world eye's night (-WorldEyeNight) switches it on at its lamp
// intensity and colour.
inline constexpr const TCHAR* NightLampTag = TEXT("FTNightLamp");
// The tag of a street lamp's head (on the actor or on the mesh component): the world eye's night puts NightLampMaterial
// on it.
inline constexpr const TCHAR* NightLampHeadTag = TEXT("FTNightLampHead");
// The tag of a shopfront's spill light, off by default: the world eye's night switches it on, weaker and whiter than a
// street lamp.
inline constexpr const TCHAR* NightShopTag = TEXT("FTNightShop");

// The big worlds' ground master, built by FTBuildGround: the ground, rock and road surfaces blended by slope and a
// road mask.
inline constexpr const TCHAR* GroundMaterial = TEXT("/Game/Rendering/M_WorldGround");

// The look's materials, built by FTBuildLookMaterials: a parameter collection that carries a world's wetness, water
// and glow to every material that reads it (ApplyLookParameters fills it), and the look lab's surfaces over it. See
// docs/PHOTOREAL_LOOK.md.
inline constexpr const TCHAR* LookCollection = TEXT("/Game/Look/MPC_Look");
inline constexpr const TCHAR* LookWaterMaterial = TEXT("/Game/Look/M_Look_Water");
// A canal's running water and its walls and bed (FTBuildLookMaterials, alone with -Canal).
inline constexpr const TCHAR* LookCanalWaterMaterial = TEXT("/Game/Look/M_Look_CanalWater");
inline constexpr const TCHAR* LookCanalBedMaterial = TEXT("/Game/Look/M_Look_CanalBed");
// The sea's bed near the shore: sand, stones and weed, on a skin over the ground there (FTBuildLookMaterials, with -Canal).
inline constexpr const TCHAR* LookSeaBedMaterial = TEXT("/Game/Look/M_Look_SeaBed");
// The view from under a water surface, a post-process (FTBuildLookMaterials, alone with -Underwater; FTWaterSubsystem.h).
inline constexpr const TCHAR* LookUnderwaterMaterial = TEXT("/Game/Look/M_Look_Underwater");
// What stirs the water and lights it from above: the rings, the lead's place and wake, the sun under water. Read by the
// water surfaces and the underwater view, written each frame by the water subsystem (FTBuildLookMaterials, with -Water).
inline constexpr const TCHAR* LookWaterCollection = TEXT("/Game/Look/MPC_Water");
// A wet print on dry ground, a deferred decal (FTBuildLookMaterials, alone with -Prints; ftcore/WetPrints.h): the sole
// drawn in the decal's middle, the drops round it, darker and glossier than the ground. The decal's colour carries the
// print (r the foot, 0 left and 1 right; g the drops; b a seed; a the stamp) and the engine's fade its age.
inline constexpr const TCHAR* LookWetPrintMaterial = TEXT("/Game/Look/M_Look_WetPrint");
// The print decal's whole side, cm: the material's PrintSpan and twice the decal's half size across.
inline constexpr double WetPrintSpan = 44.0;
inline constexpr const TCHAR* LookGlassMaterial = TEXT("/Game/Look/M_Look_Glass");
// The glass system's materials (FTBuildLookMaterials -Glass; ftcore/GlassSurface.h): the true pane (thin translucent,
// coloured transmission, the scene mirrored in its front layer), the same pane as a mirror layer weighted by the
// pane's own Fresnel share (the route for a renderer without thin translucency), glass over a picture (opaque), a lit
// sign and the fully cut-out surface a kit piece's glass slot wears where a true pane stands in its place.
inline constexpr const TCHAR* LookGlassPaneMaterial = TEXT("/Game/Look/M_Look_GlassPane");
inline constexpr const TCHAR* LookGlassMirrorMaterial = TEXT("/Game/Look/M_Look_GlassMirror");
inline constexpr const TCHAR* LookGlassOverMaterial = TEXT("/Game/Look/M_Look_GlassOver");
inline constexpr const TCHAR* LookSignMaterial = TEXT("/Game/Look/M_Look_Sign");
inline constexpr const TCHAR* LookGlassHoleMaterial = TEXT("/Game/Look/M_Look_GlassHole");
// A grey-night lamp's pool on the ground (FTBuildLookMaterials, alone with -Pool; ftcore/GreyNight.h): unlit and
// additive, SignColor x SignStrength of light, faded in by each pixel's distance from the eye over the last PoolFadeM
// metres before PoolDrawM, as the spot over it fades out; PoolDrawM 0 keeps it at full at every distance.
inline constexpr const TCHAR* LookPoolMaterial = TEXT("/Game/Look/M_Look_Pool");
// The surfaces of a real shop bay behind a true pane: a painted surface with the bay's own light (the window
// collection's Daylight, Night and ProofShopNight), so the bay's level is the one glass over a picture draws.
inline constexpr const TCHAR* LookGlassBayMaterial = TEXT("/Game/Look/M_Look_GlassBay");
// The shelf-front picture the goods behind shop glass are cut from (ftcore::kGlassGoodsBands fronts stacked; imported
// by FTBuildLookMaterials -Glass -Goods=<png>). Local only.
inline constexpr const TCHAR* LookGoodsTexture = TEXT("/Game/Look/T_Look_Goods");
inline constexpr const TCHAR* LookChromeMaterial = TEXT("/Game/Look/M_Look_Chrome");
inline constexpr const TCHAR* LookWetStoneMaterial = TEXT("/Game/Look/M_Look_WetStone");
inline constexpr const TCHAR* LookGlowMaterial = TEXT("/Game/Look/M_Look_Glow");
// The tag of a map's practical lights (lamps, signs, fires): the look sets their colour, intensity and how much they
// light the fog.
inline constexpr const TCHAR* PracticalTag = TEXT("FTPractical");
// A practical light that is also a sodium street lamp: it takes the look's sodium colour in place of the practicals'.
inline constexpr const TCHAR* SodiumTag = TEXT("FTSodium");

// The collection's parameters and the SceneLook fields they carry. A vector's alpha is 1.
struct FLookScalarParameter
{
	const TCHAR* Name;
	float ftcore::SceneLook::*Field;
};
inline constexpr FLookScalarParameter LookScalarParameters[] = {
	{TEXT("Wetness"), &ftcore::SceneLook::wetness},
	{TEXT("WaterRoughness"), &ftcore::SceneLook::waterRoughness},
	{TEXT("WaterPhaseG"), &ftcore::SceneLook::waterPhaseG},
	{TEXT("WaterWaveCm"), &ftcore::SceneLook::waterWaveCm},
	{TEXT("WaterWaveSpeed"), &ftcore::SceneLook::waterWaveSpeed},
	{TEXT("WaterWaveStrength"), &ftcore::SceneLook::waterWaveStrength},
	{TEXT("GlowStrength"), &ftcore::SceneLook::glowStrength},
};
struct FLookVectorParameter
{
	const TCHAR* Name;
	float ftcore::SceneLook::*R;
	float ftcore::SceneLook::*G;
	float ftcore::SceneLook::*B;
};
inline constexpr FLookVectorParameter LookVectorParameters[] = {
	// Per metre; the water material takes the engine's per centimetre from them.
	{TEXT("WaterAbsorb"), &ftcore::SceneLook::waterAbsorbR, &ftcore::SceneLook::waterAbsorbG, &ftcore::SceneLook::waterAbsorbB},
	{TEXT("WaterScatter"), &ftcore::SceneLook::waterScatterR, &ftcore::SceneLook::waterScatterG, &ftcore::SceneLook::waterScatterB},
	{TEXT("GlowColor"), &ftcore::SceneLook::glowR, &ftcore::SceneLook::glowG, &ftcore::SceneLook::glowB},
};

// The environment's materials, built by FTBuildEnvMaterials: a second parameter collection for the sky, the clouds and
// the sea, filled beside the look's by ApplyLookParameters, and the materials over it, whose shading code is in
// Plugins/FTLook/Shaders/Private/Env. MPC_Look and its materials stay as they are; a material that needs both reads
// both (the sea does: its water's colour and ripples are the look's), the most a material may. See
// docs/PHOTOREAL_LOOK.md.
inline constexpr const TCHAR* EnvCollection = TEXT("/Game/Look/MPC_Env");
inline constexpr const TCHAR* EnvSkyMaterial = TEXT("/Game/Look/Env/M_Env_Sky");
// The cloud layer's material when a world has cloud cover (ApplyLook puts it on), and the engine's own, which it gives
// back when the cover goes.
inline constexpr const TCHAR* EnvCloudMaterial = TEXT("/Game/Look/Env/M_Env_Clouds");
inline constexpr const TCHAR* EngineCloudMaterial = TEXT("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst");
// The sea's surface: a single-layer water material for a grid mesh over open water.
inline constexpr const TCHAR* EnvSeaMaterial = TEXT("/Game/Look/Env/M_Env_Sea");
inline constexpr FLookScalarParameter EnvScalarParameters[] = {
	{TEXT("SkyStars"), &ftcore::SceneLook::skyStars},
	{TEXT("SkyStarMag"), &ftcore::SceneLook::skyStarMag},
	{TEXT("SkyGlow"), &ftcore::SceneLook::skyGlow},
	{TEXT("SkyGlowKelvin"), &ftcore::SceneLook::skyGlowKelvin},
	{TEXT("SkyGlowDeg"), &ftcore::SceneLook::skyGlowDeg},
	{TEXT("SkyGlowWidthDeg"), &ftcore::SceneLook::skyGlowWidthDeg},
	{TEXT("SkyFlat"), &ftcore::SceneLook::skyFlat},
	{TEXT("SkyFlatLuminance"), &ftcore::SceneLook::skyFlatLuminance},
	{TEXT("WindDeg"), &ftcore::SceneLook::windDeg},
	{TEXT("WindMps"), &ftcore::SceneLook::windMps},
	{TEXT("CloudCover"), &ftcore::SceneLook::cloudCover},
	{TEXT("CloudType"), &ftcore::SceneLook::cloudType},
	{TEXT("CloudAlbedo"), &ftcore::SceneLook::cloudAlbedo},
	{TEXT("CloudDensity"), &ftcore::SceneLook::cloudDensity},
	{TEXT("CloudDrift"), &ftcore::SceneLook::cloudDrift},
	{TEXT("CloudUnderglow"), &ftcore::SceneLook::cloudUnderglow},
	{TEXT("CloudUnderglowKelvin"), &ftcore::SceneLook::cloudUnderglowKelvin},
	{TEXT("SeaFoam"), &ftcore::SceneLook::seaFoam},
	{TEXT("SeaFoamBandCm"), &ftcore::SceneLook::seaFoamBandCm},
};
// The storm flash's glow inside the cloud (Env/Clouds.ush, FTEnvCloudFlash's Flash inputs). Not look fields: the
// flash (UFTStormFlashSubsystem) writes them each frame and ApplyLookParameters leaves them alone. The collection's
// defaults leave the cloud unlit by any flash.
struct FEnvFlashParameter
{
	const TCHAR* Name;
	float Default;
};
inline constexpr FEnvFlashParameter EnvFlashParameters[] = {
	{TEXT("StormFlashLum"), 0.f},      // the glow at the centre now, luminance at the scene scale
	{TEXT("StormFlashKelvin"), 6500.f},
	{TEXT("StormFlashXCm"), 0.f},      // the centre across the deck, engine world cm
	{TEXT("StormFlashYCm"), 0.f},
	{TEXT("StormFlashHalfCm"), 0.f},   // the glow's half, tenth and end across the deck, cm
	{TEXT("StormFlashTenthCm"), 0.f},
	{TEXT("StormFlashNoneCm"), 0.f},
};
inline constexpr int32 EnvFlashLum = 0, EnvFlashKelvin = 1, EnvFlashXCm = 2, EnvFlashYCm = 3, EnvFlashHalfCm = 4,
	EnvFlashTenthCm = 5, EnvFlashNoneCm = 6;
// The sea's waves aren't fields: ApplyLookParameters builds them from the look's swell, wind and fetch
// (ftcore::seaWaves) and writes each wave's packed vector (ftcore::packSeaWave) and the shared steepness.
inline constexpr const TCHAR* SeaWaveParameters[] = {
	TEXT("SeaWave0"), TEXT("SeaWave1"), TEXT("SeaWave2"), TEXT("SeaWave3"),
	TEXT("SeaWave4"), TEXT("SeaWave5"), TEXT("SeaWave6"), TEXT("SeaWave7"),
};
static_assert(UE_ARRAY_COUNT(SeaWaveParameters) == ftcore::kSeaWaveCount, "one vector a wave");
inline constexpr const TCHAR* SeaSteepnessParameter = TEXT("SeaQ");

// The ground master's layers, each wearing the surface its kind gives the role. Its parameters are named after them:
// "<Layer><Map>" for a texture, "<Layer>Tint", "<Layer>TileCm" and "<Layer>Roughness".
struct FGroundLayer
{
	ftcore::SurfaceRole Role;
	const TCHAR* Name;
};
inline constexpr FGroundLayer GroundLayers[] = {
	{ftcore::SurfaceRole::Ground, TEXT("Ground")},
	{ftcore::SurfaceRole::Rock, TEXT("Rock")},
	{ftcore::SurfaceRole::Road, TEXT("Road")},
};
// A surface's maps: the suffix of FTBuildSurfaces' texture and the ground master's name for it.
struct FSurfaceMap
{
	const TCHAR* Suffix;
	const TCHAR* Name;
};
inline constexpr FSurfaceMap SurfaceMaps[] = {
	{TEXT("D"), TEXT("Albedo")},
	{TEXT("N"), TEXT("Normal")},
	{TEXT("ARM"), TEXT("Arm")},
};

// The package of surface Id's instance of the photographed master: SurfaceFolder/<Id>/MI_Surface_<Id>.
FORGOTTENTHIRD_API FString SurfaceInstancePackage(const FString& Id);
// The package of surface Id's texture with Suffix (D, N or ARM: colour, DirectX normal, packed AO/roughness/metal):
// SurfaceFolder/<Id>/T_<Id>_<Suffix>.
FORGOTTENTHIRD_API FString SurfaceTexturePackage(const FString& Id, const TCHAR* Suffix);
// That texture, or null, quietly, when it hasn't been built.
FORGOTTENTHIRD_API UTexture* LoadSurfaceTexture(const FString& Id, const TCHAR* Suffix);
// The package of surface Id's window instance: WindowFolder/MIW_<Id>.
FORGOTTENTHIRD_API FString WindowInstancePackage(const FString& Id);

#if WITH_EDITOR
// A new mask for the ground master's "RoadMask", "ShapeMask" or "FlowMask" in Outer: Size x Size bytes, row by row
// along +Y and each row along +X, as ftcore::roadMask, ftcore::shapeMask and ftcore::flowMask fill them. They're kept as
// they are (linear, uncompressed, clamped at the edges, loaded whole), and the package holds them as a PNG.
FORGOTTENTHIRD_API UTexture2D* NewGroundMask(UObject* Outer, const TCHAR* Name, int32 Size, const uint8* Bytes, EObjectFlags Flags);
#endif

// Spawns the sun (pointing along SunRotation), sky light, atmosphere, fog, clouds and post-process volume
// into World, labelled Sun, SkyLight, SkyAtmosphere, HeightFog, VolumetricCloud and PostProcessVolume.
FORGOTTENTHIRD_API void SpawnLook(UWorld* World, const FActorSpawnParameters& Spawn, const ftcore::SceneLook& Look,
	const FRotator& SunRotation);

// Writes Look into the look actors SpawnLook put in World (the unbound priority-0 post-process volume, the atmosphere's
// sun, the sky light, the height fog and the clouds), in place: a field is written only where Look differs from
// Current, what the actors carry now (ftcore::SceneLook{} for a map as built), so a field a world leaves at the shared
// value keeps whatever the map has. The number of fields written, or -1, with nothing written, when World has no such
// volume yet. See docs/PHOTOREAL_LOOK.md.
FORGOTTENTHIRD_API int32 ApplyLook(UWorld* World, const ftcore::SceneLook& Look, const ftcore::SceneLook& Current);

// Sets whether World's atmosphere sun casts the cloud layer's shadows. ApplyLook never writes this, so a map keeps what its
// sun has; a world wave sets it for the changed world's cover and gives the map's own back when its look is restored. The
// flag as it was (0 or 1), or -1 when World has no atmosphere sun.
FORGOTTENTHIRD_API int32 SetSunCloudShadows(UWorld* World, bool bCast);

// Writes Look's wetness, water and glow into World's instance of the look's parameter collection (LookCollection), and
// its sky, wind, clouds and sea into the environment's (EnvCollection). The number of parameters written; 0 when neither
// collection has been built (no material reads them then); -1, with nothing written, while World has no instance yet of
// one that has.
FORGOTTENTHIRD_API int32 ApplyLookParameters(UWorld* World, const ftcore::SceneLook& Look);

// The flat dome, for a look with skyFlat above 0: the sky drawn as the engine's sky sphere wearing M_Env_Sky (unlit, opaque,
// a sky material), SkyDomeRadiusCm round the world's origin so it stands behind everything, and taken in by the sky light's
// real-time capture, so the dome is the light. Its luminance is MPC_Env's SkyFlat and SkyFlatLuminance (ApplyLookParameters
// writes them). One transient actor tagged SkyDomeTag, with no collision, shadow or navigation: put in when Look wants a
// dome and World has none, kept when it has one, taken away when Look wants none. 1 when a dome is drawn, 0 when none is
// wanted, -1 (a warning logged) when one is wanted and the mesh or M_Env_Sky (FTBuildEnvMaterials) is missing. Whenever a
// dome is wanted or taken away it logs one line (LogForgottenThird, Display), reading back what the scene carries:
//   Look: <id> flat dome: <drawn|kept|NOT DRAWN> (radius R km); read back: SkyFlat F, SkyFlatLuminance L (MPC_Env),
//     exposure EV100 min A, max B (pinned|NOT pinned), bias C (the look volume), sun S lux (the atmosphere sun's
//     intensity, or "no atmosphere sun")
//   Look: <id> flat dome: taken away (skyFlat 0).
inline constexpr const TCHAR* SkyDomeMesh = TEXT("/Engine/EngineSky/SM_SkySphere");
inline constexpr const TCHAR* SkyDomeTag = TEXT("FTSkyDome");
inline constexpr double SkyDomeRadiusCm = 1.0e7; // 100 km, past every world's far edge
FORGOTTENTHIRD_API int32 SetSkyDome(UWorld* World, const ftcore::SceneLook& Look, const FString& LookId);

// Loads the world surface master: a "Color" vector held to a plausible albedo, "Roughness", "Metallic" and
// a low-frequency mottle on the world position ("Variation", "VariationScale"). Null, with an error logged,
// when it hasn't been built.
FORGOTTENTHIRD_API UMaterialInterface* LoadSurface();

// Reads Data/Field/surfaces.json into Table. True with an empty table when the file is missing; false, with
// the problems logged, when it's refused.
FORGOTTENTHIRD_API bool LoadSurfaceTable(ftcore::SurfaceTable& Table);

// The photographed surface Kind's Role wears, with the tint it wears it in: an instance of the photographed
// master taking a "Color" tint like the surface master's. Null when the table gives the role no surface, or,
// with a warning logged, when the surface hasn't been built.
FORGOTTENTHIRD_API UMaterialInterface* LoadSurfaceFor(const ftcore::SurfaceTable& Table, ftcore::WorldKind Kind,
	ftcore::SurfaceRole Role, FLinearColor& OutTint);
}
