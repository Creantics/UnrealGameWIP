#include "FTPlayerController.h"
#include "FTInputBindings.h"

#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "HAL/PlatformTime.h"
#include "InputAction.h"
#include "InputKeyEventArgs.h"
#include "InputMappingContext.h"

#include "ForgottenThird.h"
#include "FTConductorComponent.h"
#include "FTGameMode.h"
#include "FTPauseSubsystem.h"
#include "FTSettingsSubsystem.h"
#include "FTStorySubsystem.h"

#include "ftcore/MenuPad.h"

void AFTPlayerController::CreateInputObjects()
{
	if (MappingContext)
	{
		return;
	}
	// A map's controller sets its input up: a bindings file added, removed or edited since the last map is read again
	// now, before the table's keys (Backlog, Pause) are mapped from it (the explore pawn's keys follow the generation
	// if it maps first).
	FTInputBindings::ReloadIfChanged();

	MappingContext = NewObject<UInputMappingContext>(this, TEXT("IMC_ForgottenThird"));

	AdvanceAction = MakeAction(TEXT("IA_Advance"));
	MappingContext->MapKey(AdvanceAction, EKeys::SpaceBar);
	MappingContext->MapKey(AdvanceAction, EKeys::LeftMouseButton);
	MappingContext->MapKey(AdvanceAction, EKeys::Gamepad_FaceButton_Bottom);

	static const TCHAR* const ChooseNames[NumChoices] = {TEXT("IA_Choose1"), TEXT("IA_Choose2"), TEXT("IA_Choose3"), TEXT("IA_Choose4")};
	const FKey NumberKeys[NumChoices] = {EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four};
	const FKey NumPadKeys[NumChoices] = {EKeys::NumPadOne, EKeys::NumPadTwo, EKeys::NumPadThree, EKeys::NumPadFour};
	const FKey PadKeys[NumChoices] = {EKeys::Gamepad_DPad_Up, EKeys::Gamepad_DPad_Right, EKeys::Gamepad_DPad_Down, EKeys::Gamepad_DPad_Left};
	ChooseActions.Reset(NumChoices);
	for (int32 I = 0; I < NumChoices; ++I)
	{
		UInputAction* Action = MakeAction(ChooseNames[I]);
		MappingContext->MapKey(Action, NumberKeys[I]);
		MappingContext->MapKey(Action, NumPadKeys[I]);
		MappingContext->MapKey(Action, PadKeys[I]);
		ChooseActions.Add(Action);
	}

	// Enter only: pad Start opens the pause menu on a gameplay screen. The title keeps Start as confirm
	// through the menu context below.
	ConfirmAction = MakeAction(TEXT("IA_Confirm"));
	MappingContext->MapKey(ConfirmAction, EKeys::Enter);

	CancelAction = MakeAction(TEXT("IA_Cancel"));
	MappingContext->MapKey(CancelAction, EKeys::Escape);
	MappingContext->MapKey(CancelAction, EKeys::BackSpace);
	MappingContext->MapKey(CancelAction, EKeys::Gamepad_FaceButton_Right);

	TapAction = MakeAction(TEXT("IA_RhythmTap"));
	MappingContext->MapKey(TapAction, EKeys::F);
	MappingContext->MapKey(TapAction, EKeys::J);
	MappingContext->MapKey(TapAction, EKeys::Gamepad_LeftShoulder);
	MappingContext->MapKey(TapAction, EKeys::Gamepad_RightShoulder);
	MappingContext->MapKey(TapAction, EKeys::Gamepad_FaceButton_Left);

	// Reading keys: the backlog, the mouse wheel, and skip (held). The backlog's key comes from the binding table
	// (B by default), so the table's validator keeps every other action off it; MapTableKeys maps it, again after
	// each reload of the table.
	BacklogAction = MakeAction(TEXT("IA_Backlog"));
	MapTableKeys();
	WheelUpAction = MakeAction(TEXT("IA_WheelUp"));
	MappingContext->MapKey(WheelUpAction, EKeys::MouseScrollUp);
	WheelDownAction = MakeAction(TEXT("IA_WheelDown"));
	MappingContext->MapKey(WheelDownAction, EKeys::MouseScrollDown);
	SkipAction = MakeAction(TEXT("IA_Skip"));
	MappingContext->MapKey(SkipAction, EKeys::LeftControl);
	MappingContext->MapKey(SkipAction, EKeys::RightControl);
	MappingContext->MapKey(SkipAction, EKeys::S);
	MappingContext->MapKey(SkipAction, EKeys::Gamepad_RightTrigger);

	// Battle: added on top of the story context while a battle runs. Its actions consume their
	// keys, so the d-pad, face buttons, shoulders, Space and Enter stop reaching the story actions.
	BattleContext = NewObject<UInputMappingContext>(this, TEXT("IMC_Battle"));
	static const TCHAR* const LaneNames[4] = {TEXT("IA_LaneLeft"), TEXT("IA_LaneDown"), TEXT("IA_LaneUp"), TEXT("IA_LaneRight")};
	static const TCHAR* const FaceNames[4] = {TEXT("IA_PadLaneLeft"), TEXT("IA_PadLaneDown"), TEXT("IA_PadLaneUp"), TEXT("IA_PadLaneRight")};
	const FKey ArrowKeys[4] = {EKeys::Left, EKeys::Down, EKeys::Up, EKeys::Right};
	const FKey LetterKeys[4] = {EKeys::A, EKeys::S, EKeys::W, EKeys::D};
	const FKey DPadKeys[4] = {EKeys::Gamepad_DPad_Left, EKeys::Gamepad_DPad_Down, EKeys::Gamepad_DPad_Up, EKeys::Gamepad_DPad_Right};
	const FKey FaceKeys[4] = {EKeys::Gamepad_FaceButton_Left, EKeys::Gamepad_FaceButton_Bottom, EKeys::Gamepad_FaceButton_Top,
		EKeys::Gamepad_FaceButton_Right};
	LaneActions.Reset(4);
	FaceActions.Reset(4);
	for (int32 I = 0; I < 4; ++I)
	{
		UInputAction* Lane = MakeAction(LaneNames[I]);
		BattleContext->MapKey(Lane, ArrowKeys[I]);
		BattleContext->MapKey(Lane, LetterKeys[I]);
		BattleContext->MapKey(Lane, DPadKeys[I]);
		LaneActions.Add(Lane);

		UInputAction* Face = MakeAction(FaceNames[I]);
		BattleContext->MapKey(Face, FaceKeys[I]);
		FaceActions.Add(Face);
	}
	// Skills use the story's choose actions (1-4 and the numpad stay mapped in the story context;
	// its d-pad mapping is hidden by the lanes above). HandleChoose reports them as OnBattleSkill.

	TargetNextAction = MakeAction(TEXT("IA_TargetNext"));
	BattleContext->MapKey(TargetNextAction, EKeys::Tab);
	BattleContext->MapKey(TargetNextAction, EKeys::E);
	BattleContext->MapKey(TargetNextAction, EKeys::Gamepad_RightShoulder);

	TargetPrevAction = MakeAction(TEXT("IA_TargetPrev"));
	BattleContext->MapKey(TargetPrevAction, EKeys::Q);
	BattleContext->MapKey(TargetPrevAction, EKeys::Gamepad_LeftShoulder);

	BattleConfirmAction = MakeAction(TEXT("IA_BattleConfirm"));
	BattleContext->MapKey(BattleConfirmAction, EKeys::Enter);
	BattleContext->MapKey(BattleConfirmAction, EKeys::SpaceBar);

	// Menu: added on top of the story context while a menu is up. Consumes the d-pad.
	MenuContext = NewObject<UInputMappingContext>(this, TEXT("IMC_Menu"));
	MenuUpAction = MakeAction(TEXT("IA_MenuUp"));
	MenuContext->MapKey(MenuUpAction, EKeys::Up);
	MenuContext->MapKey(MenuUpAction, EKeys::W);
	MenuContext->MapKey(MenuUpAction, EKeys::Gamepad_DPad_Up);
	MenuDownAction = MakeAction(TEXT("IA_MenuDown"));
	MenuContext->MapKey(MenuDownAction, EKeys::Down);
	MenuContext->MapKey(MenuDownAction, EKeys::S);
	MenuContext->MapKey(MenuDownAction, EKeys::Gamepad_DPad_Down);
	MenuLeftAction = MakeAction(TEXT("IA_MenuLeft"));
	MenuContext->MapKey(MenuLeftAction, EKeys::Left);
	MenuContext->MapKey(MenuLeftAction, EKeys::A);
	MenuRightAction = MakeAction(TEXT("IA_MenuRight"));
	MenuContext->MapKey(MenuRightAction, EKeys::Right);
	MenuContext->MapKey(MenuRightAction, EKeys::D);
	// The d-pad's left and right: a step on a list, an adjust on a value screen (HandleMenuPad).
	MenuPadLeftAction = MakeAction(TEXT("IA_MenuPadLeft"));
	MenuContext->MapKey(MenuPadLeftAction, EKeys::Gamepad_DPad_Left);
	MenuPadRightAction = MakeAction(TEXT("IA_MenuPadRight"));
	MenuContext->MapKey(MenuPadRightAction, EKeys::Gamepad_DPad_Right);
	// Pad Start confirms in a menu: it is the title's confirm key (the story context no longer has it).
	// On a gameplay screen the pause context (one priority up) takes Start before this mapping sees it.
	MenuContext->MapKey(ConfirmAction, EKeys::Gamepad_Special_Right);

	CreatePauseInput();
}

