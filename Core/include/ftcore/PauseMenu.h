#pragma once

// The pause menu's rules, independent of any engine: seven items (Resume, Save, Load, Settings, Journal, Quit to
// Title, Quit Game), which one is selected, which ones can be picked, and what a key does. The screen feeds
// it keys and acts on the returned action; drawing, pausing the game and the settings overlay live
// elsewhere. Header only, no allocation.
//
//   ftcore::PauseMenu menu;
//   menu.open();
//   switch (menu.press(ftcore::PauseKey::Confirm)) { case ftcore::PauseAction::Resume: ... }
//
// open() puts the selection on Resume and closes the quit prompt. The enabled flags stay as they
// are: a screen that can't offer an item greys it once with setEnabled. Up / Down move to the
// previous / next enabled item (no wrap, no move onto a greyed item, like the title menu). Confirm
// picks the selected item: Resume gives Resume and Settings gives OpenSettings. Back on the list gives
// Resume whatever Resume's flag says, so there is always a way out.
//
// Quit to Title and Quit Game ask first. Confirm on either opens the prompt (Prompt) with No
// selected. Up / Down flip between Yes and No (there are only two, so any direction flips). Confirm on
// Yes gives QuitToTitle or QuitGame and closes the prompt. Confirm on No, or Back, closes the prompt
// and leaves the selection on the item it came from.
//
// Save and Load show the save slots in place of the list (picking()). There are kSaveSlotCount slots: 0 is the
// autosave, 1 to 3 the player's. The screen says which hold a save (setSlotFilled) before the menu is used. Save
// lists slots 1 to 3, every one pickable: an empty one gives SaveSlot at once, a filled one asks first
// (prompt() Overwrite). Load lists all four, the empty ones greyed, and always asks first (prompt() Load). Yes
// gives SaveSlot or LoadSlot with chosenSlot() the slot; a save goes back to the list on Save. Up / Down move
// through the enabled slot rows (no wrap); Back closes the prompt, then the slot list (back on Save or Load).
//
// The mouse: hover(item) selects an enabled item on the list, hoverSlot(row) an enabled row of the slot list,
// hoverChoice(yes) Yes or No while the prompt is up. Each does nothing in the other states, and nothing for a
// greyed row.

#include <cstdint>

namespace ftcore {

// The save slots: 0 the autosave, 1 to 3 the player's ("Slot0".."Slot3").
inline constexpr std::uint8_t kSaveSlotCount = 4;

inline const char* saveSlotName(std::uint8_t slot) {
    static constexpr const char* kNames[kSaveSlotCount] = {"Slot0", "Slot1", "Slot2", "Slot3"};
    return slot < kSaveSlotCount ? kNames[slot] : "";
}

enum class PauseItem : std::uint8_t { Resume = 0, Save = 1, Load = 2, Settings = 3, Journal = 4, QuitToTitle = 5, QuitGame = 6 };

enum class PauseKey : std::uint8_t { Up, Down, Confirm, Back };

enum class PauseAction : std::uint8_t {
    None,         // nothing happened (an edge, or a greyed item)
    Moved,        // the selection changed, a list or page opened or closed, or the prompt flipped or closed
    Prompt,       // an item or slot asked to be confirmed: the Yes / No prompt is up, with No selected
    Resume,       // close the menu and carry on
    OpenSettings, // open the settings menu over this one
    OpenJournal,  // the journal page is up in place of the list (reading())
    QuitToTitle,  // confirmed: leave for the title screen
    QuitGame,     // confirmed: leave the game
    SaveSlot,     // write the story to chosenSlot() (back on the list)
    LoadSlot,     // confirmed: load chosenSlot()
};

// What the Yes / No prompt asks.
enum class PausePrompt : std::uint8_t { None, QuitToTitle, QuitGame, Overwrite, Load };

class PauseMenu {
public:
    static constexpr std::uint8_t kItemCount = 7;

