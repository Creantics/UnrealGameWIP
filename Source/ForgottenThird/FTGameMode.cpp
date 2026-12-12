#include "FTGameMode.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/CommandLine.h"
#include "Misc/Crc.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "TimerManager.h"

#include "ForgottenThird.h"
#include "FTGameInstance.h"
#include "FTNpcSubsystem.h"
#include "FTPauseSubsystem.h"
#include "FTPawn.h"
#include "FTPlayerController.h"
#include "FTSettingsSubsystem.h"
#include "FTStepHost.h"
#include "FTStoryDirector.h"
#include "FTStoryHUD.h"
#include "FTStorySubsystem.h"
#include "FTTitleHUD.h"

AFTGameMode::AFTGameMode()
{
	DefaultPawnClass = AFTPawn::StaticClass();
	PlayerControllerClass = AFTPlayerController::StaticClass();
	HUDClass = AFTStoryHUD::StaticClass();
}

UFTStorySubsystem* AFTGameMode::GetStory() const
{
	const UGameInstance* GameInstance = GetGameInstance();
	return GameInstance ? GameInstance->GetSubsystem<UFTStorySubsystem>() : nullptr;
}

AFTPlayerController* AFTGameMode::GetPlayer() const
{
	return Cast<AFTPlayerController>(GetWorld()->GetFirstPlayerController());
}

void AFTGameMode::InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)
{
	Super::InitGame(MapName, Options, ErrorMessage);

	// Decided here, before the player controller exists, because the HUD class is read when it spawns.
	bTitle = false;
	bHeadless = UFTStorySubsystem::IsHeadlessRun();
	const UFTStorySubsystem* Story = GetStory();
	if (!bHostsStory || !bStartStoryOnPlay || bHeadless || !Story || !Story->IsLoaded())
	{
		return;
	}
	const UFTGameInstance* GI = Cast<UFTGameInstance>(GetGameInstance());
	const bool bHandoffPending = GI && GI->StoryCarry.bValid;
	const bool bFresh = Story->GetState() == EFTStoryState::Idle && !bHandoffPending;
	if (UGameplayStatics::HasOption(Options, TEXT("Title")) || bFresh)
	{
		bTitle = true;
		HUDClass = AFTTitleHUD::StaticClass();
	}
}

void AFTGameMode::StartPlay()
{
	Super::StartPlay();

	if (RunScreenKindsTest())
	{
		return; // the test owns this map: no title, no story
	}

	if (!bStartStoryOnPlay)
	{
		return;
	}
	UFTStorySubsystem* Story = GetStory();
	if (!Story || !Story->IsLoaded())
	{
		return;
	}
	if (bTitle)
	{
		EnterTitle(*Story);
		return;
	}

	// Not idle: the story is already running (back from a gameplay screen); just show it again.
	if (Story->GetState() == EFTStoryState::Idle)
	{
		FString Scene = StartScene;
		FParse::Value(FCommandLine::Get(), TEXT("StoryScene="), Scene);
		if (FParse::Param(FCommandLine::Get(), TEXT("AlphaAutoPlay")))
		{
			UE_LOG(LogForgottenThird, Log, TEXT("Title: New Game (autoplay)."));
		}
		if (!Story->StartStory(Scene))
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("Story: could not start at '%s'."), *Scene);
			return;
		}
	}
	SpawnDirector();
	WatchForEnd();
}

void AFTGameMode::EndPlay(const EEndPlayReason::Type Reason)
{
	if (UFTStorySubsystem* Story = GetStory())
	{
		Story->OnFinished.RemoveDynamic(this, &AFTGameMode::HandleStoryFinished);
	}
	Super::EndPlay(Reason);
}

// ---- title ----

