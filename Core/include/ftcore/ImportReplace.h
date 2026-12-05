#pragma once

#include "ftcore/StateHash.h"

#include <cstddef>
#include <cstdint>

// Import replace guard. The engine's import keeps a texture or material that already exists under the name it would
// make, and logs nothing, so a re-import of a changed file draws on the old ones. Before an import, every texture and
// material an earlier import left in the prop's folders is judged by the source file's hash recorded when it was
// saved: the same hash is the same file; a different hash, or none recorded, stops the import unless the replace
// switch is given, which deletes them first so the import makes them anew. Header-only; no engine types; no heap.

namespace ftcore {

// The source file's hash: FNV-1a 64 over its bytes (StateHash).
inline std::uint64_t importSourceHash(const void* bytes, std::size_t n) {
    StateHash h;
    h.bytes(bytes, n);
    return h.value;
}

// An asset an earlier import left: the hash recorded on it, if any.
struct ReplaceEarlier {
    bool hashRecorded = false;
    std::uint64_t recorded = 0;
};

enum class ReplaceState : std::uint8_t { Same, Changed, Unrecorded };

inline ReplaceState replaceStateOf(const ReplaceEarlier& e, std::uint64_t sourceHash) {
    if (!e.hashRecorded) return ReplaceState::Unrecorded;
    return e.recorded == sourceHash ? ReplaceState::Same : ReplaceState::Changed;
}

struct ReplaceTally {
    int same = 0;
    int changed = 0;
    int unrecorded = 0;

    void add(ReplaceState s) {
        switch (s) {
        case ReplaceState::Same: ++same; break;
        case ReplaceState::Changed: ++changed; break;
        case ReplaceState::Unrecorded: ++unrecorded; break;
        }
    }
    int earlier() const { return same + changed + unrecorded; }
};

// Import: nothing earlier stands in the way. Stop: an earlier asset is from another file (or not known to be this
// one) and no switch allows replacing it. DeleteThenImport: the earlier assets go first (the replace switch, or the
// fresh switch, which always deletes them), after every other guard has passed.
enum class ReplaceAction : std::uint8_t { Import, Stop, DeleteThenImport };

inline ReplaceAction replaceAction(const ReplaceTally& t, bool replace, bool fresh) {
    if (t.earlier() == 0) return ReplaceAction::Import;
    if (fresh) return ReplaceAction::DeleteThenImport;
    if (t.changed == 0 && t.unrecorded == 0) return ReplaceAction::Import;
    return replace ? ReplaceAction::DeleteThenImport : ReplaceAction::Stop;
}

// After the delete: the run goes on only when no earlier asset is left on disk or alive in memory at its path.
inline bool replaceDeleteHeld(int leftOnDisk, int leftInMemory) { return leftOnDisk == 0 && leftInMemory == 0; }

// After the import in place, per texture or material in the prop's folders: Stamp one the placed import made with the
// source hash; Skip one it did not make when nothing was deleted (an earlier one from this same file, its hash already
// this one); Stop when something it did not make is there after a delete (an earlier asset kept, the fault the guard is
// for).
enum class ReplaceStamp : std::uint8_t { Stamp, Skip, Stop };

inline ReplaceStamp replaceStampOf(bool madeByPlaced, ReplaceAction action) {
    if (madeByPlaced) return ReplaceStamp::Stamp;
    return action == ReplaceAction::DeleteThenImport ? ReplaceStamp::Stop : ReplaceStamp::Skip;
}

inline const char* replaceStateText(ReplaceState s) {
    switch (s) {
    case ReplaceState::Same: return "imported from this same file";
    case ReplaceState::Changed: return "imported from a different version of the file";
    case ReplaceState::Unrecorded: return "no source hash recorded (an import from before the guard)";
    }
    return "unknown";
}

} // namespace ftcore