UInputAction* AFTPlayerController::MakeAction(const TCHAR* Name)
{
	UInputAction* Action = NewObject<UInputAction>(this, Name);
	Action->ValueType = EInputActionValueType::Boolean;
	return Action;
}

void AFTPlayerController::SetupInputComponent()
{
	Super::SetupInputComponent();
	CreateInputObjects();

	UEnhancedInputComponent* Input = Cast<UEnhancedInputComponent>(InputComponent);
	if (!Input)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("Input component is not an UEnhancedInputComponent; check DefaultInputComponentClass in DefaultInput.ini"));
		return;
	}

	// Started: once per press.
	Input->BindAction(AdvanceAction, ETriggerEvent::Started, this, &AFTPlayerController::HandleAdvance);
	Input->BindAction(ChooseActions[0], ETriggerEvent::Started, this, &AFTPlayerController::HandleChoose1);
	Input->BindAction(ChooseActions[1], ETriggerEvent::Started, this, &AFTPlayerController::HandleChoose2);
	Input->BindAction(ChooseActions[2], ETriggerEvent::Started, this, &AFTPlayerController::HandleChoose3);
	Input->BindAction(ChooseActions[3], ETriggerEvent::Started, this, &AFTPlayerController::HandleChoose4);
	Input->BindAction(ConfirmAction, ETriggerEvent::Started, this, &AFTPlayerController::HandleConfirm);
	Input->BindAction(CancelAction, ETriggerEvent::Started, this, &AFTPlayerController::HandleCancel);
	Input->BindAction(TapAction, ETriggerEvent::Started, this, &AFTPlayerController::HandleTap);
	Input->BindAction(BacklogAction, ETriggerEvent::Started, this, &AFTPlayerController::HandleBacklog);
	Input->BindAction(WheelUpAction, ETriggerEvent::Started, this, &AFTPlayerController::HandleWheelUp);
	Input->BindAction(WheelDownAction, ETriggerEvent::Started, this, &AFTPlayerController::HandleWheelDown);
	// Skip is held: down on Started, up on Completed (or Canceled when the context goes away).
	Input->BindAction(SkipAction, ETriggerEvent::Started, this, &AFTPlayerController::HandleSkipStart);
	Input->BindAction(SkipAction, ETriggerEvent::Completed, this, &AFTPlayerController::HandleSkipStop);
	Input->BindAction(SkipAction, ETriggerEvent::Canceled, this, &AFTPlayerController::HandleSkipStop);

	Input->BindAction(LaneActions[0], ETriggerEvent::Started, this, &AFTPlayerController::HandleLaneLeft);
	Input->BindAction(LaneActions[1], ETriggerEvent::Started, this, &AFTPlayerController::HandleLaneDown);
	Input->BindAction(LaneActions[2], ETriggerEvent::Started, this, &AFTPlayerController::HandleLaneUp);
	Input->BindAction(LaneActions[3], ETriggerEvent::Started, this, &AFTPlayerController::HandleLaneRight);
	Input->BindAction(FaceActions[0], ETriggerEvent::Started, this, &AFTPlayerController::HandleFaceLeft);
	Input->BindAction(FaceActions[1], ETriggerEvent::Started, this, &AFTPlayerController::HandleFaceDown);
	Input->BindAction(FaceActions[2], ETriggerEvent::Started, this, &AFTPlayerController::HandleFaceUp);
	Input->BindAction(FaceActions[3], ETriggerEvent::Started, this, &AFTPlayerController::HandleFaceRight);
	Input->BindAction(TargetNextAction, ETriggerEvent::Started, this, &AFTPlayerController::HandleTargetNext);
	Input->BindAction(TargetPrevAction, ETriggerEvent::Started, this, &AFTPlayerController::HandleTargetPrev);
	Input->BindAction(BattleConfirmAction, ETriggerEvent::Started, this, &AFTPlayerController::HandleBattleConfirm);
	Input->BindAction(MenuUpAction, ETriggerEvent::Started, this, &AFTPlayerController::HandleMenuUp);
	Input->BindAction(MenuDownAction, ETriggerEvent::Started, this, &AFTPlayerController::HandleMenuDown);
	Input->BindAction(MenuLeftAction, ETriggerEvent::Started, this, &AFTPlayerController::HandleMenuLeft);
	Input->BindAction(MenuRightAction, ETriggerEvent::Started, this, &AFTPlayerController::HandleMenuRight);
	Input->BindAction(MenuPadLeftAction, ETriggerEvent::Started, this, &AFTPlayerController::HandlePadLeft);
	Input->BindAction(MenuPadRightAction, ETriggerEvent::Started, this, &AFTPlayerController::HandlePadRight);
	BindPauseInput(*Input);
}

