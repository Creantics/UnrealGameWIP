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

TEST_CASE("delete guard: a garment or rig package file and its set-aside copy under Content") {
    // The garment set-aside and the rig's moved clip: package files made full, judged against the full Content folder.
    constexpr const char* kContent = "D:/proj/Content";
    CHECK(deletePathAllowed("D:/proj/Content/Characters/Shared/Materials/Garment/M_FTGarment.uasset", kContent));
    CHECK(deletePathAllowed("D:/proj/Content/Characters/Shared/Materials/Garment/M_FTGarment.uasset.ftold", kContent));
    CHECK(deletePathAllowed("D:/proj/Content/Combat/BeatAnims/Lead/lead_jab.uasset", kContent));
    CHECK_FALSE(deletePathAllowed("D:/proj/Content/", "D:/proj/Content/"));  // the Content folder itself
    // A package file as the engine first gives it (relative to the engine's binaries) is refused until it is made full.
    CHECK_FALSE(deletePathAllowed("../../../../../proj/Content/Characters/M_FTGarment.uasset", kContent));
    // An empty package name gives an empty file and ".ftold" alone: both refused.
    CHECK_FALSE(deletePathAllowed("", kContent));
    CHECK_FALSE(deletePathAllowed(".ftold", kContent));
    // A package mounted outside the project's Content (an engine or plugin folder) is not under it.
    CHECK_FALSE(deletePathAllowed("E:/Engine/Content/Animation/Old.uasset", kContent));
    CHECK_FALSE(deletePathAllowed("D:/proj/Plugins/FTLook/Content/Old.uasset", kContent));
    CHECK_FALSE(deletePathAllowed("D:/proj/ContentOld/Old.uasset", kContent));
}

TEST_CASE("still guard: an eye still's own .png file under its own folder") {
    constexpr const char* kOut = "D:/prod/round_s2/";
    CHECK(stillDeleteAllowed("D:/prod/round_s2/ko_land1.png", "D:/prod/round_s2"));
    CHECK(stillDeleteAllowed("D:\\prod\\round_s2\\ko_land1.png", "D:\\prod\\round_s2"));
    CHECK(stillDeleteAllowed("D:/prod/round_s2/still_high.PNG", kOut));  // letters without case
    CHECK(stillDeleteAllowed("D:/prod/round_s2/sub/eye_2.png", kOut));   // a later eye's name with a folder under the root
    CHECK(stillDeleteAllowed("/prod/round_s2/a.png", "/prod/round_s2"));  // a rooted path
}

TEST_CASE("still guard: an empty, relative or whole-drive still is never deleted") {
    CHECK_FALSE(stillDeleteAllowed("", ""));                       // no -WorldEyeShot: no file, no folder
    CHECK_FALSE(stillDeleteAllowed("ko_land1.png", ""));           // a bare name: the working folder's file
    CHECK_FALSE(stillDeleteAllowed("round_s2/ko_land1.png", "round_s2"));
    CHECK_FALSE(stillDeleteAllowed("D:ko_land1.png", "D:"));       // the drive's current folder
    CHECK_FALSE(stillDeleteAllowed("D:/ko_land1.png", "D:"));      // a still at a drive's top: the root "D:" is no root
    CHECK_FALSE(stillDeleteAllowed("/ko_land1.png", ""));
}

TEST_CASE("still guard: only a named .png file, never a folder or another kind of file") {
    constexpr const char* kOut = "D:/prod/round_s2";
    CHECK_FALSE(stillDeleteAllowed("D:/prod/round_s2", kOut));             // the folder itself
    CHECK_FALSE(stillDeleteAllowed("D:/prod/round_s2/", kOut));
    CHECK_FALSE(stillDeleteAllowed("D:/prod/round_s2/.png", kOut));        // no name before the extension
    CHECK_FALSE(stillDeleteAllowed("D:/prod/round_s2/s2b_note.txt", kOut));
    CHECK_FALSE(stillDeleteAllowed("D:/prod/round_s2/ue_ko_land1.log", kOut));
    CHECK_FALSE(stillDeleteAllowed("D:/prod/round_s2/ko_land1.png.bak", kOut));
    CHECK_FALSE(stillDeleteAllowed("D:/prod/round_s2/ko_land1png", kOut));
    CHECK_FALSE(stillDeleteAllowed("D:/prod/round_s2/eyes.png/", kOut));   // a folder named like a still
}

TEST_CASE("still guard: a later eye's name may not leave the first still's folder") {
    constexpr const char* kOut = "D:/prod/round_s2";
    CHECK_FALSE(stillDeleteAllowed("D:/prod/round_s2/../round_s1/ko_ctl1.png", kOut));
    CHECK_FALSE(stillDeleteAllowed("D:/prod/round_s2/./a.png", kOut));
    CHECK_FALSE(stillDeleteAllowed("D:/prod/round_s1/ko_ctl1.png", kOut));
    CHECK_FALSE(stillDeleteAllowed("D:/prod/round_s2x/a.png", kOut));
    CHECK_FALSE(stillDeleteAllowed("D:/prod/round_s2/a.png", "D:/prod/x/../round_s2"));
}

TEST_CASE("delete guard: judging allocates nothing") {
    const ftcore_test::AllocStats before = ftcore_test::allocStats();
    const bool a = deletePathAllowed("D:/proj/Saved/FTImportSetAside/P01", kRoot);
    const bool b = deletePathAllowed("", kRoot);
    const bool c = stillDeleteAllowed("D:/prod/round_s2/ko_land1.png", "D:/prod/round_s2");
    const bool d = stillDeleteAllowed("", "");
    const ftcore_test::AllocStats after = ftcore_test::allocStats();
    CHECK(a);
    CHECK_FALSE(b);
    CHECK(c);
    CHECK_FALSE(d);
    CHECK(after.count == before.count);
}
