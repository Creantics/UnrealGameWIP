#pragma once

#include <cstdint>

// Import gate: whether a prop import may touch the disk. Every guard runs on the import held in memory (staged, not
// saved) first; only a clean verdict lets the importer delete an earlier import (-Fresh) and save. A failed import
// leaves the disk as it was. Header-only; no engine types; no heap.

namespace ftcore {

// What the importer's guards found, counted on the staged import.
struct ImportGuards {
    bool glbOk = false;           // Core's Glb rules on the file
    int meshes = 0;               // static meshes the import made
    int skinned = 0;              // skinned meshes (a prop must not be one)
    int fallbackShort = 0;        // -Kit meshes whose fallback keeps under 90% of their triangles
    int masterCompileErrors = 0;  // compile errors in the prop masters
    int glossSlots = 0;           // material slots the gloss guard was handed
    int glossChecked = 0;         // of them, the prop's own (under /Game), checked
    int glossFailed = 0;          // of those, failing
};

enum class ImportBlock : std::uint8_t { Glb, NoMesh, Skinned, Fallback, MasterCompile, GlossFailed, GlossNoneChecked };

inline constexpr std::uint16_t importBlockBit(ImportBlock b) {
    return static_cast<std::uint16_t>(1u << static_cast<unsigned>(b));
}

struct ImportVerdict {
    bool save = false;
    std::uint16_t reasons = 0;  // importBlockBit of every guard that failed
};

// Clean only when every guard passed. Slots with none of them checked is a fault (nothing was guarded); a mesh with no
// slots at all is not a gloss fault.
inline ImportVerdict importVerdict(const ImportGuards& g) {
    std::uint16_t r = 0;
    if (!g.glbOk) r |= importBlockBit(ImportBlock::Glb);
    if (g.meshes <= 0) r |= importBlockBit(ImportBlock::NoMesh);
    if (g.skinned > 0) r |= importBlockBit(ImportBlock::Skinned);
    if (g.fallbackShort > 0) r |= importBlockBit(ImportBlock::Fallback);
    if (g.masterCompileErrors > 0) r |= importBlockBit(ImportBlock::MasterCompile);
    if (g.glossFailed > 0) r |= importBlockBit(ImportBlock::GlossFailed);
    if (g.glossSlots > 0 && g.glossChecked == 0) r |= importBlockBit(ImportBlock::GlossNoneChecked);
    return ImportVerdict{r == 0, r};
}

inline const char* importBlockReason(ImportBlock b) {
    switch (b) {
    case ImportBlock::Glb: return "the file breaks the asset rules";
    case ImportBlock::NoMesh: return "no static mesh came out of the file";
    case ImportBlock::Skinned: return "a mesh is skinned; a prop must not be";
    case ImportBlock::Fallback: return "a kit mesh's fallback keeps under 90% of its triangles";
    case ImportBlock::MasterCompile: return "a prop master has compile errors";
    case ImportBlock::GlossFailed: return "a material fails the gloss guard";
    case ImportBlock::GlossNoneChecked: return "material slots, and none of them the prop's own to guard";
    }
    return "unknown";
}

// The importer's steps, in the order it runs them. Everything from SetAsideEarlier on runs only on a clean verdict:
// the earlier import's package files are copied aside, deleted, confirmed gone, the file is imported in place and saved,
// and only then are the copies dropped.
enum class ImportStep : std::uint8_t {
    CheckFile,
    ImportStaged,
    Guards,
    SetAsideEarlier,
    DeleteEarlier,
    ConfirmGone,
    Place,
    Save,
    DropSetAside
};
inline constexpr int kImportStepCount = 9;

inline constexpr int importStepIndex(ImportStep s) { return static_cast<int>(s); }

// Whether a run that fails at `failedAt` puts the set-aside copies back: every failure after they were made and before
// they are dropped (a short delete, an earlier asset still there, a failed import in place, a failed save).
inline bool importPutsBack(ImportStep failedAt) {
    return importStepIndex(failedAt) > importStepIndex(ImportStep::SetAsideEarlier) &&
           importStepIndex(failedAt) < importStepIndex(ImportStep::DropSetAside);
}

// Whether the importer may delete or save anything.
inline bool importMayTouchDisk(const ImportVerdict& v) { return v.save && v.reasons == 0; }

// A failed save's undo, per file the save may write (each saved package's .uasset, .umap, .uexp and .ubulk, listed
// before the save): one that was there before is put back from its copy, even if the save removed it; one that was
// not there before but is now is removed; one never there is left.
enum class SaveUndo : std::uint8_t { Leave, PutBack, Remove };

inline SaveUndo importSaveUndo(bool existedBefore, bool existsNow) {
    if (existedBefore) return SaveUndo::PutBack;
    return existsNow ? SaveUndo::Remove : SaveUndo::Leave;
}

} // namespace ftcore
