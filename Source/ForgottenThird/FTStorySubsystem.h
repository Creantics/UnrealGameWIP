#pragma once

// The story for one game instance: a StoryDatabase loaded from the story JSON (story.json plus
// scenes/<id>.json) and the StoryRunner that walks it. All story rules live in Core (ftcore); this
// only loads files, converts text to FString and turns the runner's state changes into events.
//
// Cue events are queued while the runner moves and broadcast after it, so a handler may call
// Advance / Choose itself. OnBeatChanged / OnSceneChanged fire once per new beat / scene.

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Tickable.h"

#include "ftcore/ArenaRewards.h"
#include "ftcore/Backlog.h"
#include "ftcore/PauseMenu.h"
#include "ftcore/Seen.h"
#include "ftcore/Settings.h"
#include "ftcore/ShopPlaces.h"
#include "ftcore/StoryDatabase.h"
#include "ftcore/StoryFaces.h"
#include "ftcore/StoryRunner.h"
#include "ftcore/StorySave.h"

#include "FTStorySubsystem.generated.h"

UENUM(BlueprintType)
enum class EFTStoryState : uint8
{
	Idle,
	Line,
	Direction,
	Choice,
	Hold,
	Gameplay,
	Finished
};

UENUM(BlueprintType)
enum class EFTCueAction : uint8
{
	Play,
	Stop,
	Stinger
};

UENUM(BlueprintType)
enum class EFTFlagKind : uint8
{
	Bool,
	Int,
	String
};

USTRUCT(BlueprintType)
struct FFTStoryFlagSave
{
	GENERATED_BODY()

	UPROPERTY(SaveGame, BlueprintReadWrite, Category = "Story")
	FString Id;
	UPROPERTY(SaveGame, BlueprintReadWrite, Category = "Story")
	EFTFlagKind Kind = EFTFlagKind::Bool;
	// Bool: 0 / 1. Int: the value.
	UPROPERTY(SaveGame, BlueprintReadWrite, Category = "Story")
	int64 Number = 0;
	// String: the value's text.
	UPROPERTY(SaveGame, BlueprintReadWrite, Category = "Story")
	FString Text;
};

// Story progress for a SaveGame: the cursor and every flag that differs from its default.
USTRUCT(BlueprintType)
struct FFTStorySave
{
	GENERATED_BODY()

	UPROPERTY(SaveGame, BlueprintReadWrite, Category = "Story")
	FString Scene;
	UPROPERTY(SaveGame, BlueprintReadWrite, Category = "Story")
	int32 Beat = 0;
	UPROPERTY(SaveGame, BlueprintReadWrite, Category = "Story")
	TArray<FFTStoryFlagSave> Flags;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FFTStoryCueEvent, const FString&, CueId, const FString&, Kind, EFTCueAction, Action);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FFTStoryStateEvent, EFTStoryState, State);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FFTStorySceneEvent, const FString&, SceneId);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FFTStoryFinishedEvent);

UCLASS()
class FORGOTTENTHIRD_API UFTStorySubsystem : public UGameInstanceSubsystem, public FTickableGameObject
{
	GENERATED_BODY()

public:
	UFTStorySubsystem();
	virtual ~UFTStorySubsystem() override;

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// ---- loading ----

	// Loads story.json and every scenes/<id>.json it lists from Dir (relative paths are relative to
	// the project folder). On failure the previous story stays loaded and OutError says why.
	UFUNCTION(BlueprintCallable, Category = "Story")
	bool LoadStory(const FString& Dir, FString& OutError, TArray<FString>& OutWarnings);
	UFUNCTION(BlueprintPure, Category = "Story")
	bool IsLoaded() const { return bLoaded; }

	// ---- moving ----

	// Resets the flags and starts at SceneId (empty: the story's start scene).
	UFUNCTION(BlueprintCallable, Category = "Story")
	bool StartStory(const FString& SceneId);