void AFTPlayerController::BeginPlay()
{
	Super::BeginPlay();
	CreateInputObjects();

	if (UEnhancedInputLocalPlayerSubsystem* Subsystem = GetInputSubsystem())
	{
		Subsystem->AddMappingContext(MappingContext, 0);
		if (bBattleInput)
		{
			Subsystem->AddMappingContext(BattleContext, 1); // BeginBattleInput ran first
		}
		if (bMenuInput)
		{
			Subsystem->AddMappingContext(MenuContext, 2); // BeginMenuInput ran first
		}
	}
	// -ClayView: every surface renders plain grey under the scene's lighting, for checking motion and form
	// without the materials. No asset changes.
	if (IsLocalController() && FParse::Param(FCommandLine::Get(), TEXT("ClayView")))
	{
		ConsoleCommand(TEXT("viewmode lightingonly"));
		UE_LOG(LogForgottenThird, Display, TEXT("ClayView: viewmode lightingonly."));
	}
}

void AFTPlayerController::BeginMenuInput()
{
	if (bMenuInput)
	{
		return;
	}
	CreateInputObjects();
	bMenuInput = true;
	if (UEnhancedInputLocalPlayerSubsystem* Subsystem = GetInputSubsystem())
	{
		Subsystem->AddMappingContext(MenuContext, 2);
	}
	if (IsLocalController())
	{
		// Menus are mouse-driven too: show the cursor and don't capture it. Clicks still arrive as OnAdvance.
		bPrevShowCursor = bShowMouseCursor;
		bShowMouseCursor = true;
		FInputModeGameAndUI Mode;
		Mode.SetHideCursorDuringCapture(false);
		Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		SetInputMode(Mode);
	}
}