    PauseItem selected() const { return selected_; }
    bool enabled(PauseItem item) const { return (disabled_ & bit(item)) == 0; }
    // The Yes / No prompt is up. confirmYes() is its selection (false: No, the default).
    bool confirming() const { return confirming_; }
    bool confirmYes() const { return yes_; }
    PausePrompt prompt() const {
        if (!confirming_) return PausePrompt::None;
        if (picking_) return pickingLoad() ? PausePrompt::Load : PausePrompt::Overwrite;
        return selected_ == PauseItem::QuitGame ? PausePrompt::QuitGame : PausePrompt::QuitToTitle;
    }
    // The journal page is up (Confirm on Journal): any Confirm or Back closes it, back on Journal.
    bool reading() const { return reading_; }

    // ---- the save slots ----

    // Whether `slot` holds a save the game can load; the screen sets all four before Save or Load is used.
    void setSlotFilled(std::uint8_t slot, bool filled) {
        if (slot >= kSaveSlotCount) return;
        if (filled) filled_ = static_cast<std::uint8_t>(filled_ | (1u << slot));
        else filled_ = static_cast<std::uint8_t>(filled_ & ~(1u << slot));
    }
    bool slotFilled(std::uint8_t slot) const { return slot < kSaveSlotCount && (filled_ & (1u << slot)) != 0; }
    // The slot list is up in place of the list (Save or Load picked).
    bool picking() const { return picking_; }
    bool pickingLoad() const { return picking_ && selected_ == PauseItem::Load; }
    // The list's rows: Save shows slots 1 to 3, Load all four. A Load row is enabled only on a filled slot.
    int slotRowCount() const { return picking_ ? (pickingLoad() ? kSaveSlotCount : kSaveSlotCount - 1) : 0; }
    int slotOfRow(int row) const { return pickingLoad() ? row : row + 1; }
    bool slotRowEnabled(int row) const {
        if (row < 0 || row >= slotRowCount()) return false;
        return !pickingLoad() || slotFilled(static_cast<std::uint8_t>(slotOfRow(row)));
    }
    int slotRow() const { return slotRow_; }
    // The slot of the last SaveSlot or LoadSlot.
    int chosenSlot() const { return chosen_; }

    // Greys (on false) or restores an item. Greying the selected item moves the selection to the first
    // enabled one and closes a prompt, page or slot list that was about it.
    void setEnabled(PauseItem item, bool on) {
        if (on) {
            disabled_ = static_cast<std::uint8_t>(disabled_ & ~bit(item));
            return;
        }
        disabled_ = static_cast<std::uint8_t>(disabled_ | bit(item));
        if (item == selected_) {
            confirming_ = false;
            yes_ = false;
            reading_ = false;
            picking_ = false;
            selectFirstEnabled();
        }
    }

    // A fresh opening: the selection on Resume (or the first enabled item), no prompt, page or slot list.
    void open() {
        reading_ = false;
        confirming_ = false;
        yes_ = false;
        picking_ = false;
        selected_ = PauseItem::Resume;
        if (!enabled(selected_)) selectFirstEnabled();
    }

    PauseAction press(PauseKey key) {
        switch (key) {
        case PauseKey::Up: return move(-1);
        case PauseKey::Down: return move(1);
        case PauseKey::Confirm: return activate();
        case PauseKey::Back: return back();
        }
        return PauseAction::None;
    }

    // The mouse is over `item`: selects it when it is enabled and no prompt, page or slot list is up.
    void hover(PauseItem item) {
        if (!confirming_ && !reading_ && !picking_ && enabled(item)) selected_ = item;
    }
    // The mouse is over row `row` of the slot list: selects it when it is enabled and no prompt is up.
    void hoverSlot(int row) {
        if (picking_ && !confirming_ && slotRowEnabled(row)) slotRow_ = row;
    }
    // The mouse is over Yes (true) or No (false) of the prompt.
    void hoverChoice(bool yes) {
        if (confirming_) yes_ = yes;
    }

private:
    static constexpr std::uint8_t bit(PauseItem item) { return static_cast<std::uint8_t>(1u << static_cast<unsigned>(item)); }

