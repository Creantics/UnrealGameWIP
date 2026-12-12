// Settings: defaults, JSON text with clamping, and the menu's rules.

#include "ftcore/Settings.h"
#include "ftcore/StoryRunner.h"
#include "ftcore/StoryDatabase.h"

#include "AllocCounter.h"

#include <ostream> // doctest prints std::string_view through operator<<
#include <doctest/doctest.h>

#include <cstring>
#include <string>

using namespace ftcore;

TEST_CASE("settings defaults") {
    const Settings s;
    CHECK(s.textSpeed == TextSpeed::Normal);
    CHECK(s.textCharsPerSecond() == 45.f);
    CHECK_FALSE(s.autoAdvance);
    CHECK(s.skipMode == SkipMode::Seen);
    CHECK(s.master == 1.f);
    CHECK(s.defenceAssist == DefenceAssist::Off);
    CHECK(s.subtitleSize == SubtitleSize::Medium);
    CHECK(s.subtitleScale() == 1.f);
    CHECK_FALSE(s.reduceFlashes);
    CHECK_FALSE(s.qteAutoComplete);
    CHECK_FALSE(s.holdToggle);
    CHECK_FALSE(s.skipChoices);
    CHECK_FALSE(s.stickFlicks);
    CHECK(s.aimAssist);
    CHECK(s.uiFirstUse == 0u);
    CHECK(s.hudScale == 100);
    CHECK(s.hudSafeMargin == 0); // on a PC the screen's edge is all there is
    CHECK(s.showBasicControls == ShowBasicControls::FirstFights); // the teaching's own rule, as before the setting

    Settings t;
    t.textSpeed = TextSpeed::Instant;
    CHECK(t.textCharsPerSecond() == 0.f);
    t.textSpeed = TextSpeed::Slow;
    CHECK(t.textCharsPerSecond() < s.textCharsPerSecond());
    t.textSpeed = TextSpeed::Fast;
    CHECK(t.textCharsPerSecond() > s.textCharsPerSecond());
    t.subtitleSize = SubtitleSize::Small;
    CHECK(t.subtitleScale() < 1.f);
    t.subtitleSize = SubtitleSize::Large;
    CHECK(t.subtitleScale() > 1.f);
}

TEST_CASE("settings round-trip through JSON") {
    Settings s;
    s.textSpeed = TextSpeed::Fast;
    s.autoAdvance = true;
    s.autoDelay = 2.75f;
    s.skipMode = SkipMode::All;
    s.master = 0.3f;
    s.music = 0.f;
    s.voice = 0.7f;
    s.sfx = 0.1f;
    s.defenceAssist = DefenceAssist::Wide;
    s.subtitleSize = SubtitleSize::Large;
    s.reduceFlashes = true;
    s.qteAutoComplete = true;
    s.holdToggle = true;
    s.skipChoices = true;
    s.stickFlicks = true;
    s.aimAssist = false;
    s.cameraPreset = CameraPresetId::Close;
    s.uiFirstUse = 0xA5u;
    s.hudScale = 120;
    s.hudSafeMargin = 7;
    s.showBasicControls = ShowBasicControls::Never;
    const std::string text = encodeSettings(s);
    CHECK(text.find("\"version\":1") != std::string::npos);

    Settings out;
    std::string err;
    REQUIRE_MESSAGE(decodeSettings(text, out, &err), err);
    CHECK(out == s);

    Settings defaults;
    REQUIRE(decodeSettings(encodeSettings(defaults), out, &err));
    CHECK(out == defaults);
}

TEST_CASE("settings: missing and wrong-typed fields keep their defaults") {
    Settings out;
    out.textSpeed = TextSpeed::Instant; // overwritten by the decode, not left over
    out.master = 0.2f;
    std::string err;
    REQUIRE_MESSAGE(decodeSettings(R"({"version":1})", out, &err), err);
    CHECK(out == Settings{});

    out.master = 0.2f;
    REQUIRE(decodeSettings(R"({"version":1,"textSpeed":"fast","autoAdvance":1,"autoDelay":"x","master":true,
                              "music":0.5,"future":{"a":[1,2]}})", out, &err));
    CHECK(out.textSpeed == TextSpeed::Normal);
    CHECK_FALSE(out.autoAdvance);
    CHECK(out.autoDelay == Settings{}.autoDelay);
    CHECK(out.master == 1.f);
    CHECK(out.music == 0.5f);

    REQUIRE(decodeSettings(R"({"version":1,"holdToggle":true,"skipChoices":"yes"})", out, &err));
    CHECK_FALSE(out.qteAutoComplete);
    CHECK(out.holdToggle);
    CHECK_FALSE(out.skipChoices);
}

TEST_CASE("settings: out-of-range values are clamped") {
    Settings out;
    std::string err;
    REQUIRE_MESSAGE(decodeSettings(R"({"version":1,"textSpeed":9,"skipMode":-4,"autoDelay":99,"master":2.5,
                                       "music":-1,"voice":1e9,"sfx":0.25,"defenceAssist":5,"subtitleSize":7})",
                                   out, &err),
                    err);
    CHECK(out.textSpeed == TextSpeed::Instant);   // past the last: the last
    CHECK(out.skipMode == Settings{}.skipMode);   // negative: the default
    CHECK(out.autoDelay == Settings::kMaxAutoDelay);
    CHECK(out.master == 1.f);
    CHECK(out.music == 0.f);
    CHECK(out.voice == 1.f);
    CHECK(out.sfx == 0.25f);
    CHECK(out.defenceAssist == DefenceAssist::Wide);
    CHECK(out.subtitleSize == SubtitleSize::Large);

    REQUIRE(decodeSettings(R"({"version":1,"autoDelay":0.01})", out, &err));
    CHECK(out.autoDelay == Settings::kMinAutoDelay);

    Settings wild;
    wild.master = -3.f;
    wild.autoDelay = 1000.f;
    wild.textSpeed = static_cast<TextSpeed>(200);
    clampSettings(wild);
    CHECK(wild.master == 0.f);
    CHECK(wild.autoDelay == Settings::kMaxAutoDelay);
    CHECK(wild.textSpeed == TextSpeed::Instant);
}

TEST_CASE("settings: bad text and versions are refused and leave the value alone") {
    Settings keep;
    keep.sfx = 0.4f;
    const char* bad[] = {
        "", "garbage", "[]", "null", "{}",
        R"({"version":"1"})", R"({"version":1.5})", R"({"version":0})", R"({"version":2})", R"({"version":-1})",
        R"({"textSpeed":1})", R"({"version":1)",
    };
    for (const char* text : bad) {
        Settings out = keep;
        std::string err;
        INFO(text);
        CHECK_FALSE(decodeSettings(text, out, &err));
        CHECK_FALSE(err.empty());
        CHECK(out == keep);
    }
    Settings out;
    CHECK_FALSE(decodeSettings("{", out, nullptr)); // no error sink: must not crash
}

