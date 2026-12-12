#pragma once

// The player's settings (ftcore::Settings) for one game instance, and the settings overlay's state.
// The values live in Saved/Settings.json (JSON from ftcore::encodeSettings): read when the game
// instance starts, written when the overlay closes. A missing, unreadable or newer-version file means
// defaults. Changes apply at once: readers poll GetRevision() and re-read Get() when it moves
// (AFTStoryDirector does, for the text speed, auto-advance and skip; AFTStoryHUD reads the subtitle size).
//
// The overlay is opened by the title (its Settings entry) or by the pause menu (its Settings row, on
// any gameplay screen; UFTPauseSubsystem), through Open(). While it is open it takes the player
// controller's menu input (up / down move, left / right step the value, Enter / Space / click change
// it, Escape closes; on a gameplay screen Esc and pad Start close it through the controller) and the
// owner's own handlers must
// ignore input: they check BlocksInput(), which stays true for the rest of the frame the overlay
// closed in, so the press that closes it doesn't also reach them. The HUD draws it (FTSettingsOverlay)
// and reports each row's rectangle back here for the mouse. Rules are ftcore::SettingsMenu.
//
// The display rows apply to the game's window as they change (UGameUserSettings; As launched puts back what it had at
// start-up), and at start-up unless the run holds its own window (IsWindowHeld). The language row is read by the
// interface text at the next start (FTUiText; -UiCulture= still wins). The Rebind row picks an action with Left / Right;
// Confirm waits for the next key (Esc cancels) and puts it on that action for its device (ftcore::rebindInput, which
// swaps with an action that had it), writing Saved/InputBindings.json and reloading the bindings (FTInputBindings).
//
// Settings never reach a headless autoplay run: the director ignores them there. Logs carry no text.

#include "CoreMinimal.h"
#include "InputCoreTypes.h"
#include "Subsystems/GameInstanceSubsystem.h"

#include "ftcore/InputBindings.h"
#include "ftcore/Settings.h"

#include "FTSettingsSubsystem.generated.h"

class AFTPlayerController;

UCLASS()
class FORGOTTENTHIRD_API UFTSettingsSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	static constexpr int32 RowCount = static_cast<int32>(ftcore::kSettingsRowCount);

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// ---- the values ----
	const ftcore::Settings& Get() const { return Values; }
	// Bumped by every change, including the load at start-up.
	uint32 GetRevision() const { return Revision; }
	// Saved/Settings.json
	static FString GetFilePath();
	// Writes the file. False when the write failed.
	bool Save() const;
	// The fight HUD's first-use teaching (ftcore::UiFirstUse) joins its packed counts in (ftcore::uiFirstUseMerge: per
	// item the higher count, so nothing is lowered); the file is written only when that changes the value, so a fight
	// that teaches nothing new writes nothing.
	void MarkUiFirstUse(uint32 Counts);

	// ---- the overlay ----
	bool IsOpen() const { return bOpen; }
	// True while open and for the rest of the frame it closed in.
	bool BlocksInput() const { return bOpen || CloseFrame == GFrameCounter; }
	// Opens the overlay on `Controller` (menu input on, cursor shown). Does nothing when already open.
	void Open(AFTPlayerController* Controller);
	// Saves and closes.
	void Close();

	// ---- for the HUD (no allocation) ----
	int32 GetSelectedRow() const { return static_cast<int32>(Menu.selected()); }
	const FString& GetRowLabel(int32 Row) const { return RowLabels[Row]; }
	const FString& GetRowValue(int32 Row) const { return RowValues[Row]; }
	// Every row but Back has a value to step.
	static bool IsRowAdjustable(int32 Row) { return Row != static_cast<int32>(ftcore::SettingsRow::Back); }
	// Where the HUD drew a row, and the column of its value (clicks left of ValueMid but right of
	// ValueLeft step down, any other click on the row steps up).
	void SetRowRect(int32 Row, const FBox2D& Box) { RowRects[Row] = Box; }
	// Where the new screen drew a section's name (ftcore::SettingsGroup order): a click there selects the section's
	// first row. Empty boxes (the old overlay draws no sections) take no clicks.
	void SetSectionRect(int32 Group, const FBox2D& Box) { SectionRects[Group] = Box; }
	// Selects a row (the new screen's capture switch picks a section with it).
	void SelectRow(int32 Row);
	// The first row of a section, in screen order.
	static int32 FirstRowOf(int32 Group);
	void SetValueColumn(float Left, float Mid)
	{
		ValueLeft = Left;
		ValueMid = Mid;
	}
	// The mouse is at `Mouse`: when it moved since last time, selects the row under it.
	void UpdateHover(const FVector2D& Mouse);

	// ---- the window, the key capture and the rows' test ----
	// Puts the window mode and resolution rows on the game's window; As launched is the window's start-up mode and size.
	// Logs and does nothing while the run holds its window (IsWindowHeld).
	void ApplyDisplay();
	// The run holds its own window: headless, no rendering, or -windowed / -fullscreen / -ResX= on the command line.
	static bool IsWindowHeld();
	// The Rebind row waits for a key; the controller hands it every key pressed meanwhile (CaptureKey: true when taken).
	bool IsCapturing() const { return bCapturing; }
	bool CaptureKey(const FKey& Key);
	// Puts `Key` on `Action` for the key's device, writes the bindings file and reloads it. False when refused.
	bool Rebind(ftcore::InputAction Action, const FKey& Key);
	// -SettingsRowsTest: steps the window mode, resolution and language rows once each and back, rebinds Interact to G
	// on the keys and back, logging each ("SETROWS ..."), then quits.
	void RunRowsTest();

private:
	UFUNCTION()
	void HandleStep(int32 Step);
	UFUNCTION()
	void HandleAdjust(int32 Direction);
	UFUNCTION()
	void HandlePress();
	UFUNCTION()
	void HandleCancel();

	void Load();
	void Apply(ftcore::SettingsAction Action);
	void MarkChanged();
	// The Rebind row's value: the action and its keys, or the waiting prompt.
	void RefreshRebindRow();
	// The file as read, the access options and the HUD text's smallest size at 1080p, logged at load (row 2.15).
	void LogAccess() const;
	// One step of `Row` as Left / Right would (-SettingsRowsTest), logged old to new.
	void StepRowForTest(ftcore::SettingsRow Row, int32 Dir);
	int32 HitRow(const FVector2D& Point) const;

	ftcore::Settings Values;
	ftcore::SettingsMenu Menu;
	TArray<FString> RowLabels;
	TArray<FString> RowValues;
	TArray<FBox2D> RowRects;
	TArray<FBox2D> SectionRects;
	float ValueLeft = 0.f;
	float ValueMid = 0.f;
	FVector2D LastMouse = FVector2D(-1.0, -1.0);
	uint32 Revision = 0;
	uint64 OpenFrame = 0;
	uint64 CloseFrame = MAX_uint64;
	bool bOpen = false;
	bool bBeganMenu = false; // Open turned the controller's menu input on, so Close turns it off
	bool bCapturing = false;
	uint64 CaptureFrame = 0;
	ftcore::InputAction CaptureAction = ftcore::InputAction::Interact;
	// The window's mode (EWindowMode) and size at start-up: what As launched puts back.
	bool bHaveLaunch = false;
	uint8 LaunchMode = 0;
	FIntPoint LaunchRes = FIntPoint::ZeroValue;
	TWeakObjectPtr<AFTPlayerController> Controller;
};
