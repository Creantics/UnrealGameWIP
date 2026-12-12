#include "FTSettingsSubsystem.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "GameFramework/GameUserSettings.h"
#include "InputCoreTypes.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

#include "ForgottenThird.h"
#include "FTInputBindings.h"
#include "FTNewUi.h"
#include "FTPauseSubsystem.h"
#include "FTPlayerController.h"
#include "FTStorySubsystem.h"
#include "FTText.h"
#include "FTUiText.h"

#include "ftcore/UiFirstUse.h"
#include "ftcore/UiStyle.h"

#include <string>

namespace
{
// Every row's label and value word come from the interface text table, by the keys Core names (a number stays Core's).
const FString& KeyText(const char* Key)
{
	return FTUiText::Lookup(UTF8_TO_TCHAR(Key));
}
} // namespace

void UFTSettingsSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	RowLabels.SetNum(RowCount);
	RowValues.SetNum(RowCount);
	RowRects.Init(FBox2D(ForceInit), RowCount);
	SectionRects.Init(FBox2D(ForceInit), static_cast<int32>(ftcore::kSettingsGroupCount));
	for (int32 I = 0; I < RowCount; ++I)
	{
		RowLabels[I] = KeyText(ftcore::settingsRowKey(static_cast<ftcore::SettingsRow>(I)));
	}
	Load();
	MarkChanged();
	// The window as it started (what As launched puts back), then the saved display rows unless the run holds its window.
	if (const UGameUserSettings* User = GEngine ? GEngine->GetGameUserSettings() : nullptr)
	{
		LaunchMode = static_cast<uint8>(User->GetFullscreenMode());
		LaunchRes = User->GetScreenResolution();
		bHaveLaunch = true;
	}
	if (Values.windowMode != ftcore::WindowMode::AsLaunched || Values.resolution > 0)
	{
		ApplyDisplay();
	}
}

void UFTSettingsSubsystem::Deinitialize()
{
	if (bOpen)
	{
		Close();
	}
	Super::Deinitialize();
}

FString UFTSettingsSubsystem::GetFilePath()
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Settings.json"));
}

void UFTSettingsSubsystem::Load()
{
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *GetFilePath()))
	{
		UE_LOG(LogForgottenThird, Log, TEXT("Settings: no file, using defaults."));
		LogAccess();
		return;
	}
	ftcore::Settings Loaded;
	std::string Error;
	if (!ftcore::decodeSettings(FT::BytesAsText(Bytes), Loaded, &Error))
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Settings: the file was refused, using defaults."));
		return;
	}
	Values = Loaded;
	UE_LOG(LogForgottenThird, Log, TEXT("Settings: loaded."));
	LogAccess();
}