TEST_CASE("settings menu: moving, stepping and cycling") {
    Settings s;
    SettingsMenu m;
    CHECK(m.selected() == SettingsRow::TextSpeed);
    CHECK(m.press(s, SettingsKey::Up) == SettingsAction::None); // top: no wrap

    // Right steps without wrapping.
    CHECK(m.press(s, SettingsKey::Right) == SettingsAction::Changed);
    CHECK(s.textSpeed == TextSpeed::Fast);
    CHECK(m.press(s, SettingsKey::Right) == SettingsAction::Changed);
    CHECK(s.textSpeed == TextSpeed::Instant);
    CHECK(m.press(s, SettingsKey::Right) == SettingsAction::None);
    // Confirm wraps.
    CHECK(m.press(s, SettingsKey::Confirm) == SettingsAction::Changed);
    CHECK(s.textSpeed == TextSpeed::Slow);
    CHECK(m.press(s, SettingsKey::Left) == SettingsAction::None); // already the first
    CHECK(s.textSpeed == TextSpeed::Slow);

    CHECK(m.press(s, SettingsKey::Down) == SettingsAction::Moved);
    CHECK(m.selected() == SettingsRow::AutoAdvance);
    CHECK(m.press(s, SettingsKey::Confirm) == SettingsAction::Changed); // toggles
    CHECK(s.autoAdvance);
    CHECK(m.press(s, SettingsKey::Left) == SettingsAction::Changed);   // Left sets it off
    CHECK_FALSE(s.autoAdvance);
    CHECK(m.press(s, SettingsKey::Left) == SettingsAction::None);
    CHECK(m.press(s, SettingsKey::Right) == SettingsAction::Changed);  // Right sets it on
    CHECK(s.autoAdvance);

    // Down to the end: Back closes, and the last row has no row below it.
    for (std::uint32_t i = 2; i < kSettingsRowCount; ++i) CHECK(m.press(s, SettingsKey::Down) == SettingsAction::Moved);
    CHECK(m.selected() == SettingsRow::Back);
    CHECK(m.press(s, SettingsKey::Down) == SettingsAction::None);
    CHECK(m.press(s, SettingsKey::Left) == SettingsAction::None);
    CHECK(m.press(s, SettingsKey::Confirm) == SettingsAction::Close);
}

TEST_CASE("settings menu: sliders step by a tenth and stop at their ends") {
    Settings s;
    s.master = 0.f;
    SettingsMenu m;
    m.select(SettingsRow::Master);
    for (int i = 0; i < 10; ++i) CHECK(m.press(s, SettingsKey::Right) == SettingsAction::Changed);
    CHECK(s.master == 1.f); // exactly, not 0.99999
    CHECK(m.press(s, SettingsKey::Right) == SettingsAction::None);
    CHECK(m.press(s, SettingsKey::Confirm) == SettingsAction::None); // a slider does not wrap
    CHECK(s.master == 1.f);
    for (int i = 0; i < 10; ++i) CHECK(m.press(s, SettingsKey::Left) == SettingsAction::Changed);
    CHECK(s.master == 0.f);
    CHECK(m.press(s, SettingsKey::Left) == SettingsAction::None);

    // A stepped value survives the JSON round trip bit for bit.
    s.music = 0.f;
    for (int i = 0; i < 3; ++i) adjustSetting(s, SettingsRow::Music, 1, false);
    Settings out;
    REQUIRE(decodeSettings(encodeSettings(s), out, nullptr));
    CHECK(out.music == s.music);
    CHECK(out == s);

    // The auto-advance delay moves in quarter seconds within its limits.
    m.select(SettingsRow::AutoDelay);
    s.autoDelay = 1.5f;
    CHECK(m.press(s, SettingsKey::Right) == SettingsAction::Changed);
    CHECK(s.autoDelay == 1.75f);
    for (int i = 0; i < 40; ++i) m.press(s, SettingsKey::Right);
    CHECK(s.autoDelay == Settings::kMaxAutoDelay);
    for (int i = 0; i < 40; ++i) m.press(s, SettingsKey::Left);
    CHECK(s.autoDelay == Settings::kMinAutoDelay);
}

TEST_CASE("settings menu: every row has a label and a value, and every enum row cycles") {
    Settings s;
    SettingsMenu m;
    char value[32];
    for (std::uint32_t i = 0; i < kSettingsRowCount; ++i) {
        const SettingsRow row = static_cast<SettingsRow>(i);
        CHECK(std::strlen(settingsRowLabel(row)) > 0);
        const std::size_t n = settingsRowValue(s, row, value, sizeof value);
        CHECK(n == std::strlen(value));
        CHECK((n == 0) == (row == SettingsRow::Back));
    }
    CHECK(std::strlen(settingsRowLabel(static_cast<SettingsRow>(200))) == 0);

    settingsRowValue(s, SettingsRow::Master, value, sizeof value);
    CHECK(std::string(value) == "100%");
    settingsRowValue(s, SettingsRow::Music, value, sizeof value);
    CHECK(std::string(value) == "80%");
    settingsRowValue(s, SettingsRow::AutoDelay, value, sizeof value);
    CHECK(std::string(value) == "1.50 s");
    settingsRowValue(s, SettingsRow::TextSpeed, value, sizeof value);
    CHECK(std::string(value) == "Normal");

    // A tiny buffer is cut and terminated, not overrun.
    char tiny[4];
    CHECK(settingsRowValue(s, SettingsRow::TextSpeed, tiny, sizeof tiny) == 3);
    CHECK(std::string(tiny) == "Nor");
    CHECK(settingsRowValue(s, SettingsRow::TextSpeed, tiny, 0) == 0);

    // Confirm on each enum row comes back round to where it started.
    for (SettingsRow row : {SettingsRow::TextSpeed, SettingsRow::SkipMode, SettingsRow::DefenceAssist, SettingsRow::SubtitleSize}) {
        const Settings before = s;
        m.select(row);
        int presses = 0;
        do {
            CHECK(m.press(s, SettingsKey::Confirm) == SettingsAction::Changed);
            ++presses;
        } while (!(s == before) && presses < 10);
        CHECK(presses >= 2);
        CHECK(presses <= 4);
    }
}

TEST_CASE("settings menu: a click selects the row, then steps or cycles it") {
    Settings s;
    SettingsMenu m;
    CHECK(m.click(s, SettingsRow::ReduceFlashes, 1) == SettingsAction::Changed);
    CHECK(m.selected() == SettingsRow::ReduceFlashes);
    CHECK(s.reduceFlashes);
    CHECK(m.click(s, SettingsRow::ReduceFlashes, -1) == SettingsAction::Changed); // left half: off
    CHECK_FALSE(s.reduceFlashes);
    CHECK(m.click(s, SettingsRow::Back, 1) == SettingsAction::Close);
    CHECK(m.click(s, static_cast<SettingsRow>(99), 1) == SettingsAction::None);
    CHECK(m.selected() == SettingsRow::Back);
}