void AFTGameMode::EnterTitle(UFTStorySubsystem& Story)
{
	// Back to the title from a screen or the end card: nothing of the old run stays.
	if (UFTGameInstance* GI = Cast<UFTGameInstance>(GetGameInstance()))
	{
		GI->StoryCarry = FFTStoryCarry();
	}
	if (Story.GetState() != EFTStoryState::Idle)
	{
		Story.StopStory();
	}

	SaveStatus = Story.CheckSlot();
	Menu = ftcore::TitleMenu();
	Menu.setContinueEnabled(SaveStatus == ftcore::SaveRefusal::None);
	UE_LOG(LogForgottenThird, Log, TEXT("Title: shown, continue %s (%hs)."),
		Menu.continueEnabled() ? TEXT("on") : TEXT("off"), ftcore::saveRefusalName(SaveStatus));

	if (AFTPlayerController* PC = GetPlayer())
	{
		PC->bRouteInputToStory = false;
		PC->EndPauseInput(); // the title has no pause: Start confirms here
		PC->OnMenuStep.AddUniqueDynamic(this, &AFTGameMode::HandleMenuStep);
		PC->OnAdvance.AddUniqueDynamic(this, &AFTGameMode::HandleMenuPress);
		PC->OnConfirm.AddUniqueDynamic(this, &AFTGameMode::HandleMenuPress);
		PC->OnChoose.AddUniqueDynamic(this, &AFTGameMode::HandleMenuChoose);
		PC->BeginMenuInput();
	}

	// The pause menu's Load: the slot it asked for loads on the next tick (the title fully up), the way Continue does.
	if (UFTGameInstance* LoadGI = Cast<UFTGameInstance>(GetGameInstance()); LoadGI && LoadGI->PendingLoadSlot >= 0)
	{
		const int32 LoadSlot = LoadGI->PendingLoadSlot;
		LoadGI->PendingLoadSlot = -1;
		GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this, LoadGI, LoadSlot]()
		{
			UE_LOG(LogForgottenThird, Log, TEXT("Title: load slot %d."), LoadSlot);
			ContinueFrom(LoadSlot);
#if !UE_BUILD_SHIPPING
			if (LoadGI->SaveSlotTestStage == 1)
			{
				LoadGI->SaveSlotTestStage = 2;
				const FString After = SaveSlotState();
				const bool bSame = !bTitle && After == LoadGI->SaveSlotTestBefore;
				UE_LOG(LogForgottenThird, Log, TEXT("SAVESLOT loaded slot %d at %s: %s the save."), LoadSlot, *After,
					bSame ? TEXT("matches") : TEXT("DIFFERS FROM"));
			}
#endif
		}));
	}