	// The optional fights beaten (ids joined by commas, ftcore::optionalMarkBeaten): kept in the save beside the
	// story, emptied by StartStory.
	const FString& GetOptionalBeaten() const { return OptionalBeaten; }
	void SetOptionalBeaten(const FString& List) { OptionalBeaten = List; }
	UFUNCTION(BlueprintCallable, Category = "Story")
	bool Advance();
	UFUNCTION(BlueprintCallable, Category = "Story")
	bool Choose(int32 Option);
	// Gameplay beat done: continue the story.
	UFUNCTION(BlueprintCallable, Category = "Story")
	bool ResumeAfterGameplay();
	// Gameplay beat done with a result: the beat's `sets` flag takes Value, then the story continues. False (the
	// beat stays) when the beat names no flag or not on a gameplay beat (StoryRunner::resume(FlagValue)).
	UFUNCTION(BlueprintCallable, Category = "Story")
	bool ResumeAfterGameplayWithValue(int32 Value);
	// Back to the current scene's first beat, its flags and the story state as the scene began (a retry).
	UFUNCTION(BlueprintCallable, Category = "Story")
	bool RestartCurrentScene();
	UFUNCTION(BlueprintCallable, Category = "Story")
	void SkipHold();
	UFUNCTION(BlueprintCallable, Category = "Story")
	void StopStory();

	// Run-wide debug tallies (the game instance's life, across map visits): the faces of voiced lines
	// (the story director logs the "Story: FACES" line) and the -StoryShot stills taken.
	ftcore::FaceLineTally FaceTally;
	int32 StoryShotsTaken = 0;
	TSet<FString> StoryShotFiles;

	// ---- current beat ----

	UFUNCTION(BlueprintPure, Category = "Story")
	EFTStoryState GetState() const;
	UFUNCTION(BlueprintPure, Category = "Story")
	FString GetSceneId() const;
	// True while ApplySave reports the loaded scene (its scene event is a load, not a move).
	bool IsApplyingSave() const { return bApplyingSave; }
	UFUNCTION(BlueprintPure, Category = "Story")
	int32 GetBeatIndex() const;
	UFUNCTION(BlueprintPure, Category = "Story")
	FString GetText() const;
	// Localisation key of GetText() (empty when none).
	UFUNCTION(BlueprintPure, Category = "Story")
	FString GetTextKey() const;
	UFUNCTION(BlueprintPure, Category = "Story")
	FString GetSpeaker() const;
	// Delivery tag of a line.
	UFUNCTION(BlueprintPure, Category = "Story")
	FString GetDirection() const;
	// VO line id (matches the voice file name).
	UFUNCTION(BlueprintPure, Category = "Story")
	FString GetLineId() const;
	UFUNCTION(BlueprintPure, Category = "Story")
	int32 GetOptionCount() const;
	UFUNCTION(BlueprintPure, Category = "Story")
	FString GetOptionText(int32 Option) const;
	UFUNCTION(BlueprintPure, Category = "Story")
	FString GetOptionTextKey(int32 Option) const;
	UFUNCTION(BlueprintPure, Category = "Story")
	bool IsOptionSelectable(int32 Option) const;
	// The option autoplay takes (-1 when not on a choice).
	UFUNCTION(BlueprintPure, Category = "Story")
	int32 GetDefaultOption() const;
	UFUNCTION(BlueprintPure, Category = "Story")
	float GetHoldRemaining() const;
	// Gameplay kind as written in the script (CMB, ENG, PLAY, MINI, ...).
	UFUNCTION(BlueprintPure, Category = "Story")
	FString GetGameplayKind() const;
	UFUNCTION(BlueprintPure, Category = "Story")
	FString GetGameplayParam(const FString& Key) const;

	// ---- flags ----

	// "true" / "false", an integer, or a string value; empty when the flag is unknown.
	UFUNCTION(BlueprintPure, Category = "Story")
	FString GetFlag(const FString& Id) const;
	// Value as GetFlag writes it. False when the flag or the value is unknown.
	UFUNCTION(BlueprintCallable, Category = "Story")
	bool SetFlag(const FString& Id, const FString& Value);
	// Mirrors the settings' assist options onto the script's F_SYS_OPT_* flags
	// (ftcore::settingsOptionFlags). Flags the script doesn't declare are skipped. Called after
	// StartStory and ApplySave, and by the settings subsystem when a setting changes.
	void ApplyOptionFlags(const ftcore::Settings& Settings);

	// ---- saves ----