TEST_CASE("settings menu: the assist option rows toggle their switches") {
    Settings s;
    SettingsMenu m;
    CHECK(m.click(s, SettingsRow::QteAutoComplete, 1) == SettingsAction::Changed);
    CHECK(s.qteAutoComplete);
    CHECK(m.click(s, SettingsRow::HoldToggle, 1) == SettingsAction::Changed);
    CHECK(s.holdToggle);
    CHECK(m.click(s, SettingsRow::SkipChoices, 1) == SettingsAction::Changed);
    CHECK(s.skipChoices);
    char value[32];
    settingsRowValue(s, SettingsRow::QteAutoComplete, value, sizeof value);
    CHECK(std::string(value) == "Auto-complete");
    settingsRowValue(s, SettingsRow::HoldToggle, value, sizeof value);
    CHECK(std::string(value) == "Press once");
    CHECK(m.click(s, SettingsRow::HoldToggle, -1) == SettingsAction::Changed);
    CHECK_FALSE(s.holdToggle);
    settingsRowValue(s, SettingsRow::HoldToggle, value, sizeof value);
    CHECK(std::string(value) == "Hold down");
}

TEST_CASE("settings menu: stick flicks are off by default and the row toggles them") {
    Settings s;
    CHECK_FALSE(s.stickFlicks);
    SettingsMenu m;
    char value[32];
    settingsRowValue(s, SettingsRow::StickFlicks, value, sizeof value);
    CHECK(std::string(value) == "Off");
    CHECK(std::string(settingsRowLabel(SettingsRow::StickFlicks)) == "Stick flicks");
    CHECK(m.click(s, SettingsRow::StickFlicks, 1) == SettingsAction::Changed);
    CHECK(s.stickFlicks);
    settingsRowValue(s, SettingsRow::StickFlicks, value, sizeof value);
    CHECK(std::string(value) == "On");
    // An old file without the field keeps it off.
    Settings out;
    out.stickFlicks = true;
    REQUIRE(decodeSettings(R"({"version":1})", out, nullptr));
    CHECK_FALSE(out.stickFlicks);
    // The row sits above Camera shake, Lock framing, Camera, HUD scale, HUD safe margin, Basic controls and Back.
    CHECK(static_cast<std::uint32_t>(SettingsRow::StickFlicks) + 16u == kSettingsRowCount);
}

TEST_CASE("settings menu: camera shake is full by default, steps by a tenth down to 0, and saves") {
    Settings s;
    CHECK(s.cameraShake == 1.f);
    SettingsMenu m;
    char value[32];
    CHECK(std::string(settingsRowLabel(SettingsRow::CameraShake)) == "Camera shake");
    settingsRowValue(s, SettingsRow::CameraShake, value, sizeof value);
    CHECK(std::string(value) == "100%");
    CHECK(m.click(s, SettingsRow::CameraShake, 1) == SettingsAction::None); // already full
    for (int i = 0; i < 10; ++i) CHECK(m.click(s, SettingsRow::CameraShake, -1) == SettingsAction::Changed);
    CHECK(s.cameraShake == 0.f);
    CHECK(m.click(s, SettingsRow::CameraShake, -1) == SettingsAction::None);
    settingsRowValue(s, SettingsRow::CameraShake, value, sizeof value);
    CHECK(std::string(value) == "0%");
    // Off survives a save; an old file without the field reads full; out of range clamps.
    Settings out;
    REQUIRE(decodeSettings(encodeSettings(s), out, nullptr));
    CHECK(out.cameraShake == 0.f);
    CHECK(out == s);
    REQUIRE(decodeSettings(R"({"version":1})", out, nullptr));
    CHECK(out.cameraShake == 1.f);
    REQUIRE(decodeSettings(R"({"version":1,"cameraShake":7})", out, nullptr));
    CHECK(out.cameraShake == 1.f);
    REQUIRE(decodeSettings(R"({"version":1,"cameraShake":-2})", out, nullptr));
    CHECK(out.cameraShake == 0.f);
    // The row sits above Lock framing, Camera, HUD scale, HUD safe margin, Basic controls and Back.
    CHECK(static_cast<std::uint32_t>(SettingsRow::CameraShake) + 15u == kSettingsRowCount);
}

TEST_CASE("settings menu: HUD scale runs 80% to 130% in tens, 100% by default, and saves") {
    Settings s;
    SettingsMenu m;
    char value[32];
    CHECK(std::string(settingsRowLabel(SettingsRow::HudScale)) == "HUD scale");
    settingsRowValue(s, SettingsRow::HudScale, value, sizeof value);
    CHECK(std::string(value) == "100%");
    for (int i = 0; i < 3; ++i) CHECK(m.click(s, SettingsRow::HudScale, 1) == SettingsAction::Changed);
    CHECK(s.hudScale == 130);
    CHECK(m.click(s, SettingsRow::HudScale, 1) == SettingsAction::None); // a slider stops at its end
    CHECK(m.press(s, SettingsKey::Confirm) == SettingsAction::None);    // and never wraps
    for (int i = 0; i < 5; ++i) CHECK(m.click(s, SettingsRow::HudScale, -1) == SettingsAction::Changed);
    CHECK(s.hudScale == 80);
    CHECK(m.click(s, SettingsRow::HudScale, -1) == SettingsAction::None);
    settingsRowValue(s, SettingsRow::HudScale, value, sizeof value);
    CHECK(std::string(value) == "80%");
    Settings out;
    REQUIRE(decodeSettings(encodeSettings(s), out, nullptr));
    CHECK(out.hudScale == 80);
    CHECK(out == s);
    // An old file reads 100%; out of range clamps; between the steps rounds to the nearest.
    REQUIRE(decodeSettings(R"({"version":1})", out, nullptr));
    CHECK(out.hudScale == 100);
    REQUIRE(decodeSettings(R"({"version":1,"hudScale":400})", out, nullptr));
    CHECK(out.hudScale == 130);
    REQUIRE(decodeSettings(R"({"version":1,"hudScale":-9000000000})", out, nullptr));
    CHECK(out.hudScale == 80);
    REQUIRE(decodeSettings(R"({"version":1,"hudScale":96})", out, nullptr));
    CHECK(out.hudScale == 100);
    // The row sits under Camera and above HUD safe margin, Basic controls and Back.
    CHECK(static_cast<std::uint32_t>(SettingsRow::HudScale) == static_cast<std::uint32_t>(SettingsRow::CameraPreset) + 1u);
    CHECK(static_cast<std::uint32_t>(SettingsRow::HudScale) + 12u == kSettingsRowCount);
}