#if !UE_BUILD_SHIPPING
	// Test runs: -SaveRunTest=new|continue picks New Game or Continue by itself 3 s after the title first shows, and the
	// game quits 5 s later, logging what NPC memory holds, so a save/load run needs no input (the autosave and the load
	// log their NPC block). -SaveRunThen=new|autosave|slice acts 1 s after the pick: a New Game over the running game
	// (StartStory, as the title's New Game does), an autosave, or the NPC slice's scripted day and then an autosave
	// (-NpcSlice places its three NPCs), so a run can put a New Game or a save inside a held NPC block's window.
	static bool bSaveRunArmed = false;
	FString SaveRunPick;
	if (!bSaveRunArmed && FParse::Value(FCommandLine::Get(), TEXT("SaveRunTest="), SaveRunPick))
	{
		bSaveRunArmed = true;
		if (SaveRunPick != TEXT("new") && SaveRunPick != TEXT("continue"))
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("SAVERUN -SaveRunTest=%s: want new or continue."), *SaveRunPick);
			return;
		}
		FString SaveRunThen;
		FParse::Value(FCommandLine::Get(), TEXT("SaveRunThen="), SaveRunThen);
		if (!SaveRunThen.IsEmpty() && SaveRunThen != TEXT("new") && SaveRunThen != TEXT("autosave") && SaveRunThen != TEXT("slice"))
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("SAVERUN -SaveRunThen=%s: want new, autosave or slice."), *SaveRunThen);
			return;
		}
		const int32 Option = SaveRunPick == TEXT("continue") ? 1 : 0; // the title's items: New Game, Continue, ...
		FTimerHandle PickTimer;
		GetWorldTimerManager().SetTimer(PickTimer, FTimerDelegate::CreateWeakLambda(this, [this, Option, SaveRunThen]()
		{
			UE_LOG(LogForgottenThird, Log, TEXT("SAVERUN pick %s."), Option == 1 ? TEXT("Continue") : TEXT("New Game"));
			HandleMenuChoose(Option);
			if (SaveRunThen.IsEmpty())
			{
				return;
			}
			FTimerHandle ThenTimer;
			GetWorldTimerManager().SetTimer(ThenTimer, FTimerDelegate::CreateWeakLambda(this, [this, SaveRunThen]()
			{
				UFTStorySubsystem* RunStory = GetStory(); // not Story: EnterTitle's parameter (shadowing is an error)
				if (!RunStory)
				{
					return;
				}
				if (bTitle)
				{
					// The pick didn't leave the title (no save to continue, say): the run proves nothing.
					UE_LOG(LogForgottenThird, Warning, TEXT("SAVERUN then %s skipped: still on the title."), *SaveRunThen);
					return;
				}
				UE_LOG(LogForgottenThird, Log, TEXT("SAVERUN then %s."), *SaveRunThen);
				if (SaveRunThen == TEXT("new"))
				{
					if (!RunStory->StartStory(StartScene))
					{
						UE_LOG(LogForgottenThird, Warning, TEXT("SAVERUN then new: could not start at '%s'."), *StartScene);
					}
					return;
				}
				if (SaveRunThen == TEXT("slice"))
				{
					UFTNpcWorldSubsystem* Slice = GetWorld() ? GetWorld()->GetSubsystem<UFTNpcWorldSubsystem>() : nullptr;
					if (!Slice)
					{
						UE_LOG(LogForgottenThird, Warning, TEXT("SAVERUN then slice: no NPC slice here (-NpcSlice)."));
						return;
					}
					Slice->RunSliceTest();
				}
				RunStory->Autosave();
			}), 1.f, false);
		}), 3.f, false);
		// -SaveSlotTest (row 2.10): 2 s into the story it saves to slot 2 through the pause menu's Save and logs the state and
		// whether the autosave file was left alone, moves the party's gold on by 7, and 1 s later loads slot 2 through the
		// pause menu's Load (the title's Continue path); the title then logs the loaded state against the saved one. Give it
		// -SaveRunQuitAt=20 or so.
		if (FParse::Param(FCommandLine::Get(), TEXT("SaveSlotTest")))
		{
			FTimerHandle SlotTimer;
			GetWorldTimerManager().SetTimer(SlotTimer, FTimerDelegate::CreateWeakLambda(this, [this]()
			{
				UFTGameInstance* TestGI = Cast<UFTGameInstance>(GetGameInstance());
				UFTPauseSubsystem* Pause = TestGI ? TestGI->GetSubsystem<UFTPauseSubsystem>() : nullptr;
				UFTStorySubsystem* TestStory = GetStory();
				if (!Pause || !TestStory || bTitle)
				{
					UE_LOG(LogForgottenThird, Warning, TEXT("SAVESLOT skipped: not in the story."));
					return;
				}
				const FString AutoPath = FPaths::ProjectSavedDir() / TEXT("SaveGames") / FString(UFTStorySubsystem::GetSlotName()) + TEXT(".sav");
				const FDateTime AutoStamp = IFileManager::Get().GetTimeStamp(*AutoPath);
				const int64 AutoSize = IFileManager::Get().FileSize(*AutoPath);
				const FString Before = SaveSlotState();
				// The save goes through the open pause menu (row 2.15's pause line, "Pause: opened."), which shuts again after it.
				const bool bMenu = Pause->Open(GetWorld());
				const bool bSaved = Pause->SaveTo(2);
				if (bMenu)
				{
					Pause->Close();
				}
				UE_LOG(LogForgottenThird, Log, TEXT("SAVESLOT the pause menu %s for the save."), bMenu ? TEXT("opened and shut") : TEXT("did NOT open"));
				const bool bAutoSame = IFileManager::Get().GetTimeStamp(*AutoPath) == AutoStamp && IFileManager::Get().FileSize(*AutoPath) == AutoSize;
				UE_LOG(LogForgottenThird, Log, TEXT("SAVESLOT saved to slot 2: %s at %s; the autosave %s."), bSaved ? TEXT("ok") : TEXT("FAILED"),
					*Before, bAutoSame ? TEXT("untouched") : TEXT("WRITTEN"));
				TestGI->SaveSlotTestBefore = Before;
				TestGI->SaveSlotTestStage = 1;
				ftcore::PartyProgress Moved = TestStory->GetParty();
				Moved.gold += 7;
				TestStory->SetParty(Moved);
				UE_LOG(LogForgottenThird, Log, TEXT("SAVESLOT moved on to %s (the test's +7 gold)."), *SaveSlotState());
				FTimerHandle LoadTimer;
				GetWorldTimerManager().SetTimer(LoadTimer, FTimerDelegate::CreateWeakLambda(Pause, [Pause]()
				{
					if (!Pause->LoadFrom(2))
					{
						UE_LOG(LogForgottenThird, Warning, TEXT("SAVESLOT load of slot 2 refused."));
					}
				}), 1.f, false);
			}), 5.f, false);
		}
		// -SaveRunQuitAt=<s> (above 0) moves the quit later, so a run can play on past the pick; without it the quit stays at 8 s.
		float QuitAfter = 8.f;
		float QuitAt = 0.f;
		if (FParse::Value(FCommandLine::Get(), TEXT("SaveRunQuitAt="), QuitAt) && QuitAt > 0.f)
		{
			QuitAfter = QuitAt;
			UE_LOG(LogForgottenThird, Log, TEXT("SAVERUN quit at %.0f s."), QuitAfter);
		}
		if (UGameInstance* GI = GetGameInstance())
		{
			FTimerHandle QuitTimer;
			GI->GetTimerManager().SetTimer(QuitTimer, FTimerDelegate::CreateWeakLambda(GI, [GI]()
			{
				const UFTNpcSubsystem* Npcs = GI->GetSubsystem<UFTNpcSubsystem>();
				const bool bReady = Npcs && Npcs->IsReady();
				const FString Captured = bReady ? Npcs->CaptureSaveJson() : FString();
				UE_LOG(LogForgottenThird, Log, TEXT("SAVERUN quit: NPC memory %s, captures %d chars (crc %08x)."), bReady ? TEXT("ready") : TEXT("off"),
					Captured.Len(), FCrc::StrCrc32(*Captured));
				FTRequestExit(0, TEXT("SaveRunTest"));
			}), QuitAfter, false);
		}
	}
	// -SettingsRowsTest (row 2.10): 2 s after the title first shows, the settings' new rows are stepped and put back and
	// Interact is rebound and put back (UFTSettingsSubsystem::RunRowsTest, "SETROWS" lines); the run quits 2 s later.
	static bool bRowsTestArmed = false;
	if (!bRowsTestArmed && FParse::Param(FCommandLine::Get(), TEXT("SettingsRowsTest")))
	{
		bRowsTestArmed = true;
		if (UGameInstance* RowsGI = GetGameInstance())
		{
			FTimerHandle RowsTimer;
			RowsGI->GetTimerManager().SetTimer(RowsTimer, FTimerDelegate::CreateWeakLambda(RowsGI, [RowsGI]()
			{
				if (UFTSettingsSubsystem* Rows = RowsGI->GetSubsystem<UFTSettingsSubsystem>())
				{
					Rows->RunRowsTest();
				}
				FTimerHandle EndTimer;
				RowsGI->GetTimerManager().SetTimer(EndTimer, FTimerDelegate::CreateWeakLambda(RowsGI, []()
				{
					FTRequestExit(0, TEXT("SettingsRowsTest"));
				}), 2.f, false);
			}), 2.f, false);
		}
	}