void AFTPlayerController::EndMenuInput()
{
	if (!bMenuInput)
	{
		return;
	}
	bMenuInput = false;
	if (UEnhancedInputLocalPlayerSubsystem* Subsystem = GetInputSubsystem())
	{
		Subsystem->RemoveMappingContext(MenuContext);
	}
	if (IsLocalController())
	{
		bShowMouseCursor = bPrevShowCursor;
		SetInputMode(FInputModeGameOnly());
	}
}

void AFTPlayerController::HandleMenuStep(int32 Step)
{
	if (bMenuInput)
	{
		OnMenuStep.Broadcast(Step);
	}
}

void AFTPlayerController::HandleMenuAdjust(int32 Direction)
{
	if (bMenuInput)
	{
		OnMenuAdjust.Broadcast(Direction);
	}
}

bool AFTPlayerController::InputKey(const FInputKeyEventArgs& Params)
{
	if (Params.Event == IE_Pressed)
	{
		const UGameInstance* KeyGI = GetGameInstance();
		UFTSettingsSubsystem* Settings = KeyGI ? KeyGI->GetSubsystem<UFTSettingsSubsystem>() : nullptr;
		if (Settings && Settings->IsCapturing() && Settings->CaptureKey(Params.Key))
		{
			return true;
		}
	}
	return Super::InputKey(Params);
}