TEST_CASE("settings menu: HUD safe margin runs 0% to 10% in ones, 0% by default, and saves") {
    Settings s;
    CHECK(s.hudSafeMargin == 0);
    SettingsMenu m;
    char value[32];
    CHECK(std::string(settingsRowLabel(SettingsRow::HudSafeMargin)) == "HUD safe margin");
    settingsRowValue(s, SettingsRow::HudSafeMargin, value, sizeof value);
    CHECK(std::string(value) == "0%");
    CHECK(m.click(s, SettingsRow::HudSafeMargin, -1) == SettingsAction::None); // a slider stops at its end
    for (int i = 1; i <= 10; ++i) {
        CHECK(m.click(s, SettingsRow::HudSafeMargin, 1) == SettingsAction::Changed);
        CHECK(s.hudSafeMargin == i); // steps of 1%
    }
    CHECK(m.click(s, SettingsRow::HudSafeMargin, 1) == SettingsAction::None);
    m.select(SettingsRow::HudSafeMargin);
    CHECK(m.press(s, SettingsKey::Confirm) == SettingsAction::None); // and never wraps back to 0
    CHECK(s.hudSafeMargin == 10);
    settingsRowValue(s, SettingsRow::HudSafeMargin, value, sizeof value);
    CHECK(std::string(value) == "10%");
    CHECK(m.press(s, SettingsKey::Left) == SettingsAction::Changed);
    CHECK(s.hudSafeMargin == 9);
    // Saved: the value comes back from the text.
    Settings out;
    REQUIRE(decodeSettings(encodeSettings(s), out, nullptr));
    CHECK(out.hudSafeMargin == 9);
    CHECK(out == s);
    CHECK(encodeSettings(s).find("\"hudSafeMargin\":9") != std::string::npos);
    // An old file reads 0%; out of range clamps, in the file and in the struct.
    REQUIRE(decodeSettings(R"({"version":1})", out, nullptr));
    CHECK(out.hudSafeMargin == 0);
    REQUIRE(decodeSettings(R"({"version":1,"hudSafeMargin":25})", out, nullptr));
    CHECK(out.hudSafeMargin == 10);
    REQUIRE(decodeSettings(R"({"version":1,"hudSafeMargin":-3})", out, nullptr));
    CHECK(out.hudSafeMargin == 0);
    REQUIRE(decodeSettings(R"({"version":1,"hudSafeMargin":9000000000})", out, nullptr));
    CHECK(out.hudSafeMargin == 10);
    REQUIRE(decodeSettings(R"({"version":1,"hudSafeMargin":"5"})", out, nullptr)); // wrong type keeps the default
    CHECK(out.hudSafeMargin == 0);
    Settings wild;
    wild.hudSafeMargin = 40;
    clampSettings(wild);
    CHECK(wild.hudSafeMargin == 10);
    wild.hudSafeMargin = -1;
    clampSettings(wild);
    CHECK(wild.hudSafeMargin == 0);
    // The row sits under HUD scale and above Basic controls and Back.
    CHECK(static_cast<std::uint32_t>(SettingsRow::HudSafeMargin) == static_cast<std::uint32_t>(SettingsRow::HudScale) + 1u);
    CHECK(static_cast<std::uint32_t>(SettingsRow::HudSafeMargin) + 11u == kSettingsRowCount);
}

TEST_CASE("settings menu: basic controls default to the first fights, cycle through Always and Never, and save") {
    Settings s;
    CHECK(s.showBasicControls == ShowBasicControls::FirstFights);
    SettingsMenu m;
    char value[32];
    CHECK(std::string(settingsRowLabel(SettingsRow::ShowBasicControls)) == "Basic controls");
    settingsRowValue(s, SettingsRow::ShowBasicControls, value, sizeof value);
    CHECK(std::string(value) == "First fights");
    // Confirm (a click) cycles like the other choice rows, wrapping round.
    CHECK(m.click(s, SettingsRow::ShowBasicControls, 1) == SettingsAction::Changed);
    CHECK(s.showBasicControls == ShowBasicControls::Always);
    settingsRowValue(s, SettingsRow::ShowBasicControls, value, sizeof value);
    CHECK(std::string(value) == "Always");
    CHECK(m.press(s, SettingsKey::Confirm) == SettingsAction::Changed);
    CHECK(s.showBasicControls == ShowBasicControls::Never);
    settingsRowValue(s, SettingsRow::ShowBasicControls, value, sizeof value);
    CHECK(std::string(value) == "Never");
    CHECK(m.press(s, SettingsKey::Confirm) == SettingsAction::Changed);
    CHECK(s.showBasicControls == ShowBasicControls::FirstFights);
    // Left and Right step and stop at the ends.
    CHECK(m.press(s, SettingsKey::Left) == SettingsAction::None);
    CHECK(m.press(s, SettingsKey::Right) == SettingsAction::Changed);
    CHECK(m.press(s, SettingsKey::Right) == SettingsAction::Changed);
    CHECK(m.press(s, SettingsKey::Right) == SettingsAction::None);
    CHECK(s.showBasicControls == ShowBasicControls::Never);
    // Saved: every value comes back from the text, written as its number.
    for (ShowBasicControls v : {ShowBasicControls::FirstFights, ShowBasicControls::Always, ShowBasicControls::Never}) {
        CAPTURE(static_cast<int>(v));
        Settings t;
        t.showBasicControls = v;
        Settings out;
        REQUIRE(decodeSettings(encodeSettings(t), out, nullptr));
        CHECK(out.showBasicControls == v);
        CHECK(out == t);
    }
    CHECK(encodeSettings(s).find("\"showBasicControls\":2") != std::string::npos);
    // An old file keeps the first fights; a bad saved value clamps (past the last: Never; negative or the wrong type:
    // the default), in the file and in the struct.
    Settings out;
    REQUIRE(decodeSettings(R"({"version":1})", out, nullptr));
    CHECK(out.showBasicControls == ShowBasicControls::FirstFights);
    REQUIRE(decodeSettings(R"({"version":1,"showBasicControls":1})", out, nullptr));
    CHECK(out.showBasicControls == ShowBasicControls::Always);
    REQUIRE(decodeSettings(R"({"version":1,"showBasicControls":7})", out, nullptr));
    CHECK(out.showBasicControls == ShowBasicControls::Never);
    REQUIRE(decodeSettings(R"({"version":1,"showBasicControls":-1})", out, nullptr));
    CHECK(out.showBasicControls == ShowBasicControls::FirstFights);
    REQUIRE(decodeSettings(R"({"version":1,"showBasicControls":"never"})", out, nullptr));
    CHECK(out.showBasicControls == ShowBasicControls::FirstFights);
    REQUIRE(decodeSettings(R"({"version":1,"showBasicControls":1.5})", out, nullptr));
    CHECK(out.showBasicControls == ShowBasicControls::FirstFights);
    Settings wild;
    wild.showBasicControls = static_cast<ShowBasicControls>(9);
    clampSettings(wild);
    CHECK(wild.showBasicControls == ShowBasicControls::Never);
    // The row sits under HUD safe margin, above the access rows and Back.
    CHECK(static_cast<std::uint32_t>(SettingsRow::ShowBasicControls) ==
          static_cast<std::uint32_t>(SettingsRow::HudSafeMargin) + 1u);
    CHECK(static_cast<std::uint32_t>(SettingsRow::ShowBasicControls) + 10u == kSettingsRowCount);
    CHECK(kSettingsRowCount == 31u);
}

