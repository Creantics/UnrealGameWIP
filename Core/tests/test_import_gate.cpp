// Import gate: a prop import saves (or deletes an earlier import) only when every guard has passed (written before the code).
#include "ftcore/ImportGate.h"

#include "AllocCounter.h"

#include <doctest/doctest.h>

#include <cstring>
#include <initializer_list>

using namespace ftcore;

namespace {

ImportGuards clean() {
    ImportGuards g;
    g.glbOk = true;
    g.meshes = 1;
    g.glossSlots = 2;
    g.glossChecked = 2;
    return g;
}

bool only(const ImportVerdict& v, ImportBlock b) { return !v.save && v.reasons == importBlockBit(b); }

} // namespace

TEST_CASE("import gate: every guard clean saves, with no reason") {
    const ImportVerdict v = importVerdict(clean());
    CHECK(v.save);
    CHECK(v.reasons == 0);
}

TEST_CASE("import gate: each failing guard alone blocks the save and names itself") {
    ImportGuards g = clean();
    g.glbOk = false;
    CHECK(only(importVerdict(g), ImportBlock::Glb));
    g = clean();
    g.meshes = 0;
    CHECK(only(importVerdict(g), ImportBlock::NoMesh));
    g = clean();
    g.skinned = 1;
    CHECK(only(importVerdict(g), ImportBlock::Skinned));
    g = clean();
    g.fallbackShort = 1;
    CHECK(only(importVerdict(g), ImportBlock::Fallback));
    g = clean();
    g.masterCompileErrors = 3;
    CHECK(only(importVerdict(g), ImportBlock::MasterCompile));
    g = clean();
    g.glossFailed = 1;
    CHECK(only(importVerdict(g), ImportBlock::GlossFailed));
    g = clean();
    g.glossChecked = 0;
    CHECK(only(importVerdict(g), ImportBlock::GlossNoneChecked));
}

TEST_CASE("import gate: two failing guards set both reasons") {
    ImportGuards g = clean();
    g.skinned = 1;
    g.glossFailed = 2;
    const ImportVerdict v = importVerdict(g);
    CHECK_FALSE(v.save);
    CHECK(v.reasons == (importBlockBit(ImportBlock::Skinned) | importBlockBit(ImportBlock::GlossFailed)));
}

TEST_CASE("import gate: no static mesh blocks even when every other guard is clean") {
    ImportGuards g = clean();
    g.meshes = 0;
    g.glossSlots = 0;
    g.glossChecked = 0;
    CHECK(only(importVerdict(g), ImportBlock::NoMesh));
}

TEST_CASE("import gate: slots with none checked block; no slots at all is no gloss fault") {
    ImportGuards g = clean();
    g.glossSlots = 3;
    g.glossChecked = 0;
    CHECK(only(importVerdict(g), ImportBlock::GlossNoneChecked));
    g.glossSlots = 0;
    CHECK(importVerdict(g).save);
}

TEST_CASE("import gate: an earlier import is deleted only after a clean verdict, and the save comes last") {
    // The order the wrapper follows: every guard before any save and before -Fresh deletes.
    CHECK(importStepIndex(ImportStep::Guards) < importStepIndex(ImportStep::DeleteEarlier));
    CHECK(importStepIndex(ImportStep::Guards) < importStepIndex(ImportStep::Save));
    CHECK(importStepIndex(ImportStep::ImportStaged) < importStepIndex(ImportStep::Guards));
    CHECK(importStepIndex(ImportStep::DeleteEarlier) < importStepIndex(ImportStep::Save));
    CHECK(importStepIndex(ImportStep::DropSetAside) == kImportStepCount - 1);
    CHECK(importStepIndex(ImportStep::Save) < importStepIndex(ImportStep::DropSetAside));
    CHECK(importMayTouchDisk(importVerdict(clean())));
    ImportGuards g = clean();
    g.glossFailed = 1;
    CHECK_FALSE(importMayTouchDisk(importVerdict(g)));
}

TEST_CASE("import gate: the earlier files are set aside before the delete and put back on every failure after it") {
    CHECK(importStepIndex(ImportStep::Guards) < importStepIndex(ImportStep::SetAsideEarlier));
    CHECK(importStepIndex(ImportStep::SetAsideEarlier) < importStepIndex(ImportStep::DeleteEarlier));
    CHECK(importStepIndex(ImportStep::DeleteEarlier) < importStepIndex(ImportStep::ConfirmGone));
    CHECK(importStepIndex(ImportStep::ConfirmGone) < importStepIndex(ImportStep::Place));
    for (const ImportStep s : {ImportStep::DeleteEarlier, ImportStep::ConfirmGone, ImportStep::Place, ImportStep::Save})
        CHECK(importPutsBack(s));
    for (const ImportStep s : {ImportStep::CheckFile, ImportStep::ImportStaged, ImportStep::Guards, ImportStep::SetAsideEarlier,
                               ImportStep::DropSetAside})
        CHECK_FALSE(importPutsBack(s));
}

TEST_CASE("import gate: a failed save puts back every file it overwrote and removes every file it made") {
    CHECK(importSaveUndo(true, true) == SaveUndo::PutBack);
    CHECK(importSaveUndo(true, false) == SaveUndo::PutBack);
    CHECK(importSaveUndo(false, true) == SaveUndo::Remove);
    CHECK(importSaveUndo(false, false) == SaveUndo::Leave);
}

TEST_CASE("import gate: every reason has its text") {
    for (const ImportBlock b : {ImportBlock::Glb, ImportBlock::NoMesh, ImportBlock::Skinned, ImportBlock::Fallback,
                                ImportBlock::MasterCompile, ImportBlock::GlossFailed, ImportBlock::GlossNoneChecked}) {
        const char* t = importBlockReason(b);
        REQUIRE(t != nullptr);
        CHECK(std::strlen(t) > 0);
    }
}

TEST_CASE("import gate: a verdict allocates nothing") {
    const ftcore_test::AllocStats before = ftcore_test::allocStats();
    const ImportVerdict v = importVerdict(clean());
    const ftcore_test::AllocStats after = ftcore_test::allocStats();
    CHECK(v.save);
    CHECK(after.count == before.count);
}