#endif
}

bool AFTGameMode::SettingsBlocked() const
{
	const UGameInstance* GameInstance = GetGameInstance();
	const UFTSettingsSubsystem* Settings = GameInstance ? GameInstance->GetSubsystem<UFTSettingsSubsystem>() : nullptr;
	return Settings && Settings->BlocksInput();
}

void AFTGameMode::OpenSettings()
{
	const UGameInstance* GameInstance = GetGameInstance();
	UFTSettingsSubsystem* Settings = GameInstance ? GameInstance->GetSubsystem<UFTSettingsSubsystem>() : nullptr;
	AFTPlayerController* PC = GetPlayer();
	if (Settings && PC)
	{
		UE_LOG(LogForgottenThird, Log, TEXT("Title: Settings."));
		Settings->Open(PC);
	}
}

void AFTGameMode::HandleMenuStep(int32 Step)
{
	if (bTitle && !SettingsBlocked())
	{
		Menu.press(Step < 0 ? ftcore::TitleKey::Up : ftcore::TitleKey::Down);
	}
}

void AFTGameMode::HandleMenuPress()
{
	if (bTitle && !SettingsBlocked())
	{
		ApplyTitleAction(Menu.press(ftcore::TitleKey::Confirm));
	}
}

void AFTGameMode::HandleMenuChoose(int32 Option)
{
	// The number keys 1-4, in item order: New Game, Continue, Settings, Quit.
	static const ftcore::TitleKey Picks[ftcore::TitleMenu::kItemCount] = {
		ftcore::TitleKey::Pick1, ftcore::TitleKey::Pick2, ftcore::TitleKey::Pick3, ftcore::TitleKey::Pick4};
	if (bTitle && !SettingsBlocked() && Option >= 0 && Option < ftcore::TitleMenu::kItemCount)
	{
		ApplyTitleAction(Menu.press(Picks[Option]));
	}
}