    void selectFirstEnabled() {
        for (int i = 0; i < kItemCount; ++i) {
            const PauseItem item = static_cast<PauseItem>(i);
            if (!enabled(item)) continue;
            selected_ = item;
            return;
        }
    }
    // The slot list opens on its first enabled row; false when it has none (Load with every slot empty).
    bool openSlots() {
        picking_ = true;
        for (int row = 0; row < slotRowCount(); ++row) {
            if (!slotRowEnabled(row)) continue;
            slotRow_ = row;
            return true;
        }
        picking_ = false;
        return false;
    }
    PauseAction move(int step) {
        if (reading_) return PauseAction::None;
        if (confirming_) {
            yes_ = !yes_;
            return PauseAction::Moved;
        }
        if (picking_) {
            for (int row = slotRow_ + step; row >= 0 && row < slotRowCount(); row += step) {
                if (!slotRowEnabled(row)) continue;
                slotRow_ = row;
                return PauseAction::Moved;
            }
            return PauseAction::None;
        }
        for (int i = static_cast<int>(selected_) + step; i >= 0 && i < kItemCount; i += step) {
            const PauseItem item = static_cast<PauseItem>(i);
            if (!enabled(item)) continue;
            selected_ = item;
            return PauseAction::Moved;
        }
        return PauseAction::None;
    }
    PauseAction activate() {
        if (reading_) {
            reading_ = false;
            return PauseAction::Moved;
        }
        if (confirming_) {
            const bool yes = yes_;
            confirming_ = false;
            yes_ = false;
            if (!yes) return PauseAction::Moved;
            if (picking_) return pickSlot();
            return selected_ == PauseItem::QuitGame ? PauseAction::QuitGame : PauseAction::QuitToTitle;
        }
        if (picking_) {
            if (!slotRowEnabled(slotRow_)) return PauseAction::None;
            const bool ask = pickingLoad() || slotFilled(static_cast<std::uint8_t>(slotOfRow(slotRow_)));
            if (!ask) return pickSlot();
            confirming_ = true;
            yes_ = false;
            return PauseAction::Prompt;
        }
        if (!enabled(selected_)) return PauseAction::None;
        switch (selected_) {
        case PauseItem::Resume: return PauseAction::Resume;
        case PauseItem::Settings: return PauseAction::OpenSettings;
        case PauseItem::Journal:
            reading_ = true;
            return PauseAction::OpenJournal;
        case PauseItem::Save:
        case PauseItem::Load: return openSlots() ? PauseAction::Moved : PauseAction::None;
        case PauseItem::QuitToTitle:
        case PauseItem::QuitGame:
            confirming_ = true;
            yes_ = false;
            return PauseAction::Prompt;
        }
        return PauseAction::None;
    }
    // Yes on a slot (or Confirm on an empty one to save into): the action, the slot list closed after a save.
    PauseAction pickSlot() {
        chosen_ = slotOfRow(slotRow_);
        const bool load = pickingLoad();
        if (!load) picking_ = false;
        return load ? PauseAction::LoadSlot : PauseAction::SaveSlot;
    }
    PauseAction back() {
        if (reading_) {
            reading_ = false;
            return PauseAction::Moved;
        }
        if (confirming_) {
            confirming_ = false;
            yes_ = false;
            return PauseAction::Moved;
        }
        if (picking_) {
            picking_ = false;
            return PauseAction::Moved;
        }
        return PauseAction::Resume;
    }

    PauseItem selected_ = PauseItem::Resume;
    std::uint8_t disabled_ = 0; // one bit per greyed item
    std::uint8_t filled_ = 0;   // one bit per slot holding a save
    bool confirming_ = false;
    bool yes_ = false;
    bool reading_ = false;
    bool picking_ = false;
    int slotRow_ = 0;
    int chosen_ = 0;
};

} // namespace ftcore