bool UFTSettingsSubsystem::Save() const
{
	const FString Text = FT::ToFString(ftcore::encodeSettings(Values));
	if (!FFileHelper::SaveStringToFile(Text, *GetFilePath(), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Settings: writing the file failed."));
		return false;
	}
	return true;
}

void UFTSettingsSubsystem::MarkUiFirstUse(uint32 Counts)
{
	const uint32 Joined = ftcore::uiFirstUseMerge(Values.uiFirstUse, Counts);
	if (Joined == Values.uiFirstUse)
	{
		return;
	}
	Values.uiFirstUse = Joined;
	Save();
}

void UFTSettingsSubsystem::MarkChanged()
{
	++Revision;
	char Buffer[40];
	for (int32 I = 0; I < RowCount; ++I)
	{
		const ftcore::SettingsRow Row = static_cast<ftcore::SettingsRow>(I);
		if (const char* Key = ftcore::settingsValueKey(Values, Row))
		{
			RowValues[I] = KeyText(Key);
		}
		else
		{
			ftcore::settingsRowValue(Values, Row, Buffer, sizeof Buffer);
			RowValues[I] = FString(UTF8_TO_TCHAR(Buffer));
		}
	}
	RefreshRebindRow();
	FT::SetUiPalette(static_cast<uint8>(Values.palette)); // the new UI's colours follow the Colours row at once
}

void UFTSettingsSubsystem::Open(AFTPlayerController* PC)
{
	if (bOpen || !PC)
	{
		return;
	}
	bOpen = true;
	OpenFrame = GFrameCounter;
	Menu.reset();
	LastMouse = FVector2D(-1.0, -1.0);
	Controller = PC;
	bBeganMenu = !PC->IsMenuInputActive();
	PC->BeginMenuInput();
	PC->OnMenuStep.AddUniqueDynamic(this, &UFTSettingsSubsystem::HandleStep);
	PC->OnMenuAdjust.AddUniqueDynamic(this, &UFTSettingsSubsystem::HandleAdjust);
	PC->OnAdvance.AddUniqueDynamic(this, &UFTSettingsSubsystem::HandlePress);
	PC->OnConfirm.AddUniqueDynamic(this, &UFTSettingsSubsystem::HandlePress);
	PC->OnCancel.AddUniqueDynamic(this, &UFTSettingsSubsystem::HandleCancel);
	PC->SetPadAdjusts(true); // the d-pad's left and right step the values here
	RefreshRebindRow(); // the bindings may have changed since (their file is read again as it changes)
	UE_LOG(LogForgottenThird, Log, TEXT("Settings: opened."));
}

void UFTSettingsSubsystem::Close()
{
	if (!bOpen)
	{
		return;
	}
	bOpen = false;
	bCapturing = false;
	CloseFrame = GFrameCounter;
	if (AFTPlayerController* PC = Controller.Get())
	{
		PC->OnMenuStep.RemoveDynamic(this, &UFTSettingsSubsystem::HandleStep);
		PC->OnMenuAdjust.RemoveDynamic(this, &UFTSettingsSubsystem::HandleAdjust);
		PC->OnAdvance.RemoveDynamic(this, &UFTSettingsSubsystem::HandlePress);
		PC->OnConfirm.RemoveDynamic(this, &UFTSettingsSubsystem::HandlePress);
		PC->OnCancel.RemoveDynamic(this, &UFTSettingsSubsystem::HandleCancel);
		PC->SetPadAdjusts(false);
		if (bBeganMenu)
		{
			PC->EndMenuInput();
		}
	}
	Controller.Reset();
	bBeganMenu = false;
	Save(); // applied as it changed; written once, when it closes
	UE_LOG(LogForgottenThird, Log, TEXT("Settings: closed."));
}

void UFTSettingsSubsystem::Apply(ftcore::SettingsAction Action)
{
	switch (Action)
	{
	case ftcore::SettingsAction::Changed:
		MarkChanged();
		if (Menu.selected() == ftcore::SettingsRow::WindowMode || Menu.selected() == ftcore::SettingsRow::Resolution)
		{
			ApplyDisplay();
		}
		if (UFTStorySubsystem* Story = GetGameInstance()->GetSubsystem<UFTStorySubsystem>())
		{
			Story->ApplyOptionFlags(Values);
		}
		break;
	case ftcore::SettingsAction::Close:
		Close();
		break;
	case ftcore::SettingsAction::Rebind:
		bCapturing = true;
		CaptureFrame = GFrameCounter;
		CaptureAction = Menu.rebindAction();
		RefreshRebindRow();
		UE_LOG(LogForgottenThird, Log, TEXT("Settings: waiting for a key for %hs."), ftcore::inputActionKey(CaptureAction));
		break;
	case ftcore::SettingsAction::Moved:
	case ftcore::SettingsAction::None:
		break;
	}
}

void UFTSettingsSubsystem::HandleStep(int32 Step)
{
	if (bOpen)
	{
		Apply(Menu.press(Values, Step < 0 ? ftcore::SettingsKey::Up : ftcore::SettingsKey::Down));
	}
}

void UFTSettingsSubsystem::HandleAdjust(int32 Direction)
{
	if (bOpen)
	{
		Apply(Menu.press(Values, Direction < 0 ? ftcore::SettingsKey::Left : ftcore::SettingsKey::Right));
	}
}

void UFTSettingsSubsystem::HandlePress()
{
	// The press that opened the overlay is still being broadcast: ignore it.
	if (!bOpen || OpenFrame == GFrameCounter)
	{
		return;
	}
	const AFTPlayerController* PC = Controller.Get();
	float MouseX = 0.f;
	float MouseY = 0.f;
	if (PC && PC->WasInputKeyJustPressed(EKeys::LeftMouseButton))
	{
		// A click: act on the row under the cursor, nothing when it is outside every row.
		if (!PC->GetMousePosition(MouseX, MouseY))
		{
			return;
		}
		for (int32 G = 0; G < SectionRects.Num(); ++G)
		{
			if (SectionRects[G].bIsValid && SectionRects[G].IsInside(FVector2D(MouseX, MouseY)))
			{
				SelectRow(FirstRowOf(G));
				return;
			}
		}
		const int32 Row = HitRow(FVector2D(MouseX, MouseY));
		if (Row < 0)
		{
			return;
		}
		const int32 Direction = (MouseX >= ValueLeft && MouseX < ValueMid) ? -1 : 1;
		Apply(Menu.click(Values, static_cast<ftcore::SettingsRow>(Row), Direction));
		return;
	}
	Apply(Menu.press(Values, ftcore::SettingsKey::Confirm));
}

void UFTSettingsSubsystem::HandleCancel()
{
	if (bOpen && OpenFrame != GFrameCounter)
	{
		Close();
	}
}

void UFTSettingsSubsystem::SelectRow(int32 Row)
{
	if (Row >= 0 && Row < RowCount)
	{
		Menu.select(static_cast<ftcore::SettingsRow>(Row));
	}
}

int32 UFTSettingsSubsystem::FirstRowOf(int32 Group)
{
	for (uint32 I = 0; I < ftcore::kSettingsRowCount; ++I)
	{
		const ftcore::SettingsRow Row = ftcore::settingsScreenRow(I);
		if (Row != ftcore::SettingsRow::Back && static_cast<int32>(ftcore::settingsRowGroup(Row)) == Group)
		{
			return static_cast<int32>(Row);
		}
	}
	return static_cast<int32>(ftcore::SettingsRow::Back);
}

int32 UFTSettingsSubsystem::HitRow(const FVector2D& Point) const
{
	for (int32 I = 0; I < RowRects.Num(); ++I)
	{
		if (RowRects[I].IsInside(Point))
		{
			return I;
		}
	}
	return -1;
}

void UFTSettingsSubsystem::UpdateHover(const FVector2D& Mouse)
{
	if (Mouse == LastMouse)
	{
		return;
	}
	LastMouse = Mouse;
	const int32 Row = HitRow(Mouse);
	if (Row >= 0)
	{
		Menu.select(static_cast<ftcore::SettingsRow>(Row));
	}
}

void UFTSettingsSubsystem::RefreshRebindRow()
{
	const int32 Row = static_cast<int32>(ftcore::SettingsRow::Rebind);
	if (!RowValues.IsValidIndex(Row))
	{
		return;
	}
	if (bCapturing)
	{
		RowValues[Row] = KeyText(ftcore::settingsRebindPromptKey());
		return;
	}
	// "<action>: <keys> / <pad>", the action's name from the interface table when it has one ("input.<action>").
	const ftcore::InputAction Action = Menu.rebindAction();
	const FString ActionKey = FT::ToFString(ftcore::inputActionKey(Action));
	const FString NameKey = TEXT("input.") + ActionKey;
	const FString& Name = FTUiText::Lookup(*NameKey);
	const ftcore::InputBindings& Bindings = FTInputBindings::Get();
	RowValues[Row] = FString::Printf(TEXT("%s: %s / %s"), Name == NameKey ? *ActionKey : *Name,
		*FT::ToFString(ftcore::inputActionKeys(Bindings, Action, ftcore::InputDevice::Keys)),
		*FT::ToFString(ftcore::inputActionKeys(Bindings, Action, ftcore::InputDevice::Pad)));
}

bool UFTSettingsSubsystem::IsWindowHeld()
{
	const TCHAR* Cmd = FCommandLine::Get();
	int32 ResX = 0;
	return !FApp::CanEverRender() || UFTStorySubsystem::IsHeadlessRun() || UFTPauseSubsystem::IsHeadlessRun() ||
		FParse::Param(Cmd, TEXT("windowed")) || FParse::Param(Cmd, TEXT("fullscreen")) || FParse::Value(Cmd, TEXT("ResX="), ResX);
}

void UFTSettingsSubsystem::ApplyDisplay()
{
	UGameUserSettings* User = GEngine ? GEngine->GetGameUserSettings() : nullptr;
	if (!User || !bHaveLaunch || !FApp::CanEverRender())
	{
		return;
	}
	if (IsWindowHeld())
	{
		// A test or proof run keeps the window it was started with: the rows change, the window doesn't.
		UE_LOG(LogForgottenThird, Log, TEXT("Settings: window mode row %d, resolution row %d kept off the window: the run holds its window."),
			static_cast<int32>(Values.windowMode), Values.resolution);
		return;
	}
	EWindowMode::Type Mode = static_cast<EWindowMode::Type>(LaunchMode);
	switch (Values.windowMode)
	{
	case ftcore::WindowMode::Windowed: Mode = EWindowMode::Windowed; break;
	case ftcore::WindowMode::Borderless: Mode = EWindowMode::WindowedFullscreen; break;
	case ftcore::WindowMode::Fullscreen: Mode = EWindowMode::Fullscreen; break;
	case ftcore::WindowMode::AsLaunched: break;
	}
	FIntPoint Size = LaunchRes;
	if (Values.resolution > 0)
	{
		const ftcore::SettingsResolution Res = ftcore::settingsResolution(Values.resolution);
		Size = FIntPoint(Res.width, Res.height);
	}
	User->SetFullscreenMode(Mode);
	User->SetScreenResolution(Size);
	User->ApplyResolutionSettings(false);
	UE_LOG(LogForgottenThird, Log, TEXT("Settings: window mode %d at %dx%d (now %d at %dx%d)."), static_cast<int32>(Mode), Size.X, Size.Y,
		static_cast<int32>(User->GetFullscreenMode()), User->GetScreenResolution().X, User->GetScreenResolution().Y);
}

bool UFTSettingsSubsystem::CaptureKey(const FKey& Key)
{
	if (!bCapturing)
	{
		return false;
	}
	if (GFrameCounter == CaptureFrame)
	{
		return true; // the press that asked for the capture
	}
	if (Key == EKeys::Escape || Key == EKeys::Gamepad_Special_Right)
	{
		bCapturing = false;
		RefreshRebindRow();
		UE_LOG(LogForgottenThird, Log, TEXT("Settings: rebinding cancelled."));
		return true;
	}
	// A stick pushed, a trigger's travel or the mouse moving is not a key to put on an action: keep waiting.
	const FString Name = Key.GetFName().ToString();
	if (Key.IsAxis1D() || Key.IsAxis2D() || Key.IsAxis3D() || Name.StartsWith(TEXT("Gamepad_LeftStick")) ||
		Name.StartsWith(TEXT("Gamepad_RightStick")))
	{
		return true;
	}
	bCapturing = false;
	Rebind(CaptureAction, Key);
	MarkChanged();
	return true;
}

namespace
{
constexpr int32 kBindingsSaveTries = 5;
constexpr float kBindingsSaveWait = 0.05f; // s between tries
}

bool UFTSettingsSubsystem::Rebind(ftcore::InputAction Action, const FKey& Key)
{
	const FString Name = Key.GetFName().ToString();
	const std::string NameUtf8 = FT::ToUtf8(Name);
	const ftcore::InputDevice Device = Key.IsGamepadKey() ? ftcore::InputDevice::Pad : ftcore::InputDevice::Keys;
	ftcore::InputBindings Bindings = FTInputBindings::Get();
	const FString Old = FT::ToFString(ftcore::inputKey(Bindings, Action, Device));
	ftcore::InputAction Swapped = Action;
	if (!ftcore::rebindInput(Bindings, Action, Device, NameUtf8, &Swapped))
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Settings: putting %s on %hs refused."), *Name, ftcore::inputActionKey(Action));
		return false;
	}
	// Another program may hold the file for a moment (a scanner reading it just after the last save): a few short tries
	// before the change is given up, each failure's code logged.
	const FString Text = FT::ToFString(ftcore::encodeInputBindings(Bindings));
	bool bSaved = false;
	for (int32 Try = 1; Try <= kBindingsSaveTries && !bSaved; ++Try)
	{
		bSaved = FFileHelper::SaveStringToFile(Text, *FTInputBindings::GetFilePath(), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		if (!bSaved)
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("Settings: writing the bindings file failed (try %d of %d, error %u)."), Try, kBindingsSaveTries,
				FPlatformMisc::GetLastError());
			if (Try < kBindingsSaveTries)
			{
				FPlatformProcess::Sleep(kBindingsSaveWait);
			}
		}
	}
	if (!bSaved)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("Settings: the bindings file could not be written; %hs stays on its old key."), ftcore::inputActionKey(Action));
		return false;
	}
	FTInputBindings::Reload();
	UE_LOG(LogForgottenThird, Log, TEXT("Settings: %hs on the %s now %s (was %s)%s%hs."), ftcore::inputActionKey(Action),
		Device == ftcore::InputDevice::Pad ? TEXT("pad") : TEXT("keys"), *Name, Old.IsEmpty() ? TEXT("none") : *Old,
		Swapped != Action ? TEXT("; it swapped with ") : TEXT(""), Swapped != Action ? ftcore::inputActionKey(Swapped) : "");
	return true;
}