TEST_CASE("settings: the fight HUD's first-use bits survive a save; a bad value reads as nothing taught") {
    Settings s;
    s.uiFirstUse = 0xFFFFFFFFu;
    Settings out;
    REQUIRE(decodeSettings(encodeSettings(s), out, nullptr));
    CHECK(out.uiFirstUse == 0xFFFFFFFFu);
    REQUIRE(decodeSettings(R"({"version":1})", out, nullptr));
    CHECK(out.uiFirstUse == 0u);
    REQUIRE(decodeSettings(R"({"version":1,"uiFirstUse":-3})", out, nullptr));
    CHECK(out.uiFirstUse == 0u);
    REQUIRE(decodeSettings(R"({"version":1,"uiFirstUse":4294967296})", out, nullptr));
    CHECK(out.uiFirstUse == 0u);
    REQUIRE(decodeSettings(R"({"version":1,"uiFirstUse":"all"})", out, nullptr));
    CHECK(out.uiFirstUse == 0u);
}

TEST_CASE("settings: option flags mirror the assist switches") {
    Settings s;
    s.holdToggle = true;
    const auto flags = settingsOptionFlags(s);
    REQUIRE(flags.size() == 3);
    CHECK(std::string(flags[0].id) == "F_SYS_OPT_QTE_AUTOCOMPLETE");
    CHECK_FALSE(flags[0].on);
    CHECK(std::string(flags[1].id) == "F_SYS_OPT_HOLD_TOGGLE");
    CHECK(flags[1].on);
    CHECK(std::string(flags[2].id) == "F_SYS_OPT_SKIP_CHOICES");
    CHECK_FALSE(flags[2].on);
}

TEST_CASE("settings: option flags set the story's flags when it declares them, and are ignored when not") {
    StoryBuilder b;
    b.beginChapter("01", "One");
    b.beginScene("SC-X", "X");
    b.addFlag("F_SYS_OPT_QTE_AUTOCOMPLETE", FlagValue::boolean(false));
    b.addFlag("F_SYS_OPT_HOLD_TOGGLE", FlagValue::boolean(false));
    b.line("A", "", "Hello.");
    b.end();
    StoryDatabase db;
    std::string err;
    REQUIRE_MESSAGE(b.finish(db, &err), err);
    StoryRunner r(&db);

    Settings s;
    s.qteAutoComplete = true;
    s.skipChoices = true;
    int applied = 0;
    for (const OptionFlag& f : settingsOptionFlags(s))
        if (r.setFlag(f.id, FlagValue::boolean(f.on))) ++applied;
    CHECK(applied == 2); // the story has no F_SYS_OPT_SKIP_CHOICES
    CHECK(r.flag("F_SYS_OPT_QTE_AUTOCOMPLETE") == FlagValue::boolean(true));
    CHECK(r.flag("F_SYS_OPT_HOLD_TOGGLE") == FlagValue::boolean(false));
}

TEST_CASE("settings menu allocates nothing") {
    Settings s;
    SettingsMenu m;
    char value[32];
    const bool counting = ftcore_test::allocHookInstalled();
    const auto before = ftcore_test::allocStats().count;
    std::size_t total = 0;
    for (int round = 0; round < 200; ++round) {
        for (SettingsKey k : {SettingsKey::Down, SettingsKey::Right, SettingsKey::Confirm, SettingsKey::Left, SettingsKey::Up})
            m.press(s, k);
        total += settingsRowValue(s, m.selected(), value, sizeof value);
        total += std::strlen(settingsRowLabel(m.selected()));
    }
    const auto after = ftcore_test::allocStats().count;
    CHECK(total > 0);
    if (counting) CHECK(after == before);
}

TEST_CASE("settings menu: aim assist is on by default, sits under Defence window assist, toggles and saves") {
    Settings s;
    CHECK(s.aimAssist);
    SettingsMenu m;
    char value[32];
    CHECK(std::string(settingsRowLabel(SettingsRow::AimAssist)) == "Aim assist");
    settingsRowValue(s, SettingsRow::AimAssist, value, sizeof value);
    CHECK(std::string(value) == "On");
    CHECK(m.click(s, SettingsRow::AimAssist, 1) == SettingsAction::Changed);
    CHECK_FALSE(s.aimAssist);
    settingsRowValue(s, SettingsRow::AimAssist, value, sizeof value);
    CHECK(std::string(value) == "Off");
    Settings out;
    REQUIRE(decodeSettings(encodeSettings(s), out, nullptr));
    CHECK_FALSE(out.aimAssist);
    CHECK(out == s);
    // An old file without the field keeps it on.
    REQUIRE(decodeSettings(R"({"version":1})", out, nullptr));
    CHECK(out.aimAssist);
    CHECK(static_cast<std::uint32_t>(SettingsRow::AimAssist) == static_cast<std::uint32_t>(SettingsRow::DefenceAssist) + 1u);
    CHECK(kSettingsRowCount == 31u);
}

TEST_CASE("settings menu: lock framing is on by default, sits under Camera shake, toggles and saves") {
    Settings s;
    CHECK(s.lockFraming);
    SettingsMenu m;
    char value[32];
    CHECK(std::string(settingsRowLabel(SettingsRow::LockFraming)) == "Lock framing");
    settingsRowValue(s, SettingsRow::LockFraming, value, sizeof value);
    CHECK(std::string(value) == "On");
    CHECK(m.click(s, SettingsRow::LockFraming, 1) == SettingsAction::Changed);
    CHECK_FALSE(s.lockFraming);
    settingsRowValue(s, SettingsRow::LockFraming, value, sizeof value);
    CHECK(std::string(value) == "Off");
    Settings out;
    REQUIRE(decodeSettings(encodeSettings(s), out, nullptr));
    CHECK_FALSE(out.lockFraming);
    CHECK(out == s);
    // An old file without the field keeps it on.
    REQUIRE(decodeSettings(R"({"version":1})", out, nullptr));
    CHECK(out.lockFraming);
    CHECK(static_cast<std::uint32_t>(SettingsRow::LockFraming) == static_cast<std::uint32_t>(SettingsRow::CameraShake) + 1u);
    CHECK(static_cast<std::uint32_t>(SettingsRow::Back) + 1u == kSettingsRowCount);
}

