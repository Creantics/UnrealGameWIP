#include "FTAudioSubsystem.h"

#include "Components/AudioComponent.h"
#include "ForgottenThird.h"
#include "Engine/World.h"
#include "FTGameMode.h"
#include "FTMapLinkSubsystem.h"
#include "FTSettingsSubsystem.h"
#include "FTText.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundWave.h"

namespace
{
bool IsSilenceCue(const FString& CueId)
{
	return CueId.EndsWith(TEXT("-NONE"));
}
} // namespace

void UFTAudioSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UFTSettingsSubsystem>();
	UFTStorySubsystem* Story = Collection.InitializeDependency<UFTStorySubsystem>();

	FString Error;
	bManifestLoaded = LoadCueTable(Cues, Error);
	if (bManifestLoaded)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("Audio: %d cues in the manifest."), static_cast<int32>(Cues.cues.size()));
	}
	else
	{
		// Music is optional for every screen: report it and carry on silent.
		UE_LOG(LogForgottenThird, Display, TEXT("Audio: no cue manifest (%s); the story plays silent."), *Error);
	}
	if (Story)
	{
		Story->OnCue.AddDynamic(this, &UFTAudioSubsystem::HandleStoryCue);
		Story->OnBeatChanged.AddDynamic(this, &UFTAudioSubsystem::HandleBeat);
	}
}

void UFTAudioSubsystem::Deinitialize()
{
	if (UFTStorySubsystem* Story = GetGameInstance()->GetSubsystem<UFTStorySubsystem>())
	{
		Story->OnCue.RemoveDynamic(this, &UFTAudioSubsystem::HandleStoryCue);
		Story->OnBeatChanged.RemoveDynamic(this, &UFTAudioSubsystem::HandleBeat);
	}
	StopVoice();
	StopMusic(0.f);
	for (const TPair<FString, TObjectPtr<UAudioComponent>>& Pair : Ambience)
	{
		if (Pair.Value)
		{
			Pair.Value->Stop();
		}
	}
	Ambience.Reset();
	Super::Deinitialize();
}

bool UFTAudioSubsystem::LoadCueTable(ftcore::AudioCueTable& Out, FString& OutError)
{
	const FString Path = FPaths::ProjectDir() / TEXT("Data/Audio/cues.json");
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *Path, FILEREAD_Silent))
	{
		OutError = FString::Printf(TEXT("can't read %s"), *Path);
		return false;
	}
	std::string Error;
	if (!ftcore::importAudioCues(FT::BytesAsText(Bytes), Out, &Error))
	{
		OutError = FT::ToFString(Error).TrimEnd();
		return false;
	}
	return true;
}

FString UFTAudioSubsystem::AssetFolderFor(const ftcore::AudioCue& Cue)
{
	return FString(TEXT("/Game/Audio/")) + ANSI_TO_TCHAR(ftcore::audioBusFolder(Cue.bus));
}

FString UFTAudioSubsystem::AssetPathFor(const ftcore::AudioCue& Cue)
{
	const FString Id = FT::ToFString(Cue.id);
	return AssetFolderFor(Cue) / Id + TEXT(".") + Id;
}

FString UFTAudioSubsystem::VoiceAssetPath(const FString& LineId)
{
	return FString(TEXT("/Game/Voice/")) + LineId + TEXT(".") + LineId;
}

FString UFTAudioSubsystem::VoiceTrackFile(const FString& LineId)
{
	const FString Path = FPaths::ProjectDir() / TEXT("Data/Voice") / LineId + TEXT(".nface");
	return FPaths::FileExists(Path) ? Path : FString();
}

bool UFTAudioSubsystem::IsVoicePlaying() const
{
	return Voice && Voice->IsPlaying();
}