	// False when the story isn't on a scene.
	UFUNCTION(BlueprintCallable, Category = "Story")
	bool CaptureSave(FFTStorySave& OutSave) const;
	// False when the saved scene no longer exists (the story is then stopped). OutSkippedFlags
	// lists saved flags the script no longer has.
	UFUNCTION(BlueprintCallable, Category = "Story")
	bool ApplySave(const FFTStorySave& Save, TArray<FString>& OutSkippedFlags);

	// ---- the save slots ----
	// Four slots, each a UFTStorySaveGame under user index 0 (Saved/SaveGames/SlotN.sav; ftcore::saveSlotName). Slot 0
	// ("Slot0") is the autosave: the story is saved there at every scene start (HandleSceneChanged), except in headless
	// runs (IsHeadlessRun) so an autoplay check never overwrites a player's save; the title's Continue reads it. Slots 1
	// to 3 are the player's: the pause menu's Save writes one (SaveToSlot), its Load reads any of the four.

	static const TCHAR* GetSlotName() { return TEXT("Slot0"); }
	// "Slot0".."Slot3"; empty outside 0..3.
	static FString GetSlotNameOf(int32 Slot);
	// True when a command-line flag asks for an unattended run: -StoryAutoPlay, -StoryAutoPlayFast,
	// -StoryAutoPlayHandoff, -AlphaAutoPlay, -StoryScene=, -StoryStateCheck or -ArenaStoryProbe.
	static bool IsHeadlessRun();

	// Writes the story's current progress to the slot. False when the story isn't on a scene or
	// the write failed.
	UFUNCTION(BlueprintCallable, Category = "Story")
	bool Autosave() { return WriteSlot(0); }
	// The same into manual slot 1..3 (false outside them). Its NPC block, while the NPC tables aren't loaded, is the
	// running game's (the loaded save's hold, else the autosave's), never what the manual slot held before.
	bool SaveToSlot(int32 Slot) { return Slot >= 1 && Slot < static_cast<int32>(ftcore::kSaveSlotCount) && WriteSlot(Slot); }
	// Reads the autosave (or slot `Slot`) and checks it against the loaded story without applying it. None: Continue
	// (or a Load of it) would work. Logs nothing.
	ftcore::SaveRefusal CheckSlot() const { return CheckSlotAt(0); }
	ftcore::SaveRefusal CheckSlotAt(int32 Slot) const;
	// The title of the scene slot Slot saved at (for the pause menu's slot list). False when it is empty, unreadable or
	// its scene is gone.
	bool PeekSlotScene(int32 Slot, FString& OutTitle) const;
	// Loads the autosave (or slot `Slot`) into the story. On refusal the story is untouched (except SceneMissing from
	// the apply step, which stops it) and the code says why; it is logged by code only.
	ftcore::SaveRefusal LoadSlot() { return LoadSlotAt(0); }
	ftcore::SaveRefusal LoadSlotAt(int32 Slot);

	// ---- reading state (kept here so it outlives the story map's director) ----