void AFTGameMode::ApplyTitleAction(ftcore::TitleAction Action)
{
	UFTStorySubsystem* Story = GetStory();
	if (!Story || !bTitle)
	{
		return;
	}
	if (Action == ftcore::TitleAction::NewGame)
	{
		UE_LOG(LogForgottenThird, Log, TEXT("Title: New Game."));
		Story->AdoptSeenFromSlot(); // a replay keeps what the player has read (before the first autosave overwrites the slot)
		if (!Story->StartStory(StartScene))
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("Story: could not start at '%s'."), *StartScene);
			return;
		}
		EnterStory();
	}
	else if (Action == ftcore::TitleAction::Settings)
	{
		OpenSettings();
	}
	else if (Action == ftcore::TitleAction::Quit)
	{
		// No confirm step: nothing is open on the title, and the story autosaves at every scene start.
		UE_LOG(LogForgottenThird, Log, TEXT("Title: Quit."));
		UKismetSystemLibrary::QuitGame(this, GetPlayer(), EQuitPreference::Quit, false);
	}
	else if (Action == ftcore::TitleAction::Continue)
	{
		UE_LOG(LogForgottenThird, Log, TEXT("Title: Continue."));
		ContinueFrom(0);
	}
}

void AFTGameMode::ContinueFrom(int32 Slot)
{
	UFTStorySubsystem* Story = GetStory();
	if (!Story || !bTitle)
	{
		return;
	}
	SaveStatus = Story->LoadSlotAt(Slot);
	if (SaveStatus != ftcore::SaveRefusal::None)
	{
		Menu.setContinueEnabled(Story->CheckSlot() == ftcore::SaveRefusal::None); // refused: stay on the title
		return;
	}
	EnterStory();
}

FString AFTGameMode::SaveSlotState() const
{
	const UFTStorySubsystem* Story = GetStory();
	if (!Story || !Story->IsLoaded())
	{
		return TEXT("no story");
	}
	return FString::Printf(TEXT("scene %s beat %u xp %d gold %d"), *Story->GetSceneId(), Story->GetRunner().position().beat,
		Story->GetParty().xp, Story->GetParty().gold);
}

void AFTGameMode::EnterStory()
{
	bTitle = false;
	if (AFTPlayerController* PC = GetPlayer())
	{
		PC->OnMenuStep.RemoveDynamic(this, &AFTGameMode::HandleMenuStep);
		PC->OnAdvance.RemoveDynamic(this, &AFTGameMode::HandleMenuPress);
		PC->OnConfirm.RemoveDynamic(this, &AFTGameMode::HandleMenuPress);
		PC->OnChoose.RemoveDynamic(this, &AFTGameMode::HandleMenuChoose);
		PC->EndMenuInput();
		PC->BeginPauseInput(); // from here on Esc and Start pause (not in a headless run)
		PC->ClientSetHUD(AFTStoryHUD::StaticClass()); // replaces the title HUD
	}
	SpawnDirector();
	WatchForEnd();
}