TEST_CASE("settings menu: the camera preset is Classic by default, sits under Lock framing, steps to Close and saves") {
    Settings s;
    CHECK(s.cameraPreset == CameraPresetId::Classic);
    SettingsMenu m;
    char value[32];
    CHECK(std::string(settingsRowLabel(SettingsRow::CameraPreset)) == "Camera");
    settingsRowValue(s, SettingsRow::CameraPreset, value, sizeof value);
    CHECK(std::string(value) == "Classic");
    CHECK(m.click(s, SettingsRow::CameraPreset, 1) == SettingsAction::Changed);
    CHECK(s.cameraPreset == CameraPresetId::Close);
    settingsRowValue(s, SettingsRow::CameraPreset, value, sizeof value);
    CHECK(std::string(value) == "Close");
    Settings out;
    REQUIRE(decodeSettings(encodeSettings(s), out, nullptr));
    CHECK(out.cameraPreset == CameraPresetId::Close);
    CHECK(out == s);
    // Two values: a step past Close without wrap stays, with it goes round to Classic.
    CHECK_FALSE(adjustSetting(s, SettingsRow::CameraPreset, 1, false));
    CHECK(adjustSetting(s, SettingsRow::CameraPreset, 1, true));
    CHECK(s.cameraPreset == CameraPresetId::Classic);
    // An old file without the field loads as Classic; a corrupt number (past the last, or under 0) is Classic too,
    // the default lens, never the last one.
    out.cameraPreset = CameraPresetId::Close;
    REQUIRE(decodeSettings(R"({"version":1})", out, nullptr));
    CHECK(out.cameraPreset == CameraPresetId::Classic);
    out.cameraPreset = CameraPresetId::Close;
    REQUIRE(decodeSettings(R"({"version":1,"cameraPreset":9})", out, nullptr));
    CHECK(out.cameraPreset == CameraPresetId::Classic);
    out.cameraPreset = CameraPresetId::Close;
    REQUIRE(decodeSettings(R"({"version":1,"cameraPreset":-1})", out, nullptr));
    CHECK(out.cameraPreset == CameraPresetId::Classic);
    REQUIRE(decodeSettings(R"({"version":1,"cameraPreset":1})", out, nullptr));
    CHECK(out.cameraPreset == CameraPresetId::Close);
    Settings bad;
    bad.cameraPreset = static_cast<CameraPresetId>(9);
    clampSettings(bad);
    CHECK(bad.cameraPreset == CameraPresetId::Classic);
    bad.cameraPreset = CameraPresetId::Close;
    clampSettings(bad);
    CHECK(bad.cameraPreset == CameraPresetId::Close);
    CHECK(static_cast<std::uint32_t>(SettingsRow::CameraPreset) == static_cast<std::uint32_t>(SettingsRow::LockFraming) + 1u);
    CHECK(static_cast<std::uint32_t>(SettingsRow::HudScale) == static_cast<std::uint32_t>(SettingsRow::CameraPreset) + 1u);
}

TEST_CASE("settings: the access rows (text size, colours, reduce motion, button prompts) default, step, save and clamp") {
    Settings s;
    CHECK(s.textScale == 100);
    CHECK(s.uiTextScale() == doctest::Approx(1.f));
    CHECK(s.palette == UiPalette::Default);
    CHECK_FALSE(s.reduceMotion);
    CHECK(s.glyphMode == UiGlyphMode::Auto);
    // They sit after Basic controls, in this order, the last above Back.
    CHECK(static_cast<std::uint32_t>(SettingsRow::TextScale) == static_cast<std::uint32_t>(SettingsRow::ShowBasicControls) + 1u);
    CHECK(static_cast<std::uint32_t>(SettingsRow::Palette) == static_cast<std::uint32_t>(SettingsRow::TextScale) + 1u);
    CHECK(static_cast<std::uint32_t>(SettingsRow::ReduceMotion) == static_cast<std::uint32_t>(SettingsRow::Palette) + 1u);
    CHECK(static_cast<std::uint32_t>(SettingsRow::GlyphMode) == static_cast<std::uint32_t>(SettingsRow::ReduceMotion) + 1u);
    CHECK(static_cast<std::uint32_t>(SettingsRow::GlyphMode) + 6u == kSettingsRowCount);

    char value[24];
    CHECK(std::string(settingsRowLabel(SettingsRow::TextScale)) == "Text size");
    settingsRowValue(s, SettingsRow::TextScale, value, sizeof value);
    CHECK(std::string(value) == "100%");
    // Text size is a slider: no step below 100% or above 200%, in steps of 10, even with wrap.
    CHECK_FALSE(adjustSetting(s, SettingsRow::TextScale, -1, true));
    for (int i = 0; i < 10; ++i) CHECK(adjustSetting(s, SettingsRow::TextScale, 1, true));
    CHECK(s.textScale == 200);
    CHECK_FALSE(adjustSetting(s, SettingsRow::TextScale, 1, true));
    settingsRowValue(s, SettingsRow::TextScale, value, sizeof value);
    CHECK(std::string(value) == "200%");
    CHECK(s.uiTextScale() == doctest::Approx(2.f));

    // Colours go round all five with Confirm.
    SettingsMenu m;
    m.select(SettingsRow::Palette);
    const char* names[] = {"Protanopia", "Deuteranopia", "Tritanopia", "High contrast", "Default"};
    for (const char* n : names) {
        CHECK(m.press(s, SettingsKey::Confirm) == SettingsAction::Changed);
        settingsRowValue(s, SettingsRow::Palette, value, sizeof value);
        CHECK(std::string(value) == n);
    }
    CHECK(m.press(s, SettingsKey::Left) == SettingsAction::None); // at Default: Left stops

    m.select(SettingsRow::ReduceMotion);
    CHECK(m.press(s, SettingsKey::Right) == SettingsAction::Changed);
    CHECK(s.reduceMotion);
    m.select(SettingsRow::GlyphMode);
    CHECK(m.press(s, SettingsKey::Right) == SettingsAction::Changed);
    settingsRowValue(s, SettingsRow::GlyphMode, value, sizeof value);
    CHECK(std::string(value) == "Keyboard");
    CHECK(m.press(s, SettingsKey::Right) == SettingsAction::Changed);
    settingsRowValue(s, SettingsRow::GlyphMode, value, sizeof value);
    CHECK(std::string(value) == "Controller");
    CHECK(m.press(s, SettingsKey::Right) == SettingsAction::None);
    CHECK(m.press(s, SettingsKey::Confirm) == SettingsAction::Changed); // wraps to Last used
    CHECK(s.glyphMode == UiGlyphMode::Auto);

    // A save keeps them.
    s.palette = UiPalette::Tritan;
    s.glyphMode = UiGlyphMode::Pad;
    Settings out;
    REQUIRE(decodeSettings(encodeSettings(s), out, nullptr));
    CHECK(out == s);
    CHECK(encodeSettings(s).find("\"textScale\":200") != std::string::npos);
    CHECK(encodeSettings(s).find("\"reduceMotion\":true") != std::string::npos);

    // An old file keeps the defaults; values out of range are clamped onto the steps.
    REQUIRE(decodeSettings(R"({"version":1})", out, nullptr));
    CHECK(out.textScale == 100);
    CHECK(out.palette == UiPalette::Default);
    CHECK_FALSE(out.reduceMotion);
    CHECK(out.glyphMode == UiGlyphMode::Auto);
    REQUIRE(decodeSettings(R"({"version":1,"textScale":95,"palette":9,"glyphMode":7,"reduceMotion":1})", out, nullptr));
    CHECK(out.textScale == 100);
    CHECK(out.palette == UiPalette::HighContrast);
    CHECK(out.glyphMode == UiGlyphMode::Pad);
    CHECK_FALSE(out.reduceMotion); // not a boolean: the default
    REQUIRE(decodeSettings(R"({"version":1,"textScale":205})", out, nullptr));
    CHECK(out.textScale == 200);
    REQUIRE(decodeSettings(R"({"version":1,"textScale":133})", out, nullptr));
    CHECK(out.textScale == 130);
    REQUIRE(decodeSettings(R"({"version":1,"textScale":"big"})", out, nullptr));
    CHECK(out.textScale == 100);
    Settings wild;
    wild.textScale = -40;
    wild.palette = static_cast<UiPalette>(200);
    wild.glyphMode = static_cast<UiGlyphMode>(9);
    clampSettings(wild);
    CHECK(wild.textScale == 100);
    CHECK(wild.palette == UiPalette::HighContrast);
    CHECK(wild.glyphMode == UiGlyphMode::Pad);
}