	// The lines, directions and choices shown so far, for the backlog overlay. Cleared when the story
	// is loaded, started, loaded from a save and stopped; never saved.
	ftcore::DialogueBacklog& GetBacklog() { return Backlog; }
	const ftcore::DialogueBacklog& GetBacklog() const { return Backlog; }
	// The beats the player has seen (skip only seen lines). Saved with the story slot (StorySave::seen,
	// written by UFTStorySaveGame::CaptureFrom, read back by ApplyTo). A new game keeps it.
	ftcore::SeenLines& GetSeen() { return Seen; }
	const ftcore::SeenLines& GetSeen() const { return Seen; }
	// While paused the runner's hold timer stands still (an overlay is open). Always unpaused by
	// StartStory, ApplySave and StopStory.
	void SetPaused(bool bPause) { bPaused = bPause; }
	bool IsPaused() const { return bPaused; }
	// The story run's moves, scenes and wall-clock seconds for the director's FINISHED line. StartStory and
	// ApplySave start them over; map changes (a hand-off and back) keep them.
	void NoteMove() { ++RunMoves; }
	void NoteScene() { ++RunScenes; }
	int32 GetRunMoves() const { return RunMoves; }
	int32 GetRunScenes() const { return RunScenes; }
	double GetRunSeconds() const { return FPlatformTime::Seconds() - RunStartWall; }
	// New Game keeps the read-state of the run before it: with nothing seen in memory, reads the slot's.
	void AdoptSeenFromSlot();
	// The party's xp and gold (ftcore/Progression.h). StartStory starts them over; the story slot
	// carries them (written by UFTStorySaveGame::CaptureFrom, read back by ApplyTo).
	const ftcore::PartyProgress& GetParty() const { return Party; }
	void SetParty(const ftcore::PartyProgress& InParty) { Party = InParty; }
	int32 GetPartyLevel() const;
	// Adds a won fight's reward and logs it, with the level up if there is one.
	ftcore::AwardResult AwardBattle(const ftcore::Reward& Reward);
	// The Lattice lead's licence (ftcore/LicenceRating.h): its Brief (Count: none chosen) and its xp and spends.
	// StartStory starts it over; the story slot carries it (UFTStorySaveGame).
	const ftcore::LicenceRating& GetLicence() const { return Licence; }
	ftcore::BriefId GetLicenceBrief() const { return LicenceBrief; }
	void SetLicence(ftcore::BriefId Brief, const ftcore::LicenceRating& InLicence)
	{
		LicenceBrief = Brief;
		Licence = InLicence;
	}
	// Pays a won Lattice arena fight's licence xp (ftcore/ArenaRewards.h) and logs it.
	ftcore::LicenceGain AwardLicence(const ftcore::LicenceFight& Fight);
	// One Interact on an open shop screen (ftcore/ShopPlaces.h): buys or sells one with the party's gold and inventory,
	// or leaves. The party changes in memory, as with a fight's pay; the story slot keeps it at the next scene start's
	// autosave.
	ftcore::ShopDeal DealAtShop(ftcore::ShopScreen& Screen, const ftcore::ItemTable& Items, const ftcore::ShopStock& Stock)
	{
		return Screen.deal(Party, Items, Stock);
	}

	// ---- events ----

	UPROPERTY(BlueprintAssignable, Category = "Story")
	FFTStoryCueEvent OnCue;
	// The cursor rests on a new beat (also when a choice is shown again).
	UPROPERTY(BlueprintAssignable, Category = "Story")
	FFTStoryStateEvent OnBeatChanged;
	UPROPERTY(BlueprintAssignable, Category = "Story")
	FFTStorySceneEvent OnSceneChanged;
	UPROPERTY(BlueprintAssignable, Category = "Story")
	FFTStoryFinishedEvent OnFinished;

	// Native access for C++ gameplay code.
	const ftcore::StoryRunner& GetRunner() const { return *Runner; }
	// For UFTStoryStateSubsystem's bridge only (it installs the runner's scene and flag handlers).
	ftcore::StoryRunner& GetRunnerForBridge() { return *Runner; }
	const ftcore::StoryDatabase& GetDatabase() const { return *Database; }

	// FTickableGameObject
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual ETickableTickType GetTickableTickType() const override;

private:
	// Views into the database, which outlives the queue.
	struct FQueuedCue
	{
		std::string_view Id;
		std::string_view Kind;
		ftcore::CueAction Action = ftcore::CueAction::Play;
	};

	static void HandleCue(void* User, const ftcore::CueEvent& Event);
	UFUNCTION()
	void HandleSceneChanged(const FString& SceneId);
	// Writes the story's progress to slot 0..3 (Autosave, SaveToSlot).
	bool WriteSlot(int32 Slot);
	// Broadcasts queued cues and beat / scene changes. Called after every move.
	void Flush();

	TUniquePtr<ftcore::StoryDatabase> Database;
	TUniquePtr<ftcore::StoryRunner> Runner;
	FString OptionalBeaten;
	TArray<FQueuedCue> PendingCues;
	ftcore::DialogueBacklog Backlog;
	ftcore::SeenLines Seen;
	ftcore::PartyProgress Party;
	ftcore::LicenceRating Licence;
	ftcore::BriefId LicenceBrief = ftcore::BriefId::Count;
	bool bPaused = false;
	int32 RunMoves = 0;
	int32 RunScenes = 0;
	double RunStartWall = 0.0;
	uint32 SeenSceneEpoch = 0;
	uint32 SeenBeatEpoch = 0;
	bool bLoaded = false;
	bool bFlushing = false;
	bool bReportedFinished = false;
	bool bAutosave = true;        // off in headless runs
	bool bApplyingSave = false;   // ApplySave in progress: its scene event must not write the slot
};