void UFTAudioSubsystem::HandleBeat(EFTStoryState State)
{
	StopVoice();
	if (State != EFTStoryState::Line)
	{
		return;
	}
	const UFTStorySubsystem* Story = GetGameInstance()->GetSubsystem<UFTStorySubsystem>();
	const FString LineId = Story ? Story->GetLineId() : FString();
	if (LineId.IsEmpty())
	{
		return;
	}
	USoundBase* Sound = LoadObject<USoundBase>(nullptr, *VoiceAssetPath(LineId), nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!Sound)
	{
		UE_LOG(LogForgottenThird, Verbose, TEXT("Audio: line %s: no voice"), *LineId);
		if (!bLoggedNoVoice)
		{
			bLoggedNoVoice = true;
			UE_LOG(LogForgottenThird, Display, TEXT("Audio: line %s has no imported voice; lines without one show text only."), *LineId);
		}
		return;
	}
	float Volume = 1.f;
	if (const UFTSettingsSubsystem* Settings = GetGameInstance()->GetSubsystem<UFTSettingsSubsystem>())
	{
		Volume = Settings->Get().master * Settings->Get().voice;
	}
	// A line belongs to its beat: it doesn't persist across a map change.
	Voice = UGameplayStatics::CreateSound2D(GetGameInstance(), Sound, Volume, 1.f, 0.f, nullptr, false, true);
	if (Voice)
	{
		Voice->Play();
	}
	VoiceLineId = LineId;
	UE_LOG(LogForgottenThird, Verbose, TEXT("Audio: line %s: voice %.2f s"), *LineId, Sound->GetDuration());
	OnVoiceLine.Broadcast(LineId, Sound->GetDuration());
}

void UFTAudioSubsystem::StopVoice()
{
	if (Voice)
	{
		Voice->Stop();
	}
	Voice = nullptr;
	if (!VoiceLineId.IsEmpty())
	{
		VoiceLineId.Reset();
		OnVoiceStopped.Broadcast();
	}
}

void UFTAudioSubsystem::HandleStoryCue(const FString& CueId, const FString& Kind, EFTCueAction Action)
{
	if (IsSilenceCue(CueId))
	{
		bStorySilenced = true; // the story's silence holds the moment as its music would
	}
	HandleCue(CueId, Action);
}

void UFTAudioSubsystem::HandleCue(const FString& CueId, EFTCueAction Action)
{
	if (IsSilenceCue(CueId))
	{
		StopMusic(CurrentMusicFadeOut);
		return;
	}
	const ftcore::AudioCue* Cue = Cues.find(FT::ToUtf8(CueId));
	if (!Cue)
	{
		LogOnce(CueId, TEXT("isn't in Data/Audio/cues.json"));
		return;
	}

	const bool bHeld = Cue->playback == ftcore::CuePlayback::Loop;
	if (Action == EFTCueAction::Stop)
	{
		if (!bHeld)
		{
			return;
		}
		if (Cue->bus == ftcore::AudioBus::Music)
		{
			if (CurrentMusicId == CueId)
			{
				StopMusic(Cue->fadeOutSeconds);
			}
		}
		else if (TObjectPtr<UAudioComponent>* Held = Ambience.Find(CueId))
		{
			if (*Held)
			{
				(*Held)->bAutoDestroy = true;
				(*Held)->FadeOut(Cue->fadeOutSeconds, 0.f);
			}
			Ambience.Remove(CueId);
		}
		return;
	}

	if (bHeld && Cue->bus == ftcore::AudioBus::Music)
	{
		if (CurrentMusicId == CueId)
		{
			return; // already playing
		}
		if (CurrentMusicId.StartsWith(TEXT("MUS-PH-"), ESearchCase::CaseSensitive) && !FindSound(*Cue))
		{
			// A story cue with no imported sound yet: the placeholder plays on rather than going quiet with nothing to bring it back.
			UE_LOG(LogForgottenThird, Display, TEXT("Music: the story's %s has no sound yet; the placeholder %s plays on."), *CueId, *CurrentMusicId);
			return;
		}
		StopMusic(CurrentMusicFadeOut);
		CurrentMusicId = CueId;
		CurrentMusicFadeOut = Cue->fadeOutSeconds;
		if (USoundBase* Sound = FindSound(*Cue))
		{
			Music = Spawn(*Cue, Sound, false);
			if (Music && DuckGain < 1.f)
			{
				Music->SetVolumeMultiplier(VolumeFor(*Cue) * DuckGain); // starts ducked under a line already shown
			}
		}
		MusicLoop = ftcore::loopRegionFor(*Cue);
		MusicCursor = -1.0;
		if (Music)
		{
			Music->OnAudioPlaybackPercentNative.AddUObject(this, &UFTAudioSubsystem::HandleMusicPercent);
		}
		return;
	}
	if (bHeld)
	{
		if (Ambience.Contains(CueId))
		{
			return;
		}
		USoundBase* Sound = FindSound(*Cue);
		UAudioComponent* Component = Sound ? Spawn(*Cue, Sound, false) : nullptr;
		Ambience.Add(CueId, Component);
		return;
	}
	if (USoundBase* Sound = FindSound(*Cue))
	{
		Spawn(*Cue, Sound, true);
	}
}