void UFTSettingsSubsystem::StepRowForTest(ftcore::SettingsRow Row, int32 Dir)
{
	const int32 I = static_cast<int32>(Row);
	const FString Before = RowValues[I];
	Menu.select(Row);
	const ftcore::SettingsAction Action = Menu.press(Values, Dir < 0 ? ftcore::SettingsKey::Left : ftcore::SettingsKey::Right);
	Apply(Action);
	UE_LOG(LogForgottenThird, Log, TEXT("SETROWS %s: %s -> %s%s."), *RowLabels[I], *Before, *RowValues[I],
		Action == ftcore::SettingsAction::Changed ? TEXT("") : TEXT(" (no change)"));
}

void UFTSettingsSubsystem::RunRowsTest()
{
	const ftcore::Settings Start = Values;
	const ftcore::SettingsRow Rows[] = {ftcore::SettingsRow::WindowMode, ftcore::SettingsRow::Resolution, ftcore::SettingsRow::Language};
	for (const ftcore::SettingsRow Row : Rows)
	{
		StepRowForTest(Row, 1);
	}
	for (const ftcore::SettingsRow Row : Rows)
	{
		StepRowForTest(Row, -1); // and back, so the run leaves the settings as it found them
	}
	UE_LOG(LogForgottenThird, Log, TEXT("SETROWS rows back as they were: %s."), Values == Start ? TEXT("yes") : TEXT("NO"));

	// Rebinding: Interact to G on the keys, through the same path a captured key takes, then back.
	const ftcore::InputAction Action = ftcore::InputAction::Interact;
	const FString Was = FT::ToFString(ftcore::inputKey(FTInputBindings::Get(), Action, ftcore::InputDevice::Keys));
	const bool bMoved = Rebind(Action, EKeys::G);
	const FString Now = FT::ToFString(ftcore::inputKey(FTInputBindings::Get(), Action, ftcore::InputDevice::Keys));
	UE_LOG(LogForgottenThird, Log, TEXT("SETROWS rebind interact: %s -> %s (%s)."), *Was, *Now, bMoved && Now == TEXT("G") ? TEXT("ok") : TEXT("FAILED"));
	const FKey Back{FName(*Was)};
	const bool bBack = !Was.IsEmpty() && Back.IsValid() && Rebind(Action, Back);
	UE_LOG(LogForgottenThird, Log, TEXT("SETROWS rebind interact back to %s: %s."), *Was, bBack ? TEXT("ok") : TEXT("FAILED"));
	Save();
}