void AFTPlayerController::HandleMenuPad(bool bRight)
{
	const ftcore::MenuPadMove Move = ftcore::menuPadMove(bRight ? ftcore::MenuPadDir::Right : ftcore::MenuPadDir::Left, bPadAdjusts);
	if (Move.adjust != 0)
	{
		HandleMenuAdjust(Move.adjust);
	}
	else if (Move.step != 0)
	{
		HandleMenuStep(Move.step);
	}
}

// ---- pause ----

void AFTPlayerController::CreatePauseInput()
{
	// The actions the pause menu and the settings overlay opened from it read keep firing while the game
	// is paused; an action without this stands still then.
	UInputAction* const WhilePaused[] = {AdvanceAction, ConfirmAction, CancelAction, MenuUpAction, MenuDownAction, MenuLeftAction, MenuRightAction,
		MenuPadLeftAction, MenuPadRightAction};
	for (UInputAction* Action : WhilePaused)
	{
		Action->bTriggerWhenPaused = true;
	}

	// Esc and pad Start. Its action consumes them, so the cancel and confirm actions don't also fire.
	PauseAction = MakeAction(TEXT("IA_Pause"));
	PauseAction->bTriggerWhenPaused = true;
	PauseContext = NewObject<UInputMappingContext>(this, TEXT("IMC_Pause"));
	MapTableKeys();

	// Added only while the pause menu is open, above every screen's own context: the keys it and the
	// settings overlay need, on the same actions the menu context and the story context use. Esc and
	// Start are left to the pause context. A screen's context (the explore pawn's Move, Jump and Interact
	// on W A S D, Space and Enter) can't then take a key the menu is waiting for.
	PauseMenuContext = NewObject<UInputMappingContext>(this, TEXT("IMC_PauseMenu"));
	PauseMenuContext->MapKey(MenuUpAction, EKeys::Up);
	PauseMenuContext->MapKey(MenuUpAction, EKeys::W);
	PauseMenuContext->MapKey(MenuUpAction, EKeys::Gamepad_DPad_Up);
	PauseMenuContext->MapKey(MenuPadLeftAction, EKeys::Gamepad_DPad_Left);
	PauseMenuContext->MapKey(MenuDownAction, EKeys::Down);
	PauseMenuContext->MapKey(MenuDownAction, EKeys::S);
	PauseMenuContext->MapKey(MenuDownAction, EKeys::Gamepad_DPad_Down);
	PauseMenuContext->MapKey(MenuPadRightAction, EKeys::Gamepad_DPad_Right);
	PauseMenuContext->MapKey(MenuLeftAction, EKeys::Left);
	PauseMenuContext->MapKey(MenuLeftAction, EKeys::A);
	PauseMenuContext->MapKey(MenuRightAction, EKeys::Right);
	PauseMenuContext->MapKey(MenuRightAction, EKeys::D);
	PauseMenuContext->MapKey(AdvanceAction, EKeys::SpaceBar);
	PauseMenuContext->MapKey(AdvanceAction, EKeys::LeftMouseButton);
	PauseMenuContext->MapKey(AdvanceAction, EKeys::Gamepad_FaceButton_Bottom);
	PauseMenuContext->MapKey(ConfirmAction, EKeys::Enter);
	PauseMenuContext->MapKey(CancelAction, EKeys::BackSpace);
	PauseMenuContext->MapKey(CancelAction, EKeys::Gamepad_FaceButton_Right);
}

void AFTPlayerController::MapTableKeys()
{
	// Every key this controller maps from the binding table (FTInputBindings), again after each reload of it: the
	// backlog's (B by default) on the story context, Pause's (Esc and Start) on its own context. Each context there is
	// yet (the story's is made first, Pause's after). Only the table's own mappings go: the story context's other keys
	// stay. UnmapAllKeysFromAction, UnmapAll and MapKey ask Enhanced Input to rebuild the mappings of every player
	// using the context.
	TableKeyGeneration = FTInputBindings::Generation();
	if (MappingContext && BacklogAction)
	{
		MappingContext->UnmapAllKeysFromAction(BacklogAction);
		for (const ftcore::InputDevice Device : {ftcore::InputDevice::Keys, ftcore::InputDevice::Pad})
		{
			const FKey& Key = FTInputBindings::Key(ftcore::InputAction::Backlog, Device);
			if (Key.IsValid())
			{
				MappingContext->MapKey(BacklogAction, Key);
			}
		}
	}
	if (PauseContext && PauseAction)
	{
		PauseContext->UnmapAll();
		for (const ftcore::InputDevice Device : {ftcore::InputDevice::Keys, ftcore::InputDevice::Pad})
		{
			const FKey& Key = FTInputBindings::Key(ftcore::InputAction::Pause, Device);
			if (Key.IsValid())
			{
				PauseContext->MapKey(PauseAction, Key);
			}
		}
	}
}