USoundBase* UFTAudioSubsystem::FindSound(const ftcore::AudioCue& Cue)
{
	const FString Id = FT::ToFString(Cue.id);
	if (const TObjectPtr<USoundBase>* Found = Sounds.Find(Id))
	{
		return *Found;
	}
	USoundBase* Sound = LoadObject<USoundBase>(nullptr, *AssetPathFor(Cue), nullptr, LOAD_NoWarn | LOAD_Quiet);
	Sounds.Add(Id, Sound); // a miss is cached too, so it's looked up once
	if (!Sound)
	{
		LogOnce(Id, TEXT("has no imported sound yet"));
	}
	return Sound;
}

float UFTAudioSubsystem::VolumeFor(const ftcore::AudioCue& Cue) const
{
	float Bus = 1.f, Master = 1.f;
	if (const UFTSettingsSubsystem* Settings = GetGameInstance()->GetSubsystem<UFTSettingsSubsystem>())
	{
		const ftcore::Settings& S = Settings->Get();
		Master = S.master;
		switch (Cue.bus)
		{
		case ftcore::AudioBus::Music: Bus = S.music; break;
		case ftcore::AudioBus::Voice: Bus = S.voice; break;
		default: Bus = S.sfx; break;
		}
	}
	return Master * Bus * FMath::Pow(10.f, Cue.gainDb / 20.f);
}

UAudioComponent* UFTAudioSubsystem::Spawn(const ftcore::AudioCue& Cue, USoundBase* Sound, bool bAutoDestroy)
{
	// Persist across level transitions: the story, battle and field screens are separate maps.
	UAudioComponent* Component = UGameplayStatics::CreateSound2D(GetGameInstance(), Sound, VolumeFor(Cue), 1.f, 0.f,
		nullptr, true, bAutoDestroy);
	if (!Component)
	{
		return nullptr; // no audio device (-nosound)
	}
	// From the top: offset is the lead-in before beat 0, for the beat grid, not a start time.
	if (Cue.fadeInSeconds > 0.f)
	{
		Component->FadeIn(Cue.fadeInSeconds, 1.f);
	}
	else
	{
		Component->Play();
	}
	return Component;
}

void UFTAudioSubsystem::StopMusic(float FadeSeconds)
{
	if (Music)
	{
		Music->OnAudioPlaybackPercentNative.RemoveAll(this);
		Music->bAutoDestroy = true;
		if (FadeSeconds > 0.f)
		{
			Music->FadeOut(FadeSeconds, 0.f);
		}
		else
		{
			Music->Stop();
		}
	}
	Music = nullptr;
	CurrentMusicId.Reset();
	CurrentMusicFadeOut = 0.f;
	MusicLoop = ftcore::LoopRegion();
	MusicCursor = -1.0;
}

