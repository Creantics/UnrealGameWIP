// Delete guard: a path may be deleted only when it is absolute and strictly under an absolute root (invented paths only).
#include "ftcore/DeleteGuard.h"

#include "AllocCounter.h"

#include <doctest/doctest.h>

using namespace ftcore;

namespace {
constexpr const char* kRoot = "D:/proj/Saved/FTImportSetAside";
}

TEST_CASE("delete guard: a path under the root may be deleted") {
    CHECK(deletePathAllowed("D:/proj/Saved/FTImportSetAside/P01_save_20261204", kRoot));
    CHECK(deletePathAllowed("D:/proj/Saved/FTImportSetAside/P01_save/0.uasset", kRoot));
    CHECK(deletePathAllowed("D:\\proj\\Saved\\FTImportSetAside\\P01", kRoot));         // either separator
    CHECK(deletePathAllowed("d:/PROJ/saved/ftimportsetaside/P01", kRoot));             // letters without case
    CHECK(deletePathAllowed("D:/proj/Saved/FTImportSetAside/P01", "D:/proj/Saved/FTImportSetAside/"));
}

TEST_CASE("delete guard: an empty or relative path is never deleted (it would be the working folder)") {
    CHECK_FALSE(deletePathAllowed("", kRoot));
    CHECK_FALSE(deletePathAllowed("", ""));  // a set-aside that never began: no folder and no root
    CHECK_FALSE(deletePathAllowed("P01_save", kRoot));
    CHECK_FALSE(deletePathAllowed("Saved/FTImportSetAside/P01", kRoot));
    CHECK_FALSE(deletePathAllowed("../../../proj/Saved/FTImportSetAside/P01", kRoot));
    CHECK_FALSE(deletePathAllowed("D:", kRoot));
}

TEST_CASE("delete guard: the root must be absolute too") {
    CHECK_FALSE(deletePathAllowed("D:/proj/Saved/FTImportSetAside/P01", ""));
    CHECK_FALSE(deletePathAllowed("D:/proj/Saved/FTImportSetAside/P01", "Saved/FTImportSetAside"));
    CHECK_FALSE(deletePathAllowed("/P01", "/"));  // the root "/" is the whole drive: nothing is under it
    CHECK_FALSE(deletePathAllowed("D:/proj", "D:/"));  // nor "D:/"
    CHECK_FALSE(deletePathAllowed("D:/proj", "D:"));   // "D:" is the drive's current folder, a relative root
}

TEST_CASE("delete guard: the root itself is never deleted") {
    CHECK_FALSE(deletePathAllowed(kRoot, kRoot));
    CHECK_FALSE(deletePathAllowed("D:/proj/Saved/FTImportSetAside/", kRoot));
    CHECK_FALSE(deletePathAllowed("D:/proj/Saved/FTImportSetAside//", kRoot));
    CHECK_FALSE(deletePathAllowed("D:/proj/Saved", kRoot));
}

TEST_CASE("delete guard: a sibling sharing the root's name as a prefix is not under it") {
    CHECK_FALSE(deletePathAllowed("D:/proj/Saved/FTImportSetAsideX/P01", kRoot));
    CHECK_FALSE(deletePathAllowed("D:/proj/Saved/FTImportSetAside.bak", kRoot));
    CHECK_FALSE(deletePathAllowed("E:/proj/Saved/FTImportSetAside/P01", kRoot));
    CHECK_FALSE(deletePathAllowed("D:/prox/Saved/FTImportSetAside/P01", kRoot));  // another folder on the same drive, same length
}

TEST_CASE("delete guard: a dot segment never passes, in the path or the root") {
    CHECK_FALSE(deletePathAllowed("D:/proj/Saved/FTImportSetAside/../../Content", kRoot));
    CHECK_FALSE(deletePathAllowed("D:/proj/Saved/FTImportSetAside/./P01", kRoot));
    CHECK_FALSE(deletePathAllowed("D:/proj/Saved/FTImportSetAside/..", kRoot));
    CHECK_FALSE(deletePathAllowed("D:/proj/Saved/FTImportSetAside/P01", "D:/proj/x/../Saved/FTImportSetAside"));
    CHECK(deletePathAllowed("D:/proj/Saved/FTImportSetAside/a..b", kRoot));  // dots inside a name are a name
}

TEST_CASE("delete guard: a map file and its set-aside copy under the maps folder") {
    constexpr const char* kMaps = "D:/proj/Content/Maps";
    CHECK(deletePathAllowed("D:/proj/Content/Maps/World_Massing.umap", kMaps));
    CHECK(deletePathAllowed("D:/proj/Content/Maps/World_Massing.umap.ftold", kMaps));
    CHECK(deletePathAllowed("D:/proj/Content/Maps/Sub/World_Grey.umap", kMaps));
    CHECK_FALSE(deletePathAllowed("D:/proj/Content/Maps", kMaps));
    CHECK_FALSE(deletePathAllowed("D:/proj/Content/Maps.umap", kMaps));
    CHECK_FALSE(deletePathAllowed("D:/proj/Content/Props/P01.uasset", kMaps));
    // An empty map file made full: the engine's working folder, outside the maps folder.
    CHECK_FALSE(deletePathAllowed("E:/Engine/Binaries/Win64/", kMaps));
    CHECK_FALSE(deletePathAllowed(".ftold", kMaps));
}

TEST_CASE("delete guard: judging allocates nothing") {
    const ftcore_test::AllocStats before = ftcore_test::allocStats();
    const bool a = deletePathAllowed("D:/proj/Saved/FTImportSetAside/P01", kRoot);
    const bool b = deletePathAllowed("", kRoot);
    const ftcore_test::AllocStats after = ftcore_test::allocStats();
    CHECK(a);
    CHECK_FALSE(b);
    CHECK(after.count == before.count);
}
