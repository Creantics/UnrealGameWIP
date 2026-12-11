#include "FTGameInstance.h"

#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

#include "ForgottenThird.h"
#include "FTStoryStateSubsystem.h"
#include "FTStorySubsystem.h"
#include "FTText.h"
#include "FTUiText.h"

void UFTGameInstance::Init()
{
	// Creates the subsystems.
	Super::Init();
	bAlphaFast = FParse::Param(FCommandLine::Get(), TEXT("AlphaFast"));
	ApplyLaunchSwitches();
	ReloadStory();
	LoadWorlds();
	LoadEncounters();
	// Load the interface text now, so a broken table shows up at launch (and in headless runs, which never draw).
	FTUiText::Culture();
	FString Name;
	if (FParse::Value(FCommandLine::Get(), TEXT("ThirdName="), Name))
	{
		ThirdNameVariant = Name.Equals(TEXT("c2"), ESearchCase::IgnoreCase) ? 1 : 0;
	}
	if (bGreyMaps)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("Worlds: grey maps on (bGreyMaps); a world with a grey map opens on it."));
	}
}

void UFTGameInstance::ApplyLaunchSwitches()
{
	// -StoryDir=, -GreyMaps and -GreyMap=<world>=<map> (ftcore::parseLaunchStory) over the config: a launch file can point the
	// game at a story folder and its grey maps without a settings file being edited.
	ftcore::LaunchStory Launch;
	std::string Why;
	if (!ftcore::parseLaunchStory(FT::ToUtf8(FString(FCommandLine::Get())), Launch, &Why))
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Story: a launch switch is refused (%s); the config stands."), *FT::ToFString(Why));
		return;
	}
	if (Launch.hasStoryDir)
	{
		StoryDir = FT::ToFString(Launch.storyDir);
		GetMutableDefault<UFTGameInstance>()->StoryDir = StoryDir; // read through the defaults by the text overlay and the asset check
	}
	if (Launch.greyMaps)
	{
		bGreyMaps = true;
	}
	for (const std::string& Entry : Launch.greyMapEntries)
	{
		GreyMaps.Add(FT::ToFString(Entry)); // after the config's lines: the switch wins (ftcore::setGreyMap in LoadWorlds)
	}
	if (Launch.hasStoryDir || Launch.greyMaps || !Launch.greyMapEntries.empty())
	{
		UE_LOG(LogForgottenThird, Display, TEXT("Story: launch switches: story folder %s, grey maps %s, %d grey map lines."), *StoryDir,
			bGreyMaps ? TEXT("on") : TEXT("off"), static_cast<int32>(Launch.greyMapEntries.size()));
	}
}

FString UFTGameInstance::StoryRoot() const
{
	return FPaths::IsRelative(StoryDir) ? FPaths::Combine(FPaths::ProjectDir(), StoryDir) : StoryDir;
}

namespace
{
const FTUiText kThirdNameC1(TEXT("party.name.c1"));
const FTUiText kThirdNameC2(TEXT("party.name.c2"));
const FTUiText* const kThirdNameKeys[] = {&kThirdNameC1, &kThirdNameC2};

UFTGameInstance* ThirdNameGame(const UObject* Ctx)
{
	const UWorld* W = Ctx ? Ctx->GetWorld() : nullptr;
	return W ? Cast<UFTGameInstance>(W->GetGameInstance()) : nullptr;
}
} // namespace

const FString& UFTGameInstance::ThirdName(const UObject* Ctx)
{
	const UFTGameInstance* GI = ThirdNameGame(Ctx);
	return kThirdNameKeys[GI && GI->ThirdNameVariant == 1 ? 1 : 0]->Get();
}

void UFTGameInstance::NoteSpeaker(const UObject* Ctx, const FString& Speaker)
{
	UFTGameInstance* GI = Speaker.IsEmpty() ? nullptr : ThirdNameGame(Ctx);
	if (!GI)
	{
		return;
	}
	for (int32 I = 0; I < 2; ++I)
	{
		if (Speaker.Equals(kThirdNameKeys[I]->Get(), ESearchCase::IgnoreCase))
		{
			GI->ThirdNameVariant = I;
			return;
		}
	}
}