void UFTAudioSubsystem::SetGamePaused(bool bPaused)
{
	if (Music)
	{
		Music->SetPaused(bPaused);
	}
	if (Voice)
	{
		Voice->SetPaused(bPaused);
	}
	for (const TPair<FString, TObjectPtr<UAudioComponent>>& Pair : Ambience)
	{
		if (Pair.Value)
		{
			Pair.Value->SetPaused(bPaused);
		}
	}
}

const ftcore::AudioCue* UFTAudioSubsystem::GetMusicCue() const
{
	return Music && !CurrentMusicId.IsEmpty() ? Cues.find(FT::ToUtf8(CurrentMusicId)) : nullptr;
}

void UFTAudioSubsystem::HandleMusicPercent(const UAudioComponent* /*Audio*/, const USoundWave* Wave, const float Percent)
{
	if (Wave)
	{
		MusicCursor = static_cast<double>(Percent) * static_cast<double>(Wave->Duration);
	}
}

void UFTAudioSubsystem::TickMusicLoop()
{
	if (!Music || MusicCursor < 0.0 || !ftcore::loopShouldRestart(MusicLoop, MusicCursor, 0.0))
	{
		return;
	}
	// The cursor is checked once a frame, so the jump lands up to a frame late; landing as far past
	// loopStart as the cursor ran past loopEnd keeps the beat phase.
	Music->Play(ftcore::loopRestartPosition(MusicLoop, MusicCursor));
	MusicCursor = -1.0;
}

void UFTAudioSubsystem::LogOnce(const FString& CueId, const TCHAR* Why)
{
	bool bAlready = false;
	Logged.Add(CueId, &bAlready);
	if (!bAlready)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("Audio: cue %s %s; silent."), *CueId, Why);
	}
}

void UFTAudioSubsystem::Tick(float DeltaTime)
{
	TickMusicLoop();
	TickPlaceholder(DeltaTime);
	const UFTSettingsSubsystem* Settings = GetGameInstance()->GetSubsystem<UFTSettingsSubsystem>();
	if (!Settings || Settings->GetRevision() == SettingsRevision)
	{
		return;
	}
	SettingsRevision = Settings->GetRevision();
	// Held sounds follow the sliders; one-shots are short and keep the volume they started with.
	if (Music)
	{
		if (const ftcore::AudioCue* Cue = Cues.find(FT::ToUtf8(CurrentMusicId)))
		{
			Music->SetVolumeMultiplier(VolumeFor(*Cue) * DuckGain);
		}
	}
	if (Voice)
	{
		Voice->SetVolumeMultiplier(Settings->Get().master * Settings->Get().voice);
	}
	for (const TPair<FString, TObjectPtr<UAudioComponent>>& Pair : Ambience)
	{
		const ftcore::AudioCue* Cue = Cues.find(FT::ToUtf8(Pair.Key));
		if (Pair.Value && Cue)
		{
			Pair.Value->SetVolumeMultiplier(VolumeFor(*Cue));
		}
	}
}

TStatId UFTAudioSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UFTAudioSubsystem, STATGROUP_Tickables);
}

ETickableTickType UFTAudioSubsystem::GetTickableTickType() const
{
	return IsTemplate() ? ETickableTickType::Never : ETickableTickType::Always;
}

UFTAudioSubsystem* UFTAudioSubsystem::Of(const UWorld* World)
{
	const UGameInstance* GI = World ? World->GetGameInstance() : nullptr;
	return GI ? GI->GetSubsystem<UFTAudioSubsystem>() : nullptr;
}

void UFTAudioSubsystem::SetFightMoment(const UWorld* World, bool bFight)
{
	FightWorld = bFight ? World : nullptr;
}

