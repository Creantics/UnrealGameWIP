#include "FTGreyNightSubsystem.h"

#include "Components/ExponentialHeightFogComponent.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FTLookSubsystem.h"
#include "FTSceneLook.h"
#include "FTText.h"
#include "ForgottenThird.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

#include "ftcore/GreyNight.h"
#include "ftcore/LookTable.h"

#include <string>
#include <vector>

namespace
{
// The grey build's tints, by class (FTBuildMassingWorldCommandlet.cpp, the -Grey block's Names, in ftcore::GreyClass order).
constexpr const TCHAR* kGreyMaterialNames[ftcore::kGreyClassCount] = {TEXT("MI_Grey_Ground"), TEXT("MI_Grey_Building"),
	TEXT("MI_Grey_Landmark"), TEXT("MI_Grey_Enterable"), TEXT("MI_Grey_Route"), TEXT("MI_Grey_Skiff"), TEXT("MI_Grey_Water"),
	TEXT("MI_Grey_Skyline")};
// A room's tint: the enterable colour under its own name (FTBuildMassingWorldCommandlet.cpp, GreyRoomMat).
constexpr const TCHAR* kGreyRoomMaterialName = TEXT("MI_Grey_EnterableRoom");

ftcore::GreyClass ClassOfMaterial(const UMaterialInterface* Material)
{
	if (!Material)
	{
		return ftcore::GreyClass::Skip;
	}
	const FString Name = Material->GetName();
	for (int32 C = 0; C < ftcore::kGreyClassCount; ++C)
	{
		if (Name.Equals(kGreyMaterialNames[C], ESearchCase::CaseSensitive))
		{
			return static_cast<ftcore::GreyClass>(C);
		}
	}
	// A room (ftcore::greyIsRoom) wears the enterable colour under its own name.
	if (Name.Equals(kGreyRoomMaterialName, ESearchCase::CaseSensitive))
	{
		return ftcore::GreyClass::Enterable;
	}
	return ftcore::GreyClass::Skip;
}

bool IsRoomTint(const UMaterialInterface* Material)
{
	return Material && Material->GetName().Equals(kGreyRoomMaterialName, ESearchCase::CaseSensitive);
}

// The grey build's sea plane and its far skirt (FTBuildMassingWorldCommandlet.cpp, SeaTint): planes, not cubes.
bool IsSeaTint(const UMaterialInterface* Material)
{
	return Material && Material->GetName().Equals(TEXT("MI_Massing_Sea"), ESearchCase::CaseSensitive);
}

FString ClassList(unsigned Classes)
{
	FString Out;
	for (int32 C = 0; C < ftcore::kGreyClassCount; ++C)
	{
		if (ftcore::greyNightTakes(Classes, static_cast<ftcore::GreyClass>(C)))
		{
			Out += (Out.IsEmpty() ? TEXT("") : TEXT(", ")) + FT::ToFString(std::string(ftcore::greyClassName(static_cast<ftcore::GreyClass>(C))));
		}
	}
	return Out;
}

// One grey box as the map keeps it: its class and its transform (the cube's scale is its size in metres).
struct FGreyBox
{
	ftcore::GreyClass Class;
	FTransform Transform;
	bool bRoom = false; // wears the room tint: an enterable box with an inside, not a climbed piece
};

UMaterialInstanceDynamic* Glow(UMaterialInterface* Sign, UObject* Outer, const ftcore::GreyNightRgb& Rgb, float Nits)
{
	UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(Sign, Outer);
	Mid->SetVectorParameterValue(TEXT("SignColor"), FLinearColor(Rgb.r, Rgb.g, Rgb.b));
	Mid->SetScalarParameterValue(TEXT("SignStrength"), Nits);
	return Mid;
}

UInstancedStaticMeshComponent* PieceComponent(AActor& Holder, UStaticMesh* Mesh, UMaterialInterface* Material, const TCHAR* Name, bool bLight)
{
	// The windows (many) in a hierarchical component, culled by cluster, out of the bounce lighting; the lamps and edges
	// (few) in a plain one, as emissive light sources (the instancer's bEmissive).
	UInstancedStaticMeshComponent* Comp = bLight ? NewObject<UInstancedStaticMeshComponent>(&Holder, Name)
		: NewObject<UHierarchicalInstancedStaticMeshComponent>(&Holder, Name);
	Comp->CreationMethod = EComponentCreationMethod::Instance;
	Comp->SetMobility(EComponentMobility::Movable);
	Comp->SetStaticMesh(Mesh);
	Comp->SetMaterial(0, Material);
	Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Comp->SetCanEverAffectNavigation(false);
	Comp->SetCastShadow(false);
	Comp->SetVisibleInRayTracing(true);
	Comp->SetAffectDistanceFieldLighting(false);
	Comp->SetAffectDynamicIndirectLighting(bLight);
	Comp->SetEmissiveLightSource(bLight);
	Comp->SetupAttachment(Holder.GetRootComponent());
	Holder.AddInstanceComponent(Comp);
	Comp->RegisterComponent();
	return Comp;
}

// The pieces in a box's frame, turned and placed by the box's pose (its scale left out: a piece's size is its own).
void AddPieces(TArray<FTransform>& Out, const FTransform& Box, const std::vector<ftcore::GreyNightPiece>& Pieces, double MeshCm)
{
	const FQuat Turn = Box.GetRotation();
	const FVector At = Box.GetLocation();
	for (const ftcore::GreyNightPiece& P : Pieces)
	{
		const FVector Local(P.x * 100.0, P.y * 100.0, P.z * 100.0);
		Out.Add(FTransform(Turn, At + Turn.RotateVector(Local), FVector(P.sx, P.sy, P.sz) * (100.0 / MeshCm)));
	}
}

// The lamps' light (ftcore::greyLampLight) for the kept dots `Lamps` (each turned as its box): a spot under each, a
// disc on the ground heightM under it, the leak rule against the rooms (boxes wearing the room tint; climbed pieces
// are left out). Logs the spots, lamps and narrowed-sample lines, counted from what was laid. Moves the dead
// lamps' dots out of `Lamps` into `DeadDots`, to be laid dark. Returns the discs laid.
int32 LayLampLight(AActor& Holder, const FString& LookId, const ftcore::GreyNight::Lamps& L, TArray<FTransform>& Lamps,
	TArray<FTransform>& DeadDots, const TArray<FGreyBox>& Boxes)
{
	// The rooms from above (metres): centre, half sizes, heading, and the height the box spans.
	std::vector<ftcore::GreyFootprint> Enterable;
	TArray<FVector> EnterableAt;
	for (const FGreyBox& B : Boxes)
	{
		if (!B.bRoom)
		{
			continue;
		}
		const FVector Half = B.Transform.GetScale3D().GetAbs() * 0.5;
		const FBox Span = FBox(FVector(-50.0), FVector(50.0)).TransformBy(B.Transform); // the engine cube, a metre across
		const FVector At = B.Transform.GetLocation() * 0.01;
		Enterable.push_back({static_cast<float>(At.X), static_cast<float>(At.Y), static_cast<float>(Half.X), static_cast<float>(Half.Y),
			static_cast<float>(B.Transform.Rotator().Yaw), static_cast<float>(Span.Min.Z * 0.01), static_cast<float>(Span.Max.Z * 0.01)});
		EnterableAt.Add(At);
	}

	const bool bSpots = L.spotCandela > 0.f;
	const bool bDiscs = L.poolNits > 0.f;
	UStaticMesh* Disc = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	UMaterialInterface* PoolMaterial = LoadObject<UMaterialInterface>(nullptr, *(FString(FTScene::LookPoolMaterial) + TEXT(".M_Look_Pool")));
	if (bDiscs && (!Disc || !PoolMaterial))
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("GreyNight: %s lamps: discs NOT LAID: the engine cylinder or %s is missing (FTBuildLookMaterials -Pool)."),
			*LookId, FTScene::LookPoolMaterial);
	}
	// The engine scales a light's draw distance and its fade by r.LightMaxDrawDistanceScale; the discs take the same.
	float DrawScale = 1.f;
	if (IConsoleVariable* Cvar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.LightMaxDrawDistanceScale")))
	{
		DrawScale = Cvar->GetFloat();
	}
	const FLinearColor Color(L.rgb.r, L.rgb.g, L.rgb.b);
	TArray<FTransform> Fading, Full;
	// Each disc's fall-off (ftcore::greyPoolCone): reach, cos inner, cos outer, laid as its custom data 0..2.
	TArray<FVector3f> FadingCone, FullCone;
	TArray<USpotLightComponent*> Spots;
	Spots.Reserve(bSpots ? Lamps.Num() : 0);
	int32 Alive = 0, Dead = 0, SampleLamp = -1, SampleBox = -1;
	TArray<bool> DeadMask;
	DeadMask.Init(false, Lamps.Num());
	float SampleClear = 0.f;
	ftcore::GreyLampLight Sample;
	for (int32 I = 0; I < Lamps.Num(); ++I)
	{
		const FTransform& Dot = Lamps[I];
		const FVector At = Dot.GetLocation() * 0.01; // metres
		int32 Nearest = -1;
		const float Clear = ftcore::greyLampClearance(static_cast<float>(At.X), static_cast<float>(At.Y), static_cast<float>(At.Z), L.spotRadiusM,
			Enterable, &Nearest);
		const bool bDead = ftcore::greyLampDead(L, ftcore::greyNightSeed(At.X, At.Y, At.Z));
		const ftcore::GreyLampLight Light = ftcore::greyLampLight(L, Clear, bDead);
		++(bDead ? Dead : Alive);
		DeadMask[I] = bDead;
		if (bSpots && Light.state == ftcore::GreyLampState::Narrowed && SampleLamp < 0 && Nearest >= 0)
		{
			SampleLamp = I;
			SampleBox = Nearest;
			SampleClear = Clear;
			Sample = Light;
		}
		const FQuat Turn = Dot.GetRotation();
		if (bDiscs && Disc && PoolMaterial && Light.poolM > 0.01f)
		{
			// The engine cylinder is a metre across and high, about its middle: 2 cm thick, standing 1 cm off the ground.
			const FVector Foot = Dot.GetLocation() + Turn.GetUpVector() * (-L.heightM * 100.0 + 2.0);
			const double Across = 2.0 * Light.poolM;
			(Light.poolFades ? Fading : Full).Add(FTransform(Turn, Foot, FVector(Across, Across, 0.02)));
			const ftcore::GreyPoolCone Cone = ftcore::greyPoolCone(L, Light);
			(Light.poolFades ? FadingCone : FullCone).Add(FVector3f(Cone.reachM, Cone.cosInner, Cone.cosOuter));
		}
		if (Light.spot)
		{
			USpotLightComponent* Spot = NewObject<USpotLightComponent>(&Holder);
			Spot->CreationMethod = EComponentCreationMethod::Instance;
			Spot->SetMobility(EComponentMobility::Movable);
			Spot->SetupAttachment(Holder.GetRootComponent());
			Spot->SetRelativeLocationAndRotation(Dot.GetLocation(), FRotator(-90.0, 0.0, 0.0)); // the holder stands at the origin
			Spot->SetCastShadows(false);
			Spot->SetIntensityUnits(ELightUnits::Candelas);
			Spot->SetIntensity(Light.candela);
			Spot->SetLightColor(Color);
			Spot->SetAttenuationRadius(L.spotRadiusM * 100.f);
			Spot->SetInnerConeAngle(Light.innerDeg);
			Spot->SetOuterConeAngle(Light.outerDeg);
			Spot->SetMaxDrawDistance(L.spotDrawM * 100.f);
			Spot->SetMaxDistanceFadeRange(L.spotFadeM * 100.f);
			Spot->SetVolumetricScatteringIntensity(L.spotFogScatter);
			Spot->SetVisibility(!bDead);
			Holder.AddInstanceComponent(Spot);
			Spot->RegisterComponent();
			Spots.Add(Spot);
		}
	}

	const auto LayDiscs = [&](const TArray<FTransform>& Xfs, const TArray<FVector3f>& Cones, float DrawM, float FadeM, const TCHAR* Name) {
		if (Xfs.IsEmpty())
		{
			return;
		}
		UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(PoolMaterial, &Holder);
		Mid->SetVectorParameterValue(TEXT("SignColor"), Color);
		Mid->SetScalarParameterValue(TEXT("SignStrength"), L.poolNits);
		Mid->SetScalarParameterValue(TEXT("PoolDrawM"), DrawM);
		Mid->SetScalarParameterValue(TEXT("PoolFadeM"), FadeM);
		Mid->SetScalarParameterValue(TEXT("PoolHeightM"), L.heightM);
		UInstancedStaticMeshComponent* Comp = PieceComponent(Holder, Disc, Mid, Name, false);
		Comp->SetNumCustomDataFloats(3);
		const TArray<int32> Ids = Comp->AddInstances(Xfs, true, true);
		for (int32 K = 0; K < Ids.Num() && K < Cones.Num(); ++K)
		{
			const float Data[3] = {Cones[K].X, Cones[K].Y, Cones[K].Z};
			Comp->SetCustomData(Ids[K], MakeArrayView(Data, 3), false);
		}
		Comp->MarkRenderStateDirty();
	};
	LayDiscs(Fading, FadingCone, L.spotDrawM * DrawScale, L.spotFadeM * DrawScale, TEXT("GreyNightPoolsFading"));
	LayDiscs(Full, FullCone, 0.f, 0.f, TEXT("GreyNightPoolsFull"));

	// Counted back from the spot lights as laid.
	int32 On = 0, Narrowed = 0, AtZero = 0, NotCandela = 0;
	for (const USpotLightComponent* Spot : Spots)
	{
		NotCandela += Spot->IntensityUnits != ELightUnits::Candelas ? 1 : 0;
		if (!Spot->IsVisible() || !(Spot->Intensity > 0.f))
		{
			++AtZero;
		}
		else if (Spot->OuterConeAngle < L.spotOuterDeg - 0.01f)
		{
			++Narrowed;
		}
		else
		{
			++On;
		}
	}
	const USpotLightComponent* First = Spots.IsEmpty() ? nullptr : Spots[0];
	if (bSpots)
	{
		UE_LOG(LogForgottenThird, Display,
			TEXT("GreyNight: %s spots: %d on, %d narrowed, %d off (of %d kept lamps, %d laid at 0 for dead ones), %.1f cd, cones %.1f / %.1f deg, reach %.1f m, draw distance %.1f m fade %.1f m (r.LightMaxDrawDistanceScale %.2f), fog scatter %.2f"),
			*LookId, On, Narrowed, Alive - On - Narrowed, Lamps.Num(), AtZero, L.spotCandela, L.spotInnerDeg, L.spotOuterDeg,
			First ? First->AttenuationRadius * 0.01f : L.spotRadiusM, First ? First->MaxDrawDistance * 0.01f : L.spotDrawM,
			First ? First->MaxDistanceFadeRange * 0.01f : L.spotFadeM, DrawScale, L.spotFogScatter);
		if (NotCandela > 0)
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("GreyNight: %s spots: %d NOT IN CANDELAS as read back."), *LookId, NotCandela);
		}
	}
	else
	{
		UE_LOG(LogForgottenThird, Display, TEXT("GreyNight: %s spots: none (spotCandela 0)"), *LookId);
	}
	UE_LOG(LogForgottenThird, Display, TEXT("GreyNight: %s lamps: %d alive, %d dead, draw distance %s; discs: %d fading in, %d at full, %.2f nits"), *LookId,
		Alive, Dead, First ? *FString::Printf(TEXT("%.1f m"), First->MaxDrawDistance * 0.01f * DrawScale) : TEXT("none (no spots)"), Fading.Num(), Full.Num(),
		L.poolNits);
	if (SampleLamp >= 0)
	{
		const FVector Lamp = Lamps[SampleLamp].GetLocation() * 0.01;
		const FVector Box = EnterableAt[SampleBox];
		UE_LOG(LogForgottenThird, Display,
			TEXT("GreyNight: %s narrowed sample: the lamp at (%.2f, %.2f, %.2f) m, outer %.1f deg inner %.1f deg, pool %.2f m, beside the room box centred (%.2f, %.2f, %.2f) m, %.2f m clear"),
			*LookId, Lamp.X, Lamp.Y, Lamp.Z, Sample.outerDeg, Sample.innerDeg, ftcore::greyLampGroundRadius(L.heightM, Sample.outerDeg, L.spotRadiusM), Box.X,
			Box.Y, Box.Z, SampleClear);
	}
	else if (bSpots)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("GreyNight: %s narrowed sample: none (%d room boxes)"), *LookId, static_cast<int32>(Enterable.size()));
	}
	// The dead lamps' dots go dark (laid apart by the caller at 0 nits).
	if (Dead > 0)
	{
		TArray<FTransform> Live;
		Live.Reserve(Alive);
		DeadDots.Reserve(Dead);
		for (int32 I = 0; I < Lamps.Num(); ++I)
		{
			(DeadMask[I] ? DeadDots : Live).Add(Lamps[I]);
		}
		Lamps = MoveTemp(Live);
	}
	return Fading.Num() + Full.Num();
}
} // namespace