void UFTSettingsSubsystem::LogAccess() const
{
	// Row 2.15's proof lines: the settings file as read, the access options and the HUD text's smallest size.
	UE_LOG(LogForgottenThird, Display, TEXT("Settings: file %s; access: text size %d%%, subtitles %d, reduce flashes %s, reduce motion %s, palette %d, QTE auto %s, hold toggle %s, prompts %d."),
		FPaths::FileExists(GetFilePath()) ? TEXT("read") : TEXT("absent (defaults)"), Values.textScale, static_cast<int32>(Values.subtitleSize),
		Values.reduceFlashes ? TEXT("on") : TEXT("off"), Values.reduceMotion ? TEXT("on") : TEXT("off"), static_cast<int32>(Values.palette),
		Values.qteAutoComplete ? TEXT("on") : TEXT("off"), Values.holdToggle ? TEXT("on") : TEXT("off"), static_cast<int32>(Values.glyphMode));
	const ftcore::UiStyle Style = ftcore::defaultUiStyle();
	float Smallest = 1e9f;
	for (int32 Role = 0; Role < static_cast<int32>(ftcore::kUiTextRoleCount); ++Role)
	{
		Smallest = FMath::Min(Smallest, ftcore::uiTextPx(Style, static_cast<ftcore::UiTextRole>(Role), 1080.f, Values.textScale / 100.f));
	}
	UE_LOG(LogForgottenThird, Display, TEXT("Settings: HUD text at 1080p, worked out from the built-in type ramp as uiTextPx sizes it (not measured on screen): the smallest role %.1f px at text size %d%% (floor %.0f px): %s."), Smallest,
		Values.textScale, Style.minTextPx, Smallest >= Style.minTextPx ? TEXT("meets it") : TEXT("BELOW IT"));
}