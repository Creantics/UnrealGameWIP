cmake_minimum_required(VERSION 3.24)
project(ForgottenThirdCore LANGUAGES CXX)

# ftcore: game logic as plain C++20. No Unreal headers, no exceptions, no RTTI.
# Unreal compiles the same sources through Source/ForgottenCore (one wrapper .cpp per file here).

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC)
    # CMake adds /EHsc to every target; exceptions are set per target below instead.
    string(REPLACE "/EHsc" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
endif()

option(FTCORE_BUILD_TESTS "Build ftcore unit tests" ON)
option(FTCORE_WERROR "Treat warnings in ftcore and its tests as errors" OFF)

add_library(ftcore_warnings INTERFACE)
if(MSVC)
    target_compile_options(ftcore_warnings INTERFACE /W4 /permissive- /utf-8)
    if(FTCORE_WERROR)
        target_compile_options(ftcore_warnings INTERFACE /WX)
    endif()
else()
    target_compile_options(ftcore_warnings INTERFACE -Wall -Wextra -Wpedantic -Wshadow)
    if(FTCORE_WERROR)
        target_compile_options(ftcore_warnings INTERFACE -Werror)
    endif()
endif()

add_library(ftcore STATIC
    src/AssetManifest.cpp
    src/StoryCast.cpp
    src/AudioCues.cpp
    src/Backlog.cpp
    src/UiGlyphs.cpp
    src/UiStyle.cpp
    src/UiStroke.cpp
    src/UiViews.cpp
    src/UiBudget.cpp
    src/UiEventMarks.cpp
    src/UiFirstUse.cpp
    src/UiHudFit.cpp
    src/UiLone.cpp
    src/UiExplore.cpp
    src/UiSpecial.cpp
    src/UiPartyScreen.cpp
    src/Banter.cpp
    src/Battle.cpp
    src/BattleCamera.cpp
    src/Calibration.cpp
    src/ComboGenerator.cpp
    src/ActionButton.cpp
    src/ComboSequence.cpp
    src/Conductor.cpp
    src/Cutscene.cpp
    src/SpecialCine.cpp
    src/DefenceTimeline.cpp
    src/WeakPoint.cpp
    src/Dialogue.cpp
    src/DialogueLoop.cpp
    src/Emotion.cpp
    src/Encounter.cpp
    src/FightRoute.cpp
    src/ArenaLineup.cpp
    src/StoryFights.cpp
    src/Explore.cpp
    src/FieldGoals.cpp
    src/SetPieces.cpp
    src/FieldPatrols.cpp
    src/ArenaRewards.cpp
    src/WorldLayout.cpp
    src/SceneStart.cpp
    src/Crowd.cpp
    src/NpcMemory.cpp
    src/NpcMemorySave.cpp
    src/NpcPlaces.cpp
    src/CrowdGraph.cpp
    src/CrowdTuning.cpp
    src/CrowdV2.cpp
    src/CrowdV2Graph.cpp
    src/CrowdV2Tuning.cpp
    src/Terrain.cpp
    src/MassingPlan.cpp
    src/MassingProps.cpp
    src/MassingDress.cpp
    src/MassingLayout.cpp
    src/WindowInterior.cpp
    src/WindowFacade.cpp
    src/BayCount.cpp
    src/SurfaceWeather.cpp
    src/DemoBoot.cpp
    src/SurfaceJoints.cpp
    src/FrameStats.cpp
    src/BenchPath.cpp
    src/LightPicker.cpp
    src/NightLook.cpp
    src/FarSigns.cpp
    src/HeroCorner.cpp
    src/HeroFarBank.cpp
    src/Weather.cpp
    src/StillCam.cpp
    src/RainFall.cpp
    src/RainCover.cpp
    src/GlassSurface.cpp
    src/PropGloss.cpp
    src/DayLook.cpp
    src/DayShade.cpp
    src/Backdrop.cpp
    src/StandIns.cpp
    src/TreeMeshes.cpp
    src/LawnSheet.cpp
    src/BuildingLots.cpp
    src/FacadeGrammar.cpp
    src/BlockGen.cpp
    src/BlockCheck.cpp
    src/TerrainPocket.cpp
    src/SeaAccess.cpp
    src/Storm.cpp
    src/ParkedCarLook.cpp
    src/RoadDecals.cpp
    src/ShopFront.cpp
    src/WorldClock.cpp
    src/WorldChecks.cpp
    src/Roads.cpp
    src/Interior.cpp
    src/WaterBodies.cpp
    src/WetPrints.cpp
    src/RoadGraph.cpp
    src/CityPlacer.cpp
    src/OuterPlaces.cpp
    src/SurfaceTable.cpp
    src/HairCardSpec.cpp
    src/Overworld.cpp
    src/Face.cpp
    src/FaceDirection.cpp
    src/FaceImport.cpp
    src/GameplayPlan.cpp
    src/Guard.cpp
    src/Glb.cpp
    src/Json.cpp
    src/Loudness.cpp
    src/FightAnimator.cpp
    src/Traversal.cpp
    src/Slide.cpp
    src/MoveTuning.cpp
    src/DodgeRoll.cpp
    src/VehicleDrive.cpp
    src/VehicleRules.cpp
    src/MiniMap.cpp
    src/MapOverlay.cpp
    src/MapLook.cpp
    src/SignScript.cpp
    src/LedgeHang.cpp
    src/Locomotion.cpp
    src/Mini.cpp
    src/UiText.cpp
    src/PartyTrail.cpp
    src/PathFollow.cpp
    src/MusicLoop.cpp
    src/Physics.cpp
    src/Progression.cpp
    src/Qte.cpp
    src/ReadCards.cpp
    src/Seen.cpp
    src/Settings.cpp
    src/SkinDetail.cpp
    src/GarmentDetail.cpp
    src/Skip.cpp
    src/StoryDatabase.cpp
    src/StoryImport.cpp
    src/StoryRunner.cpp
    src/StubScreen.cpp
    src/SceneLook.cpp
    src/LookBody.cpp
    src/GarmentFront.cpp
    src/AnimImport.cpp
    src/LookGrade.cpp
    src/LookTable.cpp
    src/GreyNight.cpp
    src/Dress.cpp
    src/GroundRules.cpp
    src/WaterLevels.cpp
    src/SwimIn.cpp
    src/ClipBodyAlias.cpp
    src/SeaWaves.cpp
    src/StylePack.cpp
    src/StorySave.cpp
    src/StoryState.cpp
    src/StoryBridge.cpp
    src/TurnQueue.cpp
    src/Version.cpp
    src/Vfx.cpp
    src/Wav.cpp
    src/Inventory.cpp
    src/Shop.cpp
    src/ArenaFight.cpp
    src/Chairs.cpp
    src/CountLiftData.cpp
    src/LoneCarry.cpp
    src/PartnerBrain.cpp
    src/PartnerCloseStation.cpp
    src/GiftSlot.cpp
    src/LeadSwitch.cpp
    src/Hallucination.cpp
    src/Brief.cpp
    src/BriefKit.cpp
    src/LicenceRating.cpp
    src/ScarePacer.cpp
    src/FieldStrike.cpp
    src/AimStance.cpp
    src/InputBindings.cpp
    src/AttackMove.cpp
    src/FootHold.cpp
    src/FieldUnstick.cpp
    src/ReadyStance.cpp
    src/ArenaZone.cpp
    src/ArrowLane.cpp
    src/StickFlick.cpp
    src/BeatFight.cpp
    src/BeatAccess.cpp
    src/BeatBoss.cpp
    src/ArenaBoss.cpp
    src/ArenaKindCrit.cpp
    src/ArenaSoftTarget.cpp
    src/ArenaImpact.cpp
    src/ArenaLockFrame.cpp
    src/ArenaCloseFrame.cpp
    src/ArenaLook.cpp
    src/ArenaCamera.cpp
    src/CameraPreset.cpp
    src/ArenaGun.cpp
    src/StoneBearer.cpp
    src/BeatChoreo.cpp
    src/BeatMusic.cpp
    src/BeatMusicSynth.cpp
    src/BeatScreen.cpp
    src/TwistBake.cpp
    src/WorldWave.cpp
    src/WaveLook.cpp
)
target_include_directories(ftcore PUBLIC include)
target_link_libraries(ftcore PRIVATE ftcore_warnings)
# Only the library itself: doctest in the tests needs exceptions.
if(MSVC)
    target_compile_options(ftcore PRIVATE /EHs-c- /GR-)
    target_compile_definitions(ftcore PRIVATE _HAS_EXCEPTIONS=0)
else()
    target_compile_options(ftcore PRIVATE -fno-exceptions -fno-rtti)
endif()

# ftcore_place: the city building placer's command-line tool (an offline build step, not the game).
add_executable(ftcore_place tools/ftcore_place.cpp)
target_link_libraries(ftcore_place PRIVATE ftcore ftcore_warnings)
if(MSVC)
    target_compile_options(ftcore_place PRIVATE /EHs-c- /GR-)
    target_compile_definitions(ftcore_place PRIVATE _HAS_EXCEPTIONS=0)
else()
    target_compile_options(ftcore_place PRIVATE -fno-exceptions -fno-rtti)
endif()

# ftcore_layout: the lane layout's command-line tool for the private box tables (an offline build step, not the game).
add_executable(ftcore_layout tools/ftcore_layout.cpp)
target_link_libraries(ftcore_layout PRIVATE ftcore ftcore_warnings)
if(MSVC)
    target_compile_options(ftcore_layout PRIVATE /EHs-c- /GR-)
    target_compile_definitions(ftcore_layout PRIVATE _HAS_EXCEPTIONS=0)
else()
    target_compile_options(ftcore_layout PRIVATE -fno-exceptions -fno-rtti)
endif()

# ftcore_roadgraph: the road graph's command-line tool for the private street and road tables (an offline build step).
add_executable(ftcore_roadgraph tools/ftcore_roadgraph.cpp)
target_link_libraries(ftcore_roadgraph PRIVATE ftcore ftcore_warnings)
if(MSVC)
    target_compile_options(ftcore_roadgraph PRIVATE /EHs-c- /GR-)
    target_compile_definitions(ftcore_roadgraph PRIVATE _HAS_EXCEPTIONS=0)
else()
    target_compile_options(ftcore_roadgraph PRIVATE -fno-exceptions -fno-rtti)
endif()

# ftcore_blockgen: the block generator and checker for a slice of the private massing tables (an offline build step).
add_executable(ftcore_blockgen tools/ftcore_blockgen.cpp)
target_link_libraries(ftcore_blockgen PRIVATE ftcore ftcore_warnings)
if(MSVC)
    target_compile_options(ftcore_blockgen PRIVATE /EHs-c- /GR-)
    target_compile_definitions(ftcore_blockgen PRIVATE _HAS_EXCEPTIONS=0)
else()
    target_compile_options(ftcore_blockgen PRIVATE -fno-exceptions -fno-rtti)
endif()

# ftcore_ringfit: fits each place fight's ring in its room's floor pieces, for the places table's ring column (offline).
add_executable(ftcore_ringfit tools/ftcore_ringfit.cpp)
target_link_libraries(ftcore_ringfit PRIVATE ftcore ftcore_warnings)
if(MSVC)
    target_compile_options(ftcore_ringfit PRIVATE /EHs-c- /GR-)
    target_compile_definitions(ftcore_ringfit PRIVATE _HAS_EXCEPTIONS=0)
else()
    target_compile_options(ftcore_ringfit PRIVATE -fno-exceptions -fno-rtti)
endif()

# ftcore_placeclass: the places verdict, each places row classed by what its steps do with it (offline).
add_executable(ftcore_placeclass tools/ftcore_placeclass.cpp)
target_link_libraries(ftcore_placeclass PRIVATE ftcore ftcore_warnings)
if(MSVC)
    target_compile_options(ftcore_placeclass PRIVATE /EHs-c- /GR-)
    target_compile_definitions(ftcore_placeclass PRIVATE _HAS_EXCEPTIONS=0)
else()
    target_compile_options(ftcore_placeclass PRIVATE -fno-exceptions -fno-rtti)
endif()

# ftcore_pocketcheck: finds stuck pockets on a box table and its height field, before and after the plinths (offline).
add_executable(ftcore_pocketcheck tools/ftcore_pocketcheck.cpp)
target_link_libraries(ftcore_pocketcheck PRIVATE ftcore ftcore_warnings)
if(MSVC)
    target_compile_options(ftcore_pocketcheck PRIVATE /EHs-c- /GR-)
    target_compile_definitions(ftcore_pocketcheck PRIVATE _HAS_EXCEPTIONS=0)
else()
    target_compile_options(ftcore_pocketcheck PRIVATE -fno-exceptions -fno-rtti)
endif()

# ftcore_floatcheck: the float check, fix pass and span-rule rerun on a box table and its height field (offline).
add_executable(ftcore_floatcheck tools/ftcore_floatcheck.cpp)
target_link_libraries(ftcore_floatcheck PRIVATE ftcore ftcore_warnings)
if(MSVC)
    target_compile_options(ftcore_floatcheck PRIVATE /EHs-c- /GR-)
    target_compile_definitions(ftcore_floatcheck PRIVATE _HAS_EXCEPTIONS=0)
else()
    target_compile_options(ftcore_floatcheck PRIVATE -fno-exceptions -fno-rtti)
endif()

# ftcore_standincheck: the stand-ins' corridor rule on the point and street tables (an offline build guard).
add_executable(ftcore_standincheck tools/ftcore_standincheck.cpp)
target_link_libraries(ftcore_standincheck PRIVATE ftcore ftcore_warnings)
if(MSVC)
    target_compile_options(ftcore_standincheck PRIVATE /EHs-c- /GR-)
    target_compile_definitions(ftcore_standincheck PRIVATE _HAS_EXCEPTIONS=0)
else()
    target_compile_options(ftcore_standincheck PRIVATE -fno-exceptions -fno-rtti)
endif()

# ftcore_frontcount: counts what a frontage table places on a map's boxes (an offline budget estimate).
add_executable(ftcore_frontcount tools/ftcore_frontcount.cpp)
target_link_libraries(ftcore_frontcount PRIVATE ftcore ftcore_warnings)
if(MSVC)
    target_compile_options(ftcore_frontcount PRIVATE /EHs-c- /GR-)
    target_compile_definitions(ftcore_frontcount PRIVATE _HAS_EXCEPTIONS=0)
else()
    target_compile_options(ftcore_frontcount PRIVATE -fno-exceptions -fno-rtti)
endif()

# ftcore_baycount: ground-floor shop bays per street (an offline planning aid).
add_executable(ftcore_baycount tools/ftcore_baycount.cpp)
target_link_libraries(ftcore_baycount PRIVATE ftcore ftcore_warnings)
if(MSVC)
    target_compile_options(ftcore_baycount PRIVATE /EHs-c- /GR-)
    target_compile_definitions(ftcore_baycount PRIVATE _HAS_EXCEPTIONS=0)
else()
    target_compile_options(ftcore_baycount PRIVATE -fno-exceptions -fno-rtti)
endif()

# ftcore_lotplan: kit buildings on street frontage runs and the street-rule check (an offline planning aid).
add_executable(ftcore_lotplan tools/ftcore_lotplan.cpp)
target_link_libraries(ftcore_lotplan PRIVATE ftcore ftcore_warnings)
if(MSVC)
    target_compile_options(ftcore_lotplan PRIVATE /EHs-c- /GR-)
    target_compile_definitions(ftcore_lotplan PRIVATE _HAS_EXCEPTIONS=0)
else()
    target_compile_options(ftcore_lotplan PRIVATE -fno-exceptions -fno-rtti)
endif()

# ftcore_storywalk: plays a story folder through the runner with the story state bound, headless (an offline check).
add_executable(ftcore_storywalk tools/ftcore_storywalk.cpp)
target_link_libraries(ftcore_storywalk PRIVATE ftcore ftcore_warnings)
if(MSVC)
    target_compile_options(ftcore_storywalk PRIVATE /EHs-c- /GR-)
    target_compile_definitions(ftcore_storywalk PRIVATE _HAS_EXCEPTIONS=0)
else()
    target_compile_options(ftcore_storywalk PRIVATE -fno-exceptions -fno-rtti)
endif()

# ftcore_greyrooms: the grey build's rooms table checked against a boxes table (an offline build step, not the game).
add_executable(ftcore_greyrooms tools/ftcore_greyrooms.cpp)
target_link_libraries(ftcore_greyrooms PRIVATE ftcore ftcore_warnings)
if(MSVC)
    target_compile_options(ftcore_greyrooms PRIVATE /EHs-c- /GR-)
    target_compile_definitions(ftcore_greyrooms PRIVATE _HAS_EXCEPTIONS=0)
else()
    target_compile_options(ftcore_greyrooms PRIVATE -fno-exceptions -fno-rtti)
endif()

if(FTCORE_BUILD_TESTS)
    include(FetchContent)
    # CMake 4 rejects cmake_minimum_required(< 3.5), which doctest 2.4.11 still declares.
    set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
    FetchContent_Declare(doctest
        GIT_REPOSITORY https://github.com/doctest/doctest.git
        GIT_TAG v2.4.11
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(doctest)

    enable_testing()
    add_executable(ftcore_tests
        tests/test_main.cpp
        tests/AllocCounter.cpp
        tests/AllocHook.cpp
        tests/test_alloc_counter.cpp
        tests/test_asset_manifest.cpp
        tests/test_audio.cpp
        tests/test_audio_pick.cpp
        tests/test_mix_state.cpp
        tests/test_look_body.cpp
        tests/test_garment_front.cpp
        tests/test_anim_import.cpp
        tests/test_backlog.cpp
        tests/test_ui.cpp
        tests/test_ui_budget.cpp
        tests/test_ui_event_marks.cpp
        tests/test_ui_first_use.cpp
        tests/test_ui_hud_fit.cpp
        tests/test_ui_lone.cpp
        tests/test_ui_explore.cpp
        tests/test_ui_party.cpp
        tests/test_ui_stroke.cpp
        tests/test_ui_swim.cpp
        tests/test_ui_swim_feed.cpp
        tests/test_ui_world_change.cpp
        tests/test_banter.cpp
        tests/test_battle.cpp
        tests/test_battle_camera.cpp
        tests/test_turns_verbs.cpp
        tests/test_read_cards.cpp
        tests/test_turns_demo.cpp
        tests/test_load.cpp
        tests/test_strike_count.cpp
        tests/test_count_lift.cpp
        tests/test_fight_fate.cpp
        tests/test_swim.cpp
        tests/test_partner_brain.cpp
        tests/test_partner_station.cpp
        tests/test_partner_frame.cpp
        tests/test_partner_tall_boss.cpp
        tests/test_partner_close_station.cpp
        tests/test_combat_inputs.cpp
        tests/test_table_ring.cpp
        tests/test_boss_script.cpp
        tests/test_battle_demo.cpp
        tests/test_combo.cpp
        tests/test_conductor.cpp
        tests/test_cutscene.cpp
        tests/test_special_cine.cpp
        tests/test_defence.cpp
        tests/test_weakpoint.cpp
        tests/test_dialogue.cpp
        tests/test_dialogue_loop.cpp
        tests/test_alpha.cpp
        tests/test_emotion.cpp
        tests/test_encounter.cpp
        tests/test_fight_route.cpp
        tests/test_fight_stages.cpp
        tests/test_boss_rules.cpp
        tests/test_fight_rules.cpp
        tests/test_waves.cpp
        tests/test_arena_lineup.cpp
        tests/test_story_fights.cpp
        tests/test_explore.cpp
        tests/test_field_goals.cpp
        tests/test_set_pieces.cpp
        tests/test_world_states.cpp
        tests/test_field_patrols.cpp
        tests/test_arena_rewards.cpp
        tests/test_shop_places.cpp
        tests/test_world_layout.cpp
        tests/test_terrain.cpp
        tests/test_massing_plan.cpp
        tests/test_massing_kit_size.cpp
        tests/test_greybox.cpp
        tests/test_grey_room.cpp
        tests/test_grey_ground_cut.cpp
        tests/test_optional_fight.cpp
        tests/test_grey_links.cpp
        tests/test_import_gate.cpp
        tests/test_import_replace.cpp
        tests/test_delete_guard.cpp
        tests/test_massing_props.cpp
        tests/test_massing_dress.cpp
        tests/test_massing_layout.cpp
        tests/test_window_interior.cpp
        tests/test_window_facade.cpp
        tests/test_bay_count.cpp
        tests/test_surface_weather.cpp
        tests/test_demo_boot.cpp
        tests/test_surface_joints.cpp
        tests/test_bench_warmup.cpp
        tests/test_gc_pacing.cpp
        tests/test_tier_detect.cpp
        tests/test_frame_stats.cpp
        tests/test_bench_path.cpp
        tests/test_light_picker.cpp
        tests/test_night_look.cpp
        tests/test_far_signs.cpp
        tests/test_hero_corner.cpp
        tests/test_hero_far_bank.cpp
        tests/test_weather.cpp
        tests/test_still_cam.cpp
        tests/test_rain_fall.cpp
        tests/test_rain_cover.cpp
        tests/test_glass_surface.cpp
        tests/test_prop_gloss.cpp
        tests/test_backdrop_seat.cpp
        tests/test_day_look.cpp
        tests/test_day_shade.cpp
        tests/test_shop_front.cpp
        tests/test_world_clock.cpp
        tests/test_world_checks.cpp
        tests/test_roads.cpp
        tests/test_interior.cpp
        tests/test_water_bodies.cpp
        tests/test_wet_prints.cpp
        tests/test_water_exits.cpp
        tests/test_water_loco.cpp
        tests/test_water_follow.cpp
        tests/test_held_up_jump.cpp
        tests/test_water_surface_feet.cpp
        tests/test_water_spot_check.cpp
        tests/test_water_dive.cpp
        tests/test_road_decals.cpp
        tests/test_stand_ins.cpp
        tests/test_tree_meshes.cpp
        tests/test_lawn_sheet.cpp
        tests/test_building_lots.cpp
        tests/test_block_gen.cpp
        tests/test_block_check.cpp
        tests/test_terrain_pocket.cpp
        tests/test_sea_access.cpp
        tests/test_storm.cpp
        tests/test_parked_car_look.cpp
        tests/test_road_graph.cpp
        tests/test_road_net.cpp
        tests/test_city_placer.cpp
        tests/test_outer_places.cpp
        tests/test_surface_table.cpp
        tests/test_hair_card_spec.cpp
        tests/test_overworld.cpp
        tests/test_face.cpp
        tests/test_face_direction.cpp
        tests/test_face_import.cpp
        tests/test_gameplay_plan.cpp
        tests/test_glb.cpp
        tests/test_json.cpp
        tests/test_fight_animator.cpp
        tests/test_traversal.cpp
        tests/test_slide.cpp
        tests/test_move_tuning.cpp
    tests/test_dodge_roll.cpp
    tests/test_vehicle_drive.cpp
    tests/test_vehicle_rules.cpp
    tests/test_mini_map.cpp
    tests/test_map_overlay.cpp
    tests/test_map_look.cpp
    tests/test_sign_script.cpp
    tests/test_ledge_hang.cpp
        tests/test_locomotion.cpp
        tests/test_mini.cpp
        tests/test_music_loop.cpp
        tests/test_party_trail.cpp
        tests/test_party_ride.cpp
        tests/test_ring_fit.cpp
        tests/test_place_class.cpp
        tests/test_party_shore.cpp
        tests/test_crowd.cpp
        tests/test_crowd_v2.cpp
        tests/test_crowd_off_default.cpp
        tests/test_crowd_doors.cpp
        tests/test_crowd_views.cpp
        tests/test_crowd_massing.cpp
        tests/test_snow_ice.cpp
        tests/test_npc_memory.cpp
        tests/test_npc_slice.cpp
        tests/test_npc_columns.cpp
        tests/test_npc_profiles.cpp
        tests/test_guard.cpp
        tests/test_path_follow.cpp
        tests/test_ui_text.cpp
        tests/test_ui_special.cpp
        tests/test_ui_special_row.cpp
        tests/test_ui_screens.cpp
        tests/test_physics.cpp
        tests/test_progression.cpp
        tests/test_qte.cpp
        tests/test_settings.cpp
        tests/test_skin_detail.cpp
        tests/test_garment_detail.cpp
        tests/test_look_review.cpp
        tests/test_lead_wet.cpp
        tests/test_cloth_drive.cpp
        tests/test_flag_number.cpp
        tests/test_skip.cpp
        tests/test_story.cpp
        tests/test_story_chain.cpp
        tests/test_story_fight_step.cpp
        tests/test_story_faces.cpp
        tests/test_story_state.cpp
        tests/test_story_bridge.cpp
        tests/test_story_cast.cpp
        tests/test_fight_session.cpp
        tests/test_story_import.cpp
        tests/test_scene_look.cpp
        tests/test_look_grade.cpp
        tests/test_look_table.cpp
        tests/test_grey_night.cpp
        tests/test_dress.cpp
        tests/test_ground_rules.cpp
        tests/test_water_levels.cpp
        tests/test_swim_in.cpp
        tests/test_nav_dump.cpp
        tests/test_clip_body_alias.cpp
        tests/test_sea_waves.cpp
        tests/test_style.cpp
        tests/test_stub_screen.cpp
        tests/test_title.cpp
        tests/test_turnqueue.cpp
        tests/test_version.cpp
        tests/test_vfx.cpp
        tests/test_inventory.cpp
        tests/test_battle_items.cpp
        tests/test_shop.cpp
        tests/test_pause.cpp
        tests/test_menu_pad.cpp
        tests/test_crowd_places.cpp
        tests/test_music_placeholder.cpp
        tests/test_scene_outfits.cpp
        tests/test_arena.cpp
        tests/test_arena_load.cpp
        tests/test_hallucination.cpp
        tests/test_chairs.cpp
        tests/test_brief.cpp
        tests/test_licence.cpp
        tests/test_scare_pacer.cpp
        tests/test_field_strike.cpp
        tests/test_aim.cpp
        tests/test_input_bindings.cpp
        tests/test_attack_move.cpp
        tests/test_foot_hold.cpp
        tests/test_arena_zone.cpp
        tests/test_arrow_lane.cpp
        tests/test_stick_flick.cpp
        tests/test_beat.cpp
        tests/test_beat_screen.cpp
        tests/test_beat_access.cpp
        tests/test_beat_boss.cpp
        tests/test_arena_boss.cpp
        tests/test_arena_kind_crit.cpp
        tests/test_arena_special.cpp
        tests/test_arena_rollguard.cpp
        tests/test_arena_soft.cpp
        tests/test_arena_impact.cpp
        tests/test_arena_lock_frame.cpp
        tests/test_arena_close.cpp
        tests/test_ready_stance.cpp
        tests/test_arena_look.cpp
        tests/test_camera_preset.cpp
        tests/test_arena_boss_break.cpp
        tests/test_arena_partner.cpp
        tests/test_third_never_lead.cpp
        tests/test_stone_bearer.cpp
        tests/test_beat_choreo.cpp
        tests/test_beat_cine.cpp
        tests/test_beat_music.cpp
        tests/test_twist_bake.cpp
        tests/test_world_wave.cpp
        tests/test_wave_look.cpp
        tests/test_inertial.cpp
        tests/test_map_links.cpp
        tests/test_minimap_blocks.cpp
        tests/test_defeat_prompt.cpp
        tests/test_journal_credits.cpp
    )
    target_link_libraries(ftcore_tests PRIVATE ftcore doctest::doctest ftcore_warnings)
    # The real-data tests read the newengine checkout's assets in place (skipped when absent).
    set(FTCORE_NEWENGINE_ASSETS "${CMAKE_CURRENT_SOURCE_DIR}/../../newengine/assets" CACHE PATH
        "newengine assets folder (story script, face presets, golden data) for the real-data tests")
    target_compile_definitions(ftcore_tests PRIVATE FTCORE_TEST_ASSET_DIR="${FTCORE_NEWENGINE_ASSETS}"
        FTCORE_PROJECT_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../Data"
        FTCORE_CORE_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data"
        FTCORE_TEST_ACCESS) # FightSessionTestAccess: the test target alone may reach private fields
    if(MSVC)
        target_compile_options(ftcore_tests PRIVATE /EHsc)
    endif()
    add_test(NAME ftcore_tests COMMAND ftcore_tests)

    # The placer's example job, end to end; its outputs stay in the build folder.
    add_test(NAME place_example COMMAND ftcore_place
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/place_example/job.json
        --placed ${CMAKE_CURRENT_BINARY_DIR}/place_example_placed.csv
        --summary ${CMAKE_CURRENT_BINARY_DIR}/place_example_summary.txt)
    set_tests_properties(place_example PROPERTIES PASS_REGULAR_EXPRESSION "PLACE OK")

    # The story walker on a small story: a given result, a stub, and a refused write.
    set(FTCORE_WALK_DATA ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/storywalk)
    add_test(NAME storywalk_result COMMAND ftcore_storywalk ${FTCORE_WALK_DATA} ${FTCORE_WALK_DATA} --result sf.f_pick=2)
    set_tests_properties(storywalk_result PROPERTIES PASS_REGULAR_EXPRESSION
        "gameplay PLAY sf.f_pick=2\r?\nkept sf.f_seen 2\r?\nscene s1\r?\nset f_pick 2\r?\nset f_seen 1\r?\ngameplay CMB\r?\nscene s2\r?\nflag branch 2\r?\nWALK OK")
    add_test(NAME storywalk_stub COMMAND ftcore_storywalk ${FTCORE_WALK_DATA} ${FTCORE_WALK_DATA})
    set_tests_properties(storywalk_stub PROPERTIES PASS_REGULAR_EXPRESSION
        "gameplay PLAY sf.f_pick=1 [(]stub[)]\r?\nkept sf.f_seen 2\r?\nscene s1\r?\nset f_pick 1\r?\nset f_seen 1\r?\ngameplay CMB\r?\nscene s2\r?\nflag branch 0\r?\nWALK OK")
    add_test(NAME storywalk_refused COMMAND ftcore_storywalk ${FTCORE_WALK_DATA} ${FTCORE_WALK_DATA} --result sf.f_pick=7)
    set_tests_properties(storywalk_refused PROPERTIES PASS_REGULAR_EXPRESSION
        "refused sf.f_pick 7 .*WALK FAILED: the bridge reported a refusal")
    add_test(NAME storywalk_bad_steps COMMAND ftcore_storywalk ${FTCORE_WALK_DATA} ${FTCORE_WALK_DATA} --steps 5x)
    set_tests_properties(storywalk_bad_steps PROPERTIES PASS_REGULAR_EXPRESSION "WALK FAILED: --steps: expected a positive number")
    add_test(NAME storywalk_bad_scene_id COMMAND ftcore_storywalk ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/storywalk_badid ${FTCORE_WALK_DATA})
    set_tests_properties(storywalk_bad_scene_id PROPERTIES PASS_REGULAR_EXPRESSION "WALK FAILED: scene id [.][.]/s1 is not a plain file name")
    add_test(NAME storywalk_unused_result COMMAND ftcore_storywalk ${FTCORE_WALK_DATA} ${FTCORE_WALK_DATA} --result sf.f_seen=true)
    set_tests_properties(storywalk_unused_result PROPERTIES PASS_REGULAR_EXPRESSION
        "WALK FAILED: --result sf.f_seen: no gameplay beat set it")
    # --inputs: scripted hand-offs and presses, the write order traced; a swapped, extra or missing entry fails.
    set(FTCORE_WALK_IN ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/storywalk_inputs)
    add_test(NAME storywalk_inputs COMMAND ftcore_storywalk ${FTCORE_WALK_IN} ${FTCORE_WALK_IN} --inputs ${FTCORE_WALK_IN}/inputs_ok.txt)
    set_tests_properties(storywalk_inputs PROPERTIES PASS_REGULAR_EXPRESSION
        "gameplay PLAY sf.f_pick=2\r?\nwrite f_pick 2 s1\r?\ngameplay PLAY\r?\npress 0 1 s1\r?\nwrite f_first 1 s1\r?\nwrite f_after 1 s1\r?\nscene s1\r?\nset f_pick 2\r?\nset f_first 1\r?\nset f_after 1\r?\nwide w_p01 1\r?\nderived 0 1\r?\ngameplay CMB\r?\nscene s2\r?\nWALK OK")
    add_test(NAME storywalk_inputs_swapped COMMAND ftcore_storywalk ${FTCORE_WALK_IN} ${FTCORE_WALK_IN} --inputs ${FTCORE_WALK_IN}/inputs_swapped.txt)
    set_tests_properties(storywalk_inputs_swapped PROPERTIES PASS_REGULAR_EXPRESSION
        "WALK FAILED: inputs line 2: expected gameplay CMB, the story hands off PLAY")
    add_test(NAME storywalk_inputs_extra COMMAND ftcore_storywalk ${FTCORE_WALK_IN} ${FTCORE_WALK_IN} --inputs ${FTCORE_WALK_IN}/inputs_extra.txt)
    set_tests_properties(storywalk_inputs_extra PROPERTIES PASS_REGULAR_EXPRESSION "WALK FAILED: inputs line 4: no hand-off left for it")
    add_test(NAME storywalk_inputs_short COMMAND ftcore_storywalk ${FTCORE_WALK_IN} ${FTCORE_WALK_IN} --inputs ${FTCORE_WALK_IN}/inputs_short.txt)
    set_tests_properties(storywalk_inputs_short PROPERTIES PASS_REGULAR_EXPRESSION "WALK FAILED: a CMB hand-off with no input left")
    add_test(NAME storywalk_inputs_value COMMAND ftcore_storywalk ${FTCORE_WALK_IN} ${FTCORE_WALK_IN} --inputs ${FTCORE_WALK_IN}/inputs_value.txt)
    set_tests_properties(storywalk_inputs_value PROPERTIES PASS_REGULAR_EXPRESSION
        "WALK FAILED: inputs line 2: the hand-off sets nothing, the input gives sf.f_pick")
    add_test(NAME storywalk_inputs_bad_press COMMAND ftcore_storywalk ${FTCORE_WALK_IN} ${FTCORE_WALK_IN} --inputs ${FTCORE_WALK_IN}/inputs_badpress.txt)
    set_tests_properties(storywalk_inputs_bad_press PROPERTIES PASS_REGULAR_EXPRESSION "WALK FAILED: inputs line 2: press: expected SIDE:KIND")
    # A byte order mark and CRLF line ends: the same trace as inputs_ok.txt (the file is kept byte for byte, -text).
    add_test(NAME storywalk_inputs_bom_crlf COMMAND ftcore_storywalk ${FTCORE_WALK_IN} ${FTCORE_WALK_IN} --inputs ${FTCORE_WALK_IN}/inputs_bom_crlf.txt)
    set_tests_properties(storywalk_inputs_bom_crlf PROPERTIES PASS_REGULAR_EXPRESSION
        "gameplay PLAY sf.f_pick=2\r?\nwrite f_pick 2 s1\r?\ngameplay PLAY\r?\npress 0 1 s1\r?\nwrite f_first 1 s1\r?\nwrite f_after 1 s1\r?\nscene s1\r?\nset f_pick 2\r?\nset f_first 1\r?\nset f_after 1\r?\nwide w_p01 1\r?\nderived 0 1\r?\ngameplay CMB\r?\nscene s2\r?\nWALK OK")
    # A press on a side whose opening fact is not yet set: refused by the gate (result 5), the walk fails.
    add_test(NAME storywalk_inputs_gate COMMAND ftcore_storywalk ${FTCORE_WALK_IN} ${FTCORE_WALK_IN} --inputs ${FTCORE_WALK_IN}/inputs_gate.txt)
    set_tests_properties(storywalk_inputs_gate PROPERTIES PASS_REGULAR_EXPRESSION "WALK FAILED: inputs line 2: press refused [(]result 5[)]")
    add_test(NAME storywalk_inputs_twice COMMAND ftcore_storywalk ${FTCORE_WALK_IN} ${FTCORE_WALK_IN} --inputs ${FTCORE_WALK_IN}/inputs_ok.txt --inputs ${FTCORE_WALK_IN}/inputs_ok.txt)
    set_tests_properties(storywalk_inputs_twice PROPERTIES PASS_REGULAR_EXPRESSION "WALK FAILED: --inputs given twice")
    add_test(NAME storywalk_inputs_result COMMAND ftcore_storywalk ${FTCORE_WALK_IN} ${FTCORE_WALK_IN} --inputs ${FTCORE_WALK_IN}/inputs_ok.txt --result sf.f_pick=2)
    set_tests_properties(storywalk_inputs_result PROPERTIES PASS_REGULAR_EXPRESSION "WALK FAILED: --inputs scripts every gameplay value: no --result")
    add_test(NAME storywalk_steps_overflow COMMAND ftcore_storywalk ${FTCORE_WALK_DATA} ${FTCORE_WALK_DATA} --steps 99999999999999999999)
    set_tests_properties(storywalk_steps_overflow PROPERTIES PASS_REGULAR_EXPRESSION "WALK FAILED: --steps: expected a positive number")
    # A scene map that plays the registry's scenes backwards: the state refuses the earlier scene, the bridge
    # reports it and the walk fails (the walker's own backwards-commit check is the guard behind it).
    add_test(NAME storywalk_backwards COMMAND ftcore_storywalk ${FTCORE_WALK_IN} ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/storywalk_backwards --inputs ${FTCORE_WALK_IN}/inputs_ok.txt)
    set_tests_properties(storywalk_backwards PROPERTIES PASS_REGULAR_EXPRESSION "refused scene 0.*WALK FAILED: the bridge reported a refusal")

    add_test(NAME unreal_wrappers COMMAND ${CMAKE_COMMAND}
        -DCORE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
        -DWRAPPER_DIR=${CMAKE_CURRENT_SOURCE_DIR}/../Source/ForgottenCore/Private/Core
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckUnrealWrappers.cmake)
    add_test(NAME macro_names COMMAND ${CMAKE_COMMAND}
        -DINCLUDE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/include
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckMacroNames.cmake)
    add_test(NAME combo_fence COMMAND ${CMAKE_COMMAND}
        -DCORE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckComboFence.cmake)
    add_test(NAME ui_text_keys COMMAND ${CMAKE_COMMAND}
        -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/../Source/ForgottenThird
        -DTABLE=${CMAKE_CURRENT_SOURCE_DIR}/../Data/Loc/en/ui.json
        -DITEMS=${CMAKE_CURRENT_SOURCE_DIR}/../Data/Battle/items.json
        -DHINTS=${CMAKE_CURRENT_SOURCE_DIR}/src/InputBindings.cpp
        -DSETTINGS=${CMAKE_CURRENT_SOURCE_DIR}/src/Settings.cpp
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckUiTextKeys.cmake)
    add_test(NAME hints_read COMMAND ${CMAKE_COMMAND}
        -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/../Source/ForgottenThird
        -DHINTS=${CMAKE_CURRENT_SOURCE_DIR}/src/InputBindings.cpp
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckHintsRead.cmake)

    # The story tools' Python tests (made-up data; a private fixture only when VO_TEST_FIXTURE names one). Run
    # isolated (-I). Skipped when no Python 3.10+ is found; the registry is searched first so the Windows Store
    # alias is not picked.
    set(Python3_FIND_REGISTRY FIRST)
    find_package(Python3 3.10 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME py_story_import COMMAND ${Python3_EXECUTABLE} -I
            ${CMAKE_CURRENT_SOURCE_DIR}/../tools/story_import/test_story_import.py)
        add_test(NAME py_vo_direction COMMAND ${Python3_EXECUTABLE} -I
            ${CMAKE_CURRENT_SOURCE_DIR}/../tools/vo_direction/test_vo_direction.py)
        add_test(NAME py_lipsync COMMAND ${Python3_EXECUTABLE} -I
            ${CMAKE_CURRENT_SOURCE_DIR}/../tools/lipsync/test_bake_face_tracks.py)
        add_test(NAME py_make_leads COMMAND ${Python3_EXECUTABLE} -I
            ${CMAKE_CURRENT_SOURCE_DIR}/../tools/blender/test_make_leads.py)
        set_tests_properties(py_make_leads PROPERTIES SKIP_RETURN_CODE 77)
    else()
        message(STATUS "ftcore: no Python 3.10+ found; the story tools' Python tests are not registered")
    endif()
endif()