TEST_CASE("settings: the subtitle size is the text size times the subtitle row, within 0.85..2.0") {
    Settings s;
    CHECK(s.subtitleTextScale() == doctest::Approx(1.f));
    s.subtitleSize = SubtitleSize::Small;
    CHECK(s.subtitleTextScale() == doctest::Approx(Settings::kMinSubtitleScale));
    s.subtitleSize = SubtitleSize::Large;
    CHECK(s.subtitleTextScale() == doctest::Approx(1.3f));
    s.textScale = 150;
    CHECK(s.subtitleTextScale() == doctest::Approx(1.95f));
    s.textScale = 200;
    CHECK(s.subtitleTextScale() == doctest::Approx(Settings::kMaxSubtitleScale)); // 2.6 held at 2.0
    s.subtitleSize = SubtitleSize::Medium;
    CHECK(s.subtitleTextScale() == doctest::Approx(2.f));
    s.subtitleSize = SubtitleSize::Small;
    CHECK(s.subtitleTextScale() == doctest::Approx(1.7f));
}

TEST_CASE("settings screen: every row but Back is in exactly one section; sections are in order and named") {
    std::uint32_t perGroup[kSettingsGroupCount] = {};
    for (std::uint32_t i = 0; i < kSettingsRowCount; ++i) {
        const auto row = static_cast<SettingsRow>(i);
        const auto g = static_cast<std::uint32_t>(settingsRowGroup(row));
        REQUIRE(g < kSettingsGroupCount);
        if (row != SettingsRow::Back) ++perGroup[g];
        char value[24];
        CHECK(std::strlen(settingsRowLabel(row)) > 0);
        CHECK((settingsRowValue(Settings{}, row, value, sizeof value) == 0) == (row == SettingsRow::Back));
    }
    std::uint32_t total = 0;
    for (std::uint32_t g = 0; g < kSettingsGroupCount; ++g) {
        CHECK(perGroup[g] > 0); // no empty section
        CHECK(std::strlen(settingsGroupLabel(static_cast<SettingsGroup>(g))) > 0);
        total += perGroup[g];
    }
    CHECK(total + 1u == kSettingsRowCount);
    CHECK(settingsRowGroup(SettingsRow::TextScale) == SettingsGroup::Access);
    CHECK(settingsRowGroup(SettingsRow::Palette) == SettingsGroup::Access);
    CHECK(settingsRowGroup(SettingsRow::ReduceMotion) == SettingsGroup::Access);
    CHECK(settingsRowGroup(SettingsRow::GlyphMode) == SettingsGroup::Play);
    CHECK(std::string(settingsGroupLabel(static_cast<SettingsGroup>(99))).empty());
}

TEST_CASE("settings: the access rows and sections allocate nothing") {
    const bool counting = ftcore_test::allocHookInstalled();
    const auto before = ftcore_test::allocStats().count;
    Settings s;
    SettingsMenu m;
    char value[24];
    for (std::uint32_t i = 0; i < kSettingsRowCount; ++i) {
        const auto row = static_cast<SettingsRow>(i);
        (void)settingsRowGroup(row);
        (void)settingsRowValue(s, row, value, sizeof value);
    }
    for (SettingsRow row : {SettingsRow::TextScale, SettingsRow::Palette, SettingsRow::ReduceMotion, SettingsRow::GlyphMode}) {
        m.select(row);
        (void)m.press(s, SettingsKey::Right);
        (void)m.press(s, SettingsKey::Confirm);
    }
    (void)s.subtitleTextScale();
    if (counting) CHECK(ftcore_test::allocStats().count == before);
}