void AFTGameMode::SpawnDirector()
{
	if (!TActorIterator<AFTStoryDirector>(GetWorld()))
	{
		GetWorld()->SpawnActor<AFTStoryDirector>();
	}
}

// ---- end card ----

void AFTGameMode::WatchForEnd()
{
	// Headless runs keep the director's own ending (-StoryQuitOnFinish quits). -CreditsTest (a test flag) watches the end
	// of a headless run too: the end card is pressed by itself and the credits roll to the title.
	bool bCreditsTest = false;
#if !UE_BUILD_SHIPPING
	bCreditsTest = FParse::Param(FCommandLine::Get(), TEXT("CreditsTest"));
#endif
	if (bWatchingEnd || (bHeadless && !bCreditsTest) || FParse::Param(FCommandLine::Get(), TEXT("StoryQuitOnFinish")))
	{
		return;
	}
	UFTStorySubsystem* Story = GetStory();
	AFTPlayerController* PC = GetPlayer();
	if (!Story || !PC)
	{
		return;
	}
	bWatchingEnd = true;
	Story->OnFinished.AddUniqueDynamic(this, &AFTGameMode::HandleStoryFinished);
	PC->OnAdvance.AddUniqueDynamic(this, &AFTGameMode::HandleEndPress);
	PC->OnConfirm.AddUniqueDynamic(this, &AFTGameMode::HandleEndPress);
}

void AFTGameMode::HandleStoryFinished()
{
	bEndCard = true;
	EndCardTime = GetWorld()->GetTimeSeconds();
	UE_LOG(LogForgottenThird, Log, TEXT("Title: end card up."));
#if !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(), TEXT("CreditsTest")))
	{
		FTimerHandle Press;
		GetWorldTimerManager().SetTimer(Press, this, &AFTGameMode::HandleEndPress, EndCardDelay + 0.5f, false);
	}
#endif
}

void AFTGameMode::HandleEndPress()
{
	// The pause menu owns the keys while it is up (and for the rest of the frame it closed in).
	if (!bEndCard || bReturning || UFTPauseSubsystem::IsBlocking(this))
	{
		return;
	}
	if (bCredits)
	{
		if (Credits.press())
		{
			UE_LOG(LogForgottenThird, Log, TEXT("Title: credits skipped at %.1f s."), Credits.age);
			ReturnToTitle();
		}
		return;
	}
	if (GetWorld()->GetTimeSeconds() - EndCardTime >= EndCardDelay)
	{
		bCredits = true;
		Credits.begin();
		CreditsClock = GetWorld()->GetTimeSeconds();
		GetWorldTimerManager().SetTimer(CreditsTimer, this, &AFTGameMode::StepCredits, 1.f / 60.f, true);
		UE_LOG(LogForgottenThird, Log, TEXT("Title: credits rolling (%d lines)."), kCreditLineCount);
	}
}

void AFTGameMode::StepCredits()
{
	const double Now = GetWorld()->GetTimeSeconds();
	Credits.tick(static_cast<float>(Now - CreditsClock));
	CreditsClock = Now;
	if (bCredits && !bReturning && Credits.finished(kCreditLineCount * kCreditLineStep, 1080.f))
	{
		UE_LOG(LogForgottenThird, Log, TEXT("Title: credits done after %.1f s."), Credits.age);
		GetWorldTimerManager().ClearTimer(CreditsTimer);
		ReturnToTitle();
	}
}

void AFTGameMode::ReturnToTitle()
{
	bReturning = true;
	UE_LOG(LogForgottenThird, Log, TEXT("Title: back to the title."));
	FTStep::OpenMap(this, TitleMap, TEXT("Title"));
}