void UFTAudioSubsystem::TickPlaceholder(float DeltaTime)
{
	const UGameInstance* GI = GetGameInstance();
	const UWorld* World = GI ? GI->GetWorld() : nullptr;
	if (!World || !bManifestLoaded)
	{
		return;
	}
	// The world's place in worlds.json, read once per map (the links' map table knows the grey maps and the stations).
	if (MomentWorld.Get() != World)
	{
		MomentWorld = World;
		MomentWorldIndex = -1;
		if (UFTMapLinkSubsystem* Links = GI->GetSubsystem<UFTMapLinkSubsystem>())
		{
			MomentWorldIndex = Links->WorldIndexOfCurrentMap();
		}
	}
	ftcore::MusicMoment Moment;
	const AFTGameMode* Mode = Cast<AFTGameMode>(World->GetAuthGameMode());
	Moment.menu = Mode && Mode->IsTitleShown();
	Moment.fight = FightWorld.IsValid() && FightWorld.Get() == World;
	Moment.world = MomentWorldIndex;
	// Only story music that sounds holds the moment: a story cue with no imported sound leaves the placeholder in.
	Moment.storyMusic = Music && Music->IsPlaying() && !CurrentMusicId.IsEmpty() && !CurrentMusicId.StartsWith(TEXT("MUS-PH-"), ESearchCase::CaseSensitive);
	Moment.storySilenced = bStorySilenced;
	bStorySilenced = false;
	const ftcore::MusicChoice Pick = ftcore::pickPlaceholderMusic(Moment);
	const bool bStarts = Placeholder.update(Moment);
	if (Pick.pick != ftcore::MusicPick::None && !(Pick == LastPick))
	{
		LastPick = Pick;
		if (!bStarts)
		{
			// A new moment the story's music or silence holds: said, so every moment change has a line.
			UE_LOG(LogForgottenThird, Display, TEXT("Music: %hs's moment held by the story's %s."), ftcore::placeholderMusicId(Pick),
				CurrentMusicId.IsEmpty() ? TEXT("silence") : *CurrentMusicId);
		}
	}
	if (bStarts)
	{
		const char* Id = ftcore::placeholderMusicId(Placeholder.current());
		const ftcore::MusicChoice Now = Placeholder.current();
		const FString For = Now.pick == ftcore::MusicPick::Menu ? FString(TEXT("the menus"))
			: Now.pick == ftcore::MusicPick::Fight ? FString(TEXT("a fight"))
			: FString::Printf(TEXT("world %d"), Now.world + 1);
		UE_LOG(LogForgottenThird, Display, TEXT("Music: placeholder %hs for %s (was %s)."), Id, *For,
			CurrentMusicId.IsEmpty() ? TEXT("none") : *CurrentMusicId);
		HandleCue(FString(ANSI_TO_TCHAR(Id)), EFTCueAction::Play);
	}

	// The duck: down under a shown line or choice, back up after.
	const UFTStorySubsystem* Story = GI->GetSubsystem<UFTStorySubsystem>();
	const bool bDialogue = Story && (Story->GetState() == EFTStoryState::Line || Story->GetState() == EFTStoryState::Choice);
	const float Gain = Duck.update(bDialogue, DeltaTime);
	if (Duck.down() && !bDuckLoggedDown)
	{
		bDuckLoggedDown = true;
		UE_LOG(LogForgottenThird, Display, TEXT("Music: ducked %.0f dB under the line (%s)."), ftcore::MusicDuck::kDuckDb,
			CurrentMusicId.IsEmpty() ? TEXT("no music") : *CurrentMusicId);
	}
	else if (Duck.up() && bDuckLoggedDown)
	{
		bDuckLoggedDown = false;
		UE_LOG(LogForgottenThird, Display, TEXT("Music: back up after the line (%s)."), CurrentMusicId.IsEmpty() ? TEXT("no music") : *CurrentMusicId);
	}
	if (Gain != DuckGain)
	{
		DuckGain = Gain;
		if (Music)
		{
			if (const ftcore::AudioCue* Cue = GetMusicCue())
			{
				Music->SetVolumeMultiplier(VolumeFor(*Cue) * DuckGain);
			}
		}
	}
}