bool UFTGreyNightSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && (World->WorldType == EWorldType::Game || World->WorldType == EWorldType::PIE) && Super::ShouldCreateSubsystem(Outer);
}

void UFTGreyNightSubsystem::Deinitialize()
{
	// The world is going: its actors and components go with it, so nothing is given back.
	Holder.Reset();
	Fogs.Reset();
	Waters.Reset();
	Pieces = 0;
	Super::Deinitialize();
}

void UFTGreyNightSubsystem::Clear()
{
	if (AActor* Old = Holder.Get())
	{
		Old->Destroy();
	}
	Holder.Reset();
	for (const FFogWas& F : Fogs)
	{
		if (UExponentialHeightFogComponent* Fog = F.Fog.Get())
		{
			Fog->SetVolumetricFogEmissive(F.Emissive);
			Fog->SetFogDensity(F.Density);
			Fog->SetVolumetricFogAlbedo(F.Albedo);
		}
	}
	Fogs.Reset();
	for (const FWaterWas& W : Waters)
	{
		if (UStaticMeshComponent* Comp = W.Component.Get())
		{
			Comp->SetMaterial(W.Slot, W.Material.Get());
		}
	}
	Waters.Reset();
	Pieces = 0;
}

int32 UFTGreyNightSubsystem::Apply(const FString& LookId)
{
	Clear();
	UWorld* World = GetWorld();
	if (!World || LookId.IsEmpty())
	{
		return 0;
	}
	const FTCHARToUTF8 Id(*LookId);
	const ftcore::GreyNight* Block = FTLook::Table().findGreyNight(std::string_view(Id.Get(), static_cast<size_t>(Id.Length())));
	if (!Block)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("GreyNight: %s has no grey_night block; nothing laid."), *LookId);
		return 0;
	}

	// The grey boxes: engine cubes wearing a grey tint in slot 0, as instances or (the instancer's fallback) as components.
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	TArray<FGreyBox> Boxes;
	int32 Seen[ftcore::kGreyClassCount] = {};
	TArray<TPair<UStaticMeshComponent*, int32>> WaterSlots;
	TArray<TPair<UStaticMeshComponent*, int32>> SeaSlots;
	const bool bSea = Block->water.on && Block->water.sea > 0.5f;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		if (It->ActorHasTag(HolderTag))
		{
			continue;
		}
		for (UActorComponent* Comp : It->GetComponents())
		{
			UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Comp);
			if (!Mesh || !Mesh->IsRegistered() || Mesh->bHiddenInGame || !Mesh->IsVisible())
			{
				continue;
			}
			if (bSea && IsSeaTint(Mesh->GetMaterial(0)))
			{
				SeaSlots.Add({Mesh, 0});
				continue;
			}
			if (Mesh->GetStaticMesh() != Cube)
			{
				continue;
			}
			const ftcore::GreyClass Class = ClassOfMaterial(Mesh->GetMaterial(0));
			if (Class == ftcore::GreyClass::Skip)
			{
				continue;
			}
			const bool bRoom = IsRoomTint(Mesh->GetMaterial(0));
			if (Class == ftcore::GreyClass::Water)
			{
				WaterSlots.Add({Mesh, 0});
			}
			if (UInstancedStaticMeshComponent* Ism = Cast<UInstancedStaticMeshComponent>(Mesh))
			{
				const int32 Count = Ism->GetInstanceCount();
				for (int32 I = 0; I < Count; ++I)
				{
					FTransform T;
					if (Ism->GetInstanceTransform(I, T, true))
					{
						Boxes.Add({Class, T, bRoom});
					}
				}
				Seen[static_cast<int32>(Class)] += Count;
			}
			else
			{
				Boxes.Add({Class, Mesh->GetComponentTransform(), bRoom});
				++Seen[static_cast<int32>(Class)];
			}
		}
	}
	if (Boxes.IsEmpty())
	{
		UE_LOG(LogForgottenThird, Display, TEXT("GreyNight: %s: no grey boxes in this map; nothing laid."), *LookId);
		return 0;
	}

	const ftcore::GreyNight& G = *Block;
	UMaterialInterface* Sign = LoadObject<UMaterialInterface>(nullptr, *(FString(FTScene::LookSignMaterial) + TEXT(".M_Look_Sign")));
	const bool bPieces = G.windows.on || G.lamps.on || G.edges.on;
	if (bPieces && (!Cube || !Sphere || !Sign))
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("GreyNight: %s: the engine cube or sphere or %s is missing; no windows, lamps or edges."), *LookId,
			FTScene::LookSignMaterial);
	}
	if (bPieces && Cube && Sphere && Sign)
	{
		FActorSpawnParameters Spawn;
		Spawn.ObjectFlags |= RF_Transient;
		AActor* NewHolder = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Spawn);
		if (NewHolder)
		{
			NewHolder->Tags.Add(HolderTag);
			USceneComponent* Root = NewObject<USceneComponent>(NewHolder);
			Root->SetMobility(EComponentMobility::Movable);
			NewHolder->SetRootComponent(Root);
			Root->RegisterComponent();
			NewHolder->AddInstanceComponent(Root);
			Holder = NewHolder;

			const double CubeCm = 100.0, SphereCm = 100.0; // the engine's basic shapes are a metre across
			std::vector<ftcore::GreyNightPiece> Scratch;
			Scratch.reserve(4096);
			TArray<FTransform> Windows, Lamps, Edges;
			int32 WindowBoxes = 0, LampBoxes = 0, EdgeBoxes = 0;
			int64 Cells = 0;
			for (const FGreyBox& B : Boxes)
			{
				const FVector Half = B.Transform.GetScale3D().GetAbs() * 0.5; // metres
				const float Hx = static_cast<float>(Half.X), Hy = static_cast<float>(Half.Y), Hz = static_cast<float>(Half.Z);
				if (G.windows.on && ftcore::greyNightTakes(G.windows.classes, B.Class))
				{
					const FVector At = B.Transform.GetLocation() * 0.01;
					Scratch.clear();
					ftcore::greyNightWindows(G.windows, Hx, Hy, Hz, ftcore::greyNightSeed(At.X, At.Y, At.Z), Scratch);
					Cells += ftcore::greyNightWindowCells(G.windows, Hx, Hy, Hz);
					AddPieces(Windows, B.Transform, Scratch, CubeCm);
					++WindowBoxes;
				}
				if (G.lamps.on && ftcore::greyNightTakes(G.lamps.classes, B.Class))
				{
					Scratch.clear();
					ftcore::greyNightLamps(G.lamps, Hx, Hy, Hz, Scratch);
					AddPieces(Lamps, B.Transform, Scratch, SphereCm);
					++LampBoxes;
				}
				if (G.edges.on && ftcore::greyNightTakes(G.edges.classes, B.Class))
				{
					Scratch.clear();
					ftcore::greyNightEdges(G.edges, Hx, Hy, Hz, Scratch);
					AddPieces(Edges, B.Transform, Scratch, CubeCm);
					++EdgeBoxes;
				}
			}
			// A lamp dot within minGapM of one already laid (world space, in box order) is dropped: where two route boxes
			// meet, their end dots would stand on each other.
			int32 LampsDropped = 0, Discs = 0;
			if (G.lamps.on && G.lamps.minGapM > 0.f && Lamps.Num() > 1)
			{
				std::vector<float> Centres;
				Centres.reserve(static_cast<size_t>(Lamps.Num()) * 3);
				for (const FTransform& X : Lamps)
				{
					const FVector P = X.GetLocation() * 0.01; // metres
					Centres.push_back(static_cast<float>(P.X));
					Centres.push_back(static_cast<float>(P.Y));
					Centres.push_back(static_cast<float>(P.Z));
				}
				std::vector<unsigned char> Keep;
				LampsDropped = ftcore::greyNightDropNear(Centres, G.lamps.minGapM, Keep);
				if (LampsDropped > 0)
				{
					TArray<FTransform> Kept;
					Kept.Reserve(Lamps.Num() - LampsDropped);
					for (int32 I = 0; I < Lamps.Num(); ++I)
					{
						if (Keep[static_cast<size_t>(I)] != 0)
						{
							Kept.Add(Lamps[I]);
						}
					}
					Lamps = MoveTemp(Kept);
				}
			}
			const auto Lay = [&](const TArray<FTransform>& Xfs, UStaticMesh* Mesh, const ftcore::GreyNightRgb& Rgb, float Nits, const TCHAR* Name, bool bLight) {
				if (Xfs.IsEmpty())
				{
					return;
				}
				UInstancedStaticMeshComponent* Comp = PieceComponent(*NewHolder, Mesh, Glow(Sign, NewHolder, Rgb, Nits), Name, bLight);
				Comp->AddInstances(Xfs, false, true);
			};
			if (G.windows.on)
			{
				Lay(Windows, Cube, G.windows.rgb, G.windows.nits, TEXT("GreyNightWindows"), false);
				UE_LOG(LogForgottenThird, Display,
					TEXT("GreyNight: %s windows on %s: %d boxes, %lld cells, %d lit (cell %.2f x %.2f m, pitch %.2f x %.2f m, share %.2f), rgb %.2f %.2f %.2f, %.1f nits"),
					*LookId, *ClassList(G.windows.classes), WindowBoxes, Cells, Windows.Num(), G.windows.cellW, G.windows.cellH, G.windows.pitchW,
					G.windows.pitchH, G.windows.litShare, G.windows.rgb.r, G.windows.rgb.g, G.windows.rgb.b, G.windows.nits);
			}
			TArray<FTransform> DeadDots;
			if (G.lamps.on)
			{
				// The lamps' light, when the block sets it: off by default, so a block without it lays the dots alone.
				// A dead lamp's dot is laid dark, apart.
				if (G.lamps.spotCandela > 0.f || G.lamps.poolNits > 0.f)
				{
					Discs = LayLampLight(*NewHolder, LookId, G.lamps, Lamps, DeadDots, Boxes);
				}
				Lay(Lamps, Sphere, G.lamps.rgb, G.lamps.nits, TEXT("GreyNightLamps"), true);
				Lay(DeadDots, Sphere, G.lamps.rgb, 0.f, TEXT("GreyNightLampsDead"), false);
				UE_LOG(LogForgottenThird, Display,
					TEXT("GreyNight: %s lamps on %s: %d boxes, %d dots (pitch %.1f m, dot %.2f m, %.1f m up, inset %.2f m, two rows from %.1f m, rows along %s, dropped %d within %.1f m), rgb %.2f %.2f %.2f, %.1f nits"),
					*LookId, *ClassList(G.lamps.classes), LampBoxes, Lamps.Num() + DeadDots.Num(), G.lamps.pitchM, G.lamps.dotM, G.lamps.heightM, G.lamps.insetM,
					G.lamps.twoRowsFromM, G.lamps.alongX > 0.5f ? TEXT("each box's x") : TEXT("each box's long side"), LampsDropped, G.lamps.minGapM,
					G.lamps.rgb.r, G.lamps.rgb.g, G.lamps.rgb.b, G.lamps.nits);
			}
			if (G.edges.on)
			{
				Lay(Edges, Cube, G.edges.rgb, G.edges.nits, TEXT("GreyNightEdges"), true);
				UE_LOG(LogForgottenThird, Display,
					TEXT("GreyNight: %s edges on %s: %d boxes, %d strips (%.2f m wide, %.3f m high), rgb %.2f %.2f %.2f, %.1f nits"),
					*LookId, *ClassList(G.edges.classes), EdgeBoxes, Edges.Num(), G.edges.widthM, G.edges.thickM, G.edges.rgb.r, G.edges.rgb.g,
					G.edges.rgb.b, G.edges.nits);
			}
			Pieces = Windows.Num() + Lamps.Num() + DeadDots.Num() + Edges.Num() + Discs;
		}
	}

	if (G.skyNight.on || G.skyOvercast.on)
	{
		for (TActorIterator<AExponentialHeightFog> It(World); It; ++It)
		{
			UExponentialHeightFogComponent* Fog = It->GetComponent();
			if (!Fog)
			{
				continue;
			}
			Fogs.Add({Fog, Fog->VolumetricFogEmissive, Fog->FogDensity, Fog->VolumetricFogAlbedo});
			if (G.skyNight.on)
			{
				Fog->SetVolumetricFogEmissive(FLinearColor(G.skyNight.fog.r, G.skyNight.fog.g, G.skyNight.fog.b));
				if (G.skyNight.fogDensity >= 0.f)
				{
					Fog->SetFogDensity(G.skyNight.fogDensity);
				}
			}
			if (G.skyOvercast.on)
			{
				Fog->SetVolumetricFogAlbedo(FLinearColor(G.skyOvercast.flat.r, G.skyOvercast.flat.g, G.skyOvercast.flat.b).ToFColor(true));
			}
		}
		if (G.skyNight.on)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("GreyNight: %s sky night: volumetric fog emissive %.2f %.2f %.2f, density %s, on %d fogs"), *LookId,
				G.skyNight.fog.r, G.skyNight.fog.g, G.skyNight.fog.b,
				G.skyNight.fogDensity >= 0.f ? *FString::Printf(TEXT("%.3f"), G.skyNight.fogDensity) : TEXT("the look's"), Fogs.Num());
		}
		if (G.skyOvercast.on)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("GreyNight: %s sky overcast: volumetric fog albedo %.2f %.2f %.2f on %d fogs"), *LookId,
				G.skyOvercast.flat.r, G.skyOvercast.flat.g, G.skyOvercast.flat.b, Fogs.Num());
		}
	}

	if (G.water.on)
	{
		TMap<UMaterialInterface*, UMaterialInstanceDynamic*> Made;
		TArray<TPair<UStaticMeshComponent*, int32>> Slots = WaterSlots;
		Slots.Append(SeaSlots);
		for (const TPair<UStaticMeshComponent*, int32>& W : Slots)
		{
			UMaterialInterface* Was = W.Key->GetMaterial(W.Value);
			UMaterialInstanceDynamic*& Mid = Made.FindOrAdd(Was);
			if (!Mid)
			{
				Mid = UMaterialInstanceDynamic::Create(Was, this);
				Mid->SetVectorParameterValue(TEXT("Color"), FLinearColor(G.water.rgb.r, G.water.rgb.g, G.water.rgb.b));
				Mid->SetScalarParameterValue(TEXT("Roughness"), G.water.roughness);
			}
			Waters.Add({W.Key, W.Value, Was});
			W.Key->SetMaterial(W.Value, Mid);
		}
		UE_LOG(LogForgottenThird, Display, TEXT("GreyNight: %s water: %d boxes on %d components, rgb %.2f %.2f %.2f, roughness %.2f"), *LookId,
			Seen[static_cast<int32>(ftcore::GreyClass::Water)], WaterSlots.Num(), G.water.rgb.r, G.water.rgb.g, G.water.rgb.b, G.water.roughness);
		if (bSea)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("GreyNight: %s sea: %d planes wearing MI_Massing_Sea, rgb %.3f %.3f %.3f, roughness %.2f"), *LookId,
				SeaSlots.Num(), G.water.rgb.r, G.water.rgb.g, G.water.rgb.b, G.water.roughness);
		}
	}

	UE_LOG(LogForgottenThird, Display,
		TEXT("GreyNight: %s laid: grey boxes ground %d, building %d, landmark %d, enterable %d, route %d, skiff %d, water %d; %d pieces"), *LookId,
		Seen[0], Seen[1], Seen[2], Seen[3], Seen[4], Seen[5], Seen[6], Pieces);
	return Pieces;
}