bool AFTGameMode::RunScreenKindsTest()
{
	if (!FParse::Param(FCommandLine::Get(), TEXT("ScreenKindsTest")))
	{
		return false;
	}
	UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
	if (!GI)
	{
		return false;
	}
	// The four kinds the beta script has no marker for (row 2.14), as their tokens route (ftcore::gameplayTokenScreen).
	static const ftcore::GameplayScreen Kinds[] = {ftcore::GameplayScreen::Choice, ftcore::GameplayScreen::Banter,
		ftcore::GameplayScreen::Qte, ftcore::GameplayScreen::Mini};
	static const TCHAR* const Tokens[] = {TEXT("CHC"), TEXT("BNT"), TEXT("QTE"), TEXT("MINI")};
	constexpr int32 KindCount = UE_ARRAY_COUNT(Kinds);
	int32& Stage = GI->ScreenKindsStage;
	if (Stage > 0)
	{
		const FFTStoryCarry& Back = GI->StoryCarry;
		GI->ScreenKindsBack = Stage; // came back: the stage's timeout stands down
		const bool bDone = Back.bValid && Back.bDone && Back.Screen == Kinds[Stage - 1];
		GI->ScreenKindsDone += bDone ? 1 : 0;
		UE_LOG(LogForgottenThird, Display, TEXT("SCREENKINDS %s: the %s screen came back %s."), Tokens[Stage - 1],
			FTStep::ScreenMap(Kinds[Stage - 1]), bDone ? TEXT("done") : TEXT("NOT done"));
	}
	if (Stage >= KindCount)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("SCREENKINDS %d of %d screens opened and came back done."), GI->ScreenKindsDone, KindCount);
		GI->StoryCarry = FFTStoryCarry();
		FTRequestExit(GI->ScreenKindsDone == KindCount ? 0 : 1, TEXT("ScreenKindsTest"));
		return true;
	}
	// A made-up step of this kind that plays itself and comes back here (no story chain runs, so nothing goes on after it).
	FFTStoryCarry Carry;
	Carry.bValid = true;
	Carry.bAutoPlay = true;
	Carry.Screen = Kinds[Stage];
	Carry.Kind = Tokens[Stage];
	Carry.StepToken = Tokens[Stage];
	Carry.Scene = TEXT("screen_kinds_test");
	Carry.Beat = 0;
	Carry.Step = 0;
	Carry.StepCount = 1;
	Carry.ReturnMap = GetWorld() && GetWorld()->GetPackage() ? GetWorld()->GetPackage()->GetName() : FString(); // the full package: mapPackage keeps it
	GI->StoryCarry = Carry;
	const TCHAR* Map = FTStep::ScreenMap(Kinds[Stage]);
	if (!FTStep::MapOpenable(Map) || Carry.ReturnMap.IsEmpty())
	{
		UE_LOG(LogForgottenThird, Error, TEXT("SCREENKINDS %s: the %s screen's map is not built, or this map has no package to come back to; stopped."), Tokens[Stage], Map);
		GI->StoryCarry = FFTStoryCarry();
		FTRequestExit(1, TEXT("ScreenKindsTest"));
		return true;
	}
	UE_LOG(LogForgottenThird, Display, TEXT("SCREENKINDS %s: opening the %s screen (%d of %d)."), Tokens[Stage], Map, Stage + 1, KindCount);
	++Stage;
	// A screen that never comes back stops the run: 90 s of real time per screen (the game instance's timers outlive the map).
	const int32 Waiting = Stage;
	const TCHAR* const WaitToken = Tokens[Waiting - 1];
	FTimerHandle Cap;
	GI->GetTimerManager().SetTimer(Cap, FTimerDelegate::CreateWeakLambda(GI, [GI, Waiting, WaitToken]()
	{
		if (GI->ScreenKindsBack < Waiting)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("SCREENKINDS %s: the screen did NOT come back within 90 s; stopped."), WaitToken);
			FTRequestExit(1, TEXT("ScreenKindsTest"));
		}
	}), 90.f, false);
	const FString MapName(Map);
	FTimerHandle Timer;
	GetWorldTimerManager().SetTimer(Timer, FTimerDelegate::CreateWeakLambda(this, [this, MapName]()
	{
		FTStep::OpenMap(this, MapName);
	}), 0.5f, false);
	return true;
}