TEST_CASE("settings screen: Up / Down walk the rows section by section, Back last, and the walk is its own inverse") {
    std::uint32_t lastGroup = 0;
    bool seen[kSettingsRowCount] = {};
    for (std::uint32_t i = 0; i < kSettingsRowCount; ++i) {
        const SettingsRow row = settingsScreenRow(i);
        CHECK(settingsScreenIndex(row) == i);
        REQUIRE(static_cast<std::uint32_t>(row) < kSettingsRowCount);
        CHECK_FALSE(seen[static_cast<std::uint32_t>(row)]);
        seen[static_cast<std::uint32_t>(row)] = true;
        if (row == SettingsRow::Back) {
            CHECK(i + 1u == kSettingsRowCount);
            continue;
        }
        const auto g = static_cast<std::uint32_t>(settingsRowGroup(row));
        CHECK(g >= lastGroup); // sections never come back
        lastGroup = g;
    }
    CHECK(settingsScreenRow(kSettingsRowCount + 5u) == SettingsRow::Back);
    CHECK(settingsScreenRow(0) == SettingsRow::TextSpeed);

    // Text ends at Skip choices; Down goes on to the first Sound row.
    Settings s;
    SettingsMenu m;
    m.select(SettingsRow::SkipChoices);
    CHECK(m.press(s, SettingsKey::Down) == SettingsAction::Moved);
    CHECK(m.selected() == SettingsRow::Master);
    CHECK(m.press(s, SettingsKey::Up) == SettingsAction::Moved);
    CHECK(m.selected() == SettingsRow::SkipChoices);
    // Display goes on from Basic controls to the window, resolution and language rows (row 2.10).
    m.select(SettingsRow::ShowBasicControls);
    CHECK(m.press(s, SettingsKey::Down) == SettingsAction::Moved);
    CHECK(m.selected() == SettingsRow::WindowMode);
    CHECK(m.press(s, SettingsKey::Down) == SettingsAction::Moved);
    CHECK(m.selected() == SettingsRow::Resolution);
    CHECK(m.press(s, SettingsKey::Down) == SettingsAction::Moved);
    CHECK(m.selected() == SettingsRow::Language);
    // Text size sits in Access, after Subtitle size and its neighbours, not after the display rows.
    CHECK(m.press(s, SettingsKey::Down) == SettingsAction::Moved);
    CHECK(settingsRowGroup(m.selected()) == SettingsGroup::Access);
    CHECK(m.selected() == SettingsRow::SubtitleSize);
    m.select(SettingsRow::Back);
    CHECK(m.press(s, SettingsKey::Down) == SettingsAction::None);
    CHECK(m.press(s, SettingsKey::Up) == SettingsAction::Moved);
    CHECK(m.selected() == SettingsRow::ReduceMotion);
}

TEST_CASE("settings: window mode, resolution and language rows (row 2.10)") {
    Settings s;
    CHECK(s.windowMode == WindowMode::AsLaunched);
    CHECK(s.resolution == 0);
    CHECK(s.language == 0);
    char value[24];
    settingsRowValue(s, SettingsRow::Resolution, value, sizeof value);
    CHECK(std::string(value) == "As launched");

    // Each steps, stops at its ends without wrap, wraps round with it.
    CHECK(adjustSetting(s, SettingsRow::WindowMode, 1, false));
    CHECK(s.windowMode == WindowMode::Windowed);
    CHECK(adjustSetting(s, SettingsRow::WindowMode, -1, false));
    CHECK(s.windowMode == WindowMode::AsLaunched);
    CHECK_FALSE(adjustSetting(s, SettingsRow::WindowMode, -1, false));
    CHECK(adjustSetting(s, SettingsRow::WindowMode, -1, true));
    CHECK(s.windowMode == WindowMode::Fullscreen);

    for (int i = 1; i < kSettingsResolutionCount; ++i) CHECK(adjustSetting(s, SettingsRow::Resolution, 1, false));
    CHECK(s.resolution == kSettingsResolutionCount - 1);
    CHECK_FALSE(adjustSetting(s, SettingsRow::Resolution, 1, false));
    settingsRowValue(s, SettingsRow::Resolution, value, sizeof value);
    CHECK(std::string(value) == "3840 x 2160");
    CHECK(settingsValueKey(s, SettingsRow::Resolution) == nullptr); // a size is a number, not a word
    CHECK(adjustSetting(s, SettingsRow::Resolution, 1, true));
    CHECK(s.resolution == 0);
    CHECK(settingsResolution(3).width == 1920);
    CHECK(settingsResolution(3).height == 1080);
    CHECK(settingsResolution(0).width == 0);
    CHECK(settingsResolution(99).width == 0);

    CHECK(std::string(settingsLanguageCulture(0)).empty()); // as launched: -UiCulture=, else the system's
    CHECK(adjustSetting(s, SettingsRow::Language, 1, false));
    CHECK(std::string(settingsLanguageCulture(s.language)) == "en");
    CHECK(std::string(settingsLanguageCulture(-1)).empty());

    CHECK(settingsRowGroup(SettingsRow::WindowMode) == SettingsGroup::Display);
    CHECK(settingsRowGroup(SettingsRow::Resolution) == SettingsGroup::Display);
    CHECK(settingsRowGroup(SettingsRow::Language) == SettingsGroup::Display);
    CHECK(settingsRowGroup(SettingsRow::Rebind) == SettingsGroup::Play);
}

TEST_CASE("settings: the new rows round-trip, and a file without them keeps the defaults") {
    Settings s;
    s.windowMode = WindowMode::Borderless;
    s.resolution = 3;
    s.language = 1;
    Settings back;
    REQUIRE(decodeSettings(encodeSettings(s), back, nullptr));
    CHECK(back == s);

    Settings old;
    REQUIRE(decodeSettings(R"({"version":1,"textScale":120})", old, nullptr));
    CHECK(old.textScale == 120);
    CHECK(old.windowMode == WindowMode::AsLaunched);
    CHECK(old.resolution == 0);
    CHECK(old.language == 0);

    Settings wild;
    REQUIRE(decodeSettings(R"({"version":1,"windowMode":9,"resolution":-4,"language":77})", wild, nullptr));
    CHECK(wild.windowMode == WindowMode::Fullscreen);
    CHECK(wild.resolution == 0);
    CHECK(wild.language == kSettingsLanguageCount - 1);
}

TEST_CASE("settings menu: the Rebind row steps its action and asks for a key") {
    Settings s;
    const Settings before = s;
    SettingsMenu m;
    m.select(SettingsRow::Rebind);
    CHECK(m.rebindAction() == InputAction::Interact);
    CHECK(m.press(s, SettingsKey::Right) == SettingsAction::Changed);
    CHECK(m.rebindAction() == InputAction::Run);
    CHECK(m.press(s, SettingsKey::Left) == SettingsAction::Changed);
    CHECK(m.rebindAction() == InputAction::Interact);
    for (std::size_t i = 0; i < kInputActionCount; ++i) m.press(s, SettingsKey::Right); // round the whole list
    CHECK(m.rebindAction() == InputAction::Interact);
    CHECK(m.press(s, SettingsKey::Confirm) == SettingsAction::Rebind);
    CHECK(m.selected() == SettingsRow::Rebind);
    CHECK(s == before); // the row stores no setting
    CHECK(std::string(settingsRebindPromptKey()) == "settings.rebind.press");
    // The first action wraps back to the last.
    SettingsMenu w;
    w.select(SettingsRow::Rebind);
    while (w.rebindAction() != InputAction::MoveForward) w.press(s, SettingsKey::Right);
    w.press(s, SettingsKey::Left);
    CHECK(w.rebindAction() == InputAction::Special);
}