void AFTPlayerController::PlayerTick(float DeltaTime)
{
	// Back in the game window: a bindings file edited meanwhile is read again (one stat of it, on that edge only). Not
	// called while the game is paused (EndPauseMenuInput checks the file then). After any reload (this one, a map's
	// start, the pause menu closing, a rebinding screen's Reload) the table's keys (Backlog, Pause) follow the bindings'
	// generation on the next unpaused tick.
	const bool bFocus = FApp::HasFocus();
	if (bFocus && !bHadFocus && !FTInputBindings::FocusGateOff())
	{
		FTInputBindings::ReloadIfChanged();
	}
	bHadFocus = bFocus;
	if ((MappingContext || PauseContext) && FTInputBindings::Generation() != TableKeyGeneration)
	{
		MapTableKeys();
	}
	Super::PlayerTick(DeltaTime);
}

void AFTPlayerController::BindPauseInput(UEnhancedInputComponent& Input)
{
	Input.BindAction(PauseAction, ETriggerEvent::Started, this, &AFTPlayerController::HandlePause);
	// A gameplay screen has the pause context from the start. The title leaves it off (Start confirms
	// there), and AFTGameMode adds it when the story begins.
	const AFTGameMode* Mode = GetWorld() ? GetWorld()->GetAuthGameMode<AFTGameMode>() : nullptr;
	if (!Mode || !Mode->IsTitleShown())
	{
		BeginPauseInput();
	}
}

void AFTPlayerController::BeginPauseInput()
{
	if (bPauseInput || UFTPauseSubsystem::IsHeadlessRun())
	{
		return;
	}
	CreateInputObjects();
	if (UEnhancedInputLocalPlayerSubsystem* Subsystem = GetInputSubsystem())
	{
		bPauseInput = true;
		Subsystem->AddMappingContext(PauseContext, 3);
	}
}

void AFTPlayerController::EndPauseInput()
{
	if (!bPauseInput)
	{
		return;
	}
	bPauseInput = false;
	if (UEnhancedInputLocalPlayerSubsystem* Subsystem = GetInputSubsystem())
	{
		Subsystem->RemoveMappingContext(PauseContext);
	}
}

void AFTPlayerController::BeginPauseMenuInput()
{
	if (bPauseMenuInput)
	{
		return;
	}
	CreateInputObjects();
	bPauseMenuInput = true;
	if (UEnhancedInputLocalPlayerSubsystem* Subsystem = GetInputSubsystem())
	{
		Subsystem->AddMappingContext(PauseMenuContext, 5);
	}
}

void AFTPlayerController::EndPauseMenuInput()
{
	if (!bPauseMenuInput)
	{
		return;
	}
	bPauseMenuInput = false;
	if (UEnhancedInputLocalPlayerSubsystem* Subsystem = GetInputSubsystem())
	{
		Subsystem->RemoveMappingContext(PauseMenuContext);
	}
	// PlayerTick does not run while paused, so a focus lost and regained in the pause menu is not seen there: the
	// bindings file is checked again as the menu closes (one stat), and the keys follow on the next PlayerTick.
	FTInputBindings::ReloadIfChanged();
}

void AFTPlayerController::HandlePause()
{
	const UGameInstance* GameInstance = GetGameInstance();
	UFTPauseSubsystem* Pause = GameInstance ? GameInstance->GetSubsystem<UFTPauseSubsystem>() : nullptr;
	if (!Pause)
	{
		return;
	}
	// Esc and Start back out of the topmost layer first. The settings overlay is above the menu it was
	// opened from; a press that closed it in this very frame is spent.
	UFTSettingsSubsystem* Settings = GameInstance->GetSubsystem<UFTSettingsSubsystem>();
	if (Settings && Settings->BlocksInput())
	{
		if (Settings->IsOpen())
		{
			Settings->Close();
		}
		return;
	}
	// Then the pause menu: a step back (the quit prompt closes, else the menu resumes).
	if (Pause->BlocksInput())
	{
		if (Pause->IsOpen())
		{
			Pause->PressBack();
		}
		return;
	}
	// Then a layer of the screen itself (the backlog, an aim in progress): its listener closes it and
	// claims the press.
	bBackClaimed = false;
	OnBack.Broadcast();
	if (bBackClaimed)
	{
		return;
	}
	Pause->Open(GetWorld());
}