void UFTGameInstance::LoadWorlds()
{
	Worlds = ftcore::WorldTable{};
	const FString File = FPaths::ProjectDir() / TEXT("Data/Field/worlds.json");
	TArray<uint8> Bytes;
	if (!IFileManager::Get().FileExists(*File) || !FFileHelper::LoadFileToArray(Bytes, *File))
	{
		UE_LOG(LogForgottenThird, Log, TEXT("Worlds: no Data/Field/worlds.json; field steps use the Explore map."));
		return;
	}
	std::string Error;
	std::vector<std::string> Warnings;
	if (!ftcore::importWorldTable(FT::BytesAsText(Bytes), Worlds, &Error, &Warnings))
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Worlds: Data/Field/worlds.json refused; field steps use the Explore map: %s"),
			*FT::ToFString(Error).TrimEnd());
		return;
	}
	for (const std::string& Warning : Warnings)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Worlds: %s"), *FT::ToFString(Warning));
	}
	for (const FString& Entry : GreyMaps)
	{
		std::string Why;
		if (ftcore::setGreyMap(Worlds, FT::ToUtf8(Entry), &Why))
		{
			UE_LOG(LogForgottenThird, Display, TEXT("Worlds: grey map %s (local setting)."), *Entry);
		}
		else
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("Worlds: the local grey map setting '%s' is refused: %s."), *Entry, *FT::ToFString(Why));
		}
	}
	UE_LOG(LogForgottenThird, Log, TEXT("Worlds: %d worlds, %d scenes placed."), static_cast<int32>(Worlds.worlds.size()),
		static_cast<int32>(Worlds.scenes.size()));
}

void UFTGameInstance::LoadEncounters()
{
	Roster = ftcore::EnemyRoster{};
	Encounters = ftcore::EncounterTable{};
	const FString Dir = FPaths::ProjectDir() / TEXT("Data/Battle");
	TArray<uint8> EnemyBytes, EncounterBytes;
	if (!FFileHelper::LoadFileToArray(EnemyBytes, *(Dir / TEXT("enemies.json")))
		|| !FFileHelper::LoadFileToArray(EncounterBytes, *(Dir / TEXT("encounters.json"))))
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Encounters: Data/Battle not found under %s; every fight is a Turns fight."), *Dir);
		return;
	}
	std::string Error;
	if (!ftcore::importEnemyRoster(FT::BytesAsText(EnemyBytes), Roster, &Error)
		|| !ftcore::importEncounterTable(FT::BytesAsText(EncounterBytes), Roster, Encounters, &Error))
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Encounters: Data/Battle refused; every fight is a Turns fight: %s"), *FT::ToFString(Error).TrimEnd());
		return;
	}
	int32 Kinds[ftcore::kCombatKinds] = {};
	for (const ftcore::EncounterEntry& E : Encounters.entries)
	{
		++Kinds[static_cast<int32>(E.combat)];
	}
	UE_LOG(LogForgottenThird, Log, TEXT("Encounters: %d listed (%d turns, %d arena, %d beat); a fight with no row: %s%s%s."),
		static_cast<int32>(Encounters.entries.size()), Kinds[static_cast<int32>(ftcore::CombatKind::Rhythm)],
		Kinds[static_cast<int32>(ftcore::CombatKind::Arena)], Kinds[static_cast<int32>(ftcore::CombatKind::Beat)],
		Encounters.fallbackTagged ? *FT::ToFString(ftcore::combatKindName(Encounters.fallbackCombat)) : TEXT("refused (no default combat)"),
		Encounters.fallbackStage.empty() ? TEXT("") : TEXT(", default stage "), *FT::ToFString(Encounters.fallbackStage));
}

bool UFTGameInstance::ReloadStory()
{
	UFTStorySubsystem* Story = GetSubsystem<UFTStorySubsystem>();
	if (!Story)
	{
		return false;
	}

	FString Error;
	TArray<FString> Warnings;
	const bool bOk = Story->LoadStory(StoryDir, Error, Warnings);
	if (UFTStoryStateSubsystem* State = GetSubsystem<UFTStoryStateSubsystem>(); State && bOk)
	{
		State->LoadRegistry(StoryDir); // the facts the story writes come from the same folder (a failed load keeps both)
	}
	for (const FString& Warning : Warnings)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Story: %s"), *Warning);
	}
	if (bOk)
	{
		UE_LOG(LogForgottenThird, Log, TEXT("Story loaded from %s"), *StoryDir);
	}
	else
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Story not loaded from %s: %s"), *StoryDir, *Error);
	}
	return bOk;
}