UEnhancedInputLocalPlayerSubsystem* AFTPlayerController::GetInputSubsystem() const
{
	// Remote controllers on a server have no local player.
	const ULocalPlayer* LocalPlayer = GetLocalPlayer();
	return LocalPlayer ? LocalPlayer->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>() : nullptr;
}

void AFTPlayerController::BeginBattleInput()
{
	if (bBattleInput)
	{
		return;
	}
	CreateInputObjects();
	bBattleInput = true;
	bStoryRoutingBeforeBattle = bRouteInputToStory;
	bRouteInputToStory = false;
	if (UEnhancedInputLocalPlayerSubsystem* Subsystem = GetInputSubsystem())
	{
		Subsystem->AddMappingContext(BattleContext, 1);
	}
}

void AFTPlayerController::EndBattleInput()
{
	if (!bBattleInput)
	{
		return;
	}
	bBattleInput = false;
	bRouteInputToStory = bStoryRoutingBeforeBattle;
	if (UEnhancedInputLocalPlayerSubsystem* Subsystem = GetInputSubsystem())
	{
		Subsystem->RemoveMappingContext(BattleContext);
	}
}

void AFTPlayerController::HandleBattleArrow(EFTArrow Arrow, bool bFaceButton)
{
	if (bBattleInput)
	{
		OnBattleArrow.Broadcast(Arrow, bFaceButton);
	}
}

void AFTPlayerController::HandleTargetNext()
{
	if (bBattleInput)
	{
		OnBattleTarget.Broadcast(1);
	}
}

void AFTPlayerController::HandleTargetPrev()
{
	if (bBattleInput)
	{
		OnBattleTarget.Broadcast(-1);
	}
}

void AFTPlayerController::HandleBattleConfirm()
{
	if (bBattleInput)
	{
		OnBattleConfirm.Broadcast();
	}
}

UFTStorySubsystem* AFTPlayerController::GetStory() const
{
	const UGameInstance* GameInstance = GetGameInstance();
	return GameInstance ? GameInstance->GetSubsystem<UFTStorySubsystem>() : nullptr;
}

void AFTPlayerController::HandleAdvance()
{
	OnAdvance.Broadcast();
	UFTStorySubsystem* Story = bRouteInputToStory ? GetStory() : nullptr;
	if (Story && (Story->GetState() == EFTStoryState::Line || Story->GetState() == EFTStoryState::Direction))
	{
		Story->Advance();
	}
}

void AFTPlayerController::HandleChoose(int32 Option)
{
	OnChoose.Broadcast(Option);
	if (bBattleInput)
	{
		OnBattleSkill.Broadcast(Option);
	}
	UFTStorySubsystem* Story = bRouteInputToStory ? GetStory() : nullptr;
	if (Story && Story->GetState() == EFTStoryState::Choice && Option < Story->GetOptionCount())
	{
		Story->Choose(Option);
	}
}

void AFTPlayerController::HandleConfirm()
{
	OnConfirm.Broadcast();
	UFTStorySubsystem* Story = bRouteInputToStory ? GetStory() : nullptr;
	if (!Story)
	{
		return;
	}
	switch (Story->GetState())
	{
	case EFTStoryState::Line:
	case EFTStoryState::Direction:
		Story->Advance();
		break;
	case EFTStoryState::Choice:
		if (Story->GetDefaultOption() >= 0)
		{
			Story->Choose(Story->GetDefaultOption());
		}
		break;
	default:
		break;
	}
}

void AFTPlayerController::HandleCancel()
{
	OnCancel.Broadcast();
}

void AFTPlayerController::HandleTap()
{
	// The conductor's clock (RecordTap and GetEventSongTime read the same one): no pause in it.
	const double WallSeconds = UFTPauseSubsystem::WallSeconds();
	if (const APawn* ControlledPawn = GetPawn())
	{
		UFTConductorComponent* Conductor = ControlledPawn->FindComponentByClass<UFTConductorComponent>();
		if (Conductor && Conductor->IsCalibrating())
		{
			Conductor->RecordTap();
		}
	}
	OnRhythmTap.Broadcast(WallSeconds);
}
