cmake_minimum_required(VERSION 3.25)
project(bMultiplayer VERSION 0.3.79 LANGUAGES C CXX)

if(NOT TARGET bFoundry::SDK)
    set(BRUNNER_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../bRunner" CACHE PATH "bRunner checkout with bFoundry")
    set(RUNNER_MODS_DIR "${CMAKE_BINARY_DIR}/mods" CACHE PATH "Build packages here")
    add_subdirectory("${BRUNNER_SOURCE_DIR}" bRunner EXCLUDE_FROM_ALL)
    include("${BRUNNER_SOURCE_DIR}/packages/bFoundry/cmake/FoundryMod.cmake")
endif()
foundry_mods_dir(mods)
set(package "${mods}/bmultiplayer")

# Only the mod implements the codec. Keep the C library and its include path private.
block()
    set(BUILD_SHARED_LIBS OFF)
    set(BUILD_TESTING OFF)
    set(OPUS_BUILD_TESTING OFF)
    set(OPUS_BUILD_PROGRAMS OFF)
    set(OPUS_BUILD_SHARED_LIBRARY OFF)
    set(OPUS_INSTALL_PKG_CONFIG_MODULE OFF)
    set(OPUS_INSTALL_CMAKE_CONFIG_MODULE OFF)
    add_subdirectory(vendor/opus EXCLUDE_FROM_ALL)
    set_target_properties(opus PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
endblock()

add_library(CampaignNetwork OBJECT
    src/protocol/Screen.cpp
    src/protocol/Voice.cpp
    src/radio/Acoustics.cpp
    src/radio/VoiceGate.cpp
    src/radio/ScreenSound.cpp
    src/radio/AudioBridge.cpp
    src/radio/Radio.cpp
    src/radio/RadioWorker.cpp
    src/radio/ReceiverCues.cpp
    src/radio/RoomEffect.cpp
    src/radio/RoomProbe.cpp
    src/radio/Encoder.cpp
    src/radio/Receiver.cpp
    src/session/Pictures.cpp
    src/session/Sharing.cpp
    src/session/VoiceInbox.cpp
    src/campaign/ArmPose.cpp
    src/campaign/Event.cpp
    src/campaign/Health.cpp
    src/campaign/Flight.cpp
    src/campaign/Grip.cpp
    src/campaign/LegTrack.cpp
    src/campaign/Locomotion.cpp
    src/campaign/PlayerTrack.cpp
    src/campaign/Posture.cpp
    src/campaign/Launch.cpp
    src/campaign/Melee.cpp
    src/campaign/Loadouts.cpp
    src/campaign/MissionSchedule.cpp
    src/campaign/ServerCommand.cpp
    src/campaign/ServerPolicy.cpp
    src/campaign/Rescue.cpp
    src/campaign/Recovery.cpp
    src/campaign/RoomSettings.cpp
    src/campaign/Shot.cpp
    src/campaign/WaveSchedule.cpp
    src/campaign/PickupShare.cpp
    src/campaign/Transfer.cpp
    src/campaign/Volume.cpp
    src/platform/Console.cpp
    src/platform/Endpoint.cpp
    src/protocol/Admission.cpp
    src/protocol/Chat.cpp
    src/protocol/Mission.cpp
    src/protocol/Packet.cpp
    src/protocol/compat/Envelope.cpp
    src/protocol/compat/Listing.cpp
    src/protocol/compat/Title.cpp
    src/session/compat/Guest.cpp
    src/session/Access.cpp
    src/session/Admission.cpp
    src/session/Invitation.cpp
    src/session/Moderation.cpp
    src/session/Administration.cpp
    src/session/Authority.cpp
    src/session/ChatLog.cpp
    src/session/Commands.cpp
    src/session/Controls.cpp
    src/session/Items.cpp
    src/session/Equipment.cpp
    src/session/Prediction.cpp
    src/session/RecordQueue.cpp
    src/session/Replication.cpp
    src/session/Routing.cpp
    src/session/Transport.cpp
    src/session/Session.cpp)
if(WIN32)
    target_sources(CampaignNetwork PRIVATE src/platform/windows/Console.cpp)
else()
    target_sources(CampaignNetwork PRIVATE src/platform/posix/Console.cpp)
endif()
target_link_libraries(CampaignNetwork PRIVATE bFoundry::SDK Opus::opus)
target_include_directories(CampaignNetwork PUBLIC include)
target_compile_features(CampaignNetwork PUBLIC cxx_std_23)

add_library(bMultiplayer SHARED
    src/Mod.cpp
    src/session/Validation.cpp
    src/campaign/ActorActions.cpp
    src/campaign/Ammunition.cpp
    src/campaign/AreaHistory.cpp
    src/campaign/ActorPool.cpp
    src/campaign/Dedicated.cpp
    src/campaign/DedicatedConsole.cpp
    src/campaign/EnemyWaves.cpp
    src/campaign/Actors.cpp
    src/campaign/Simulation.cpp
    src/campaign/Combat.cpp
    src/campaign/Damage.cpp
    src/campaign/Injuries.cpp
    src/campaign/PlayerHits.cpp
    src/campaign/Treatment.cpp
    src/campaign/Events.cpp
    src/campaign/Formation.cpp
    src/campaign/Gunfire.cpp
    src/campaign/Impacts.cpp
    src/campaign/Life.cpp
    src/campaign/Outcome.cpp
    src/campaign/Scorecard.cpp
    src/campaign/Spectator.cpp
    src/campaign/Objectives.cpp
    src/campaign/PartnerPhysics.cpp
    src/campaign/PartnerPool.cpp
    src/campaign/PartnerView.cpp
    src/campaign/JointTrack.cpp
    src/campaign/SoldierMotion.cpp
    src/campaign/WeaponClips.cpp
    src/campaign/WeaponDetail.cpp
    src/campaign/WeaponModel.cpp
    src/campaign/WeaponCue.cpp
    src/campaign/WeaponFoley.cpp
    src/campaign/WeaponHold.cpp
    src/campaign/WeaponLibrary.cpp
    src/campaign/WeaponParts.cpp
    src/campaign/Inventory.cpp
    src/campaign/ItemAuthority.cpp
    src/campaign/ItemExchange.cpp
    src/campaign/ItemMotion.cpp
    src/campaign/ItemPool.cpp
    src/campaign/ItemSharing.cpp
    src/campaign/ItemSession.cpp
    src/campaign/Armory.cpp
    src/campaign/MissionKit.cpp
    src/campaign/Equipment.cpp
    src/campaign/Reload.cpp
    src/campaign/Stock.cpp
    src/campaign/WorldItems.cpp
    src/campaign/Pause.cpp
    src/campaign/Perception.cpp
    src/campaign/Player.cpp
    src/campaign/Population.cpp
    src/campaign/Progression.cpp
    src/campaign/Projectiles.cpp
    src/campaign/Rally.cpp
    src/campaign/Sightline.cpp
    src/campaign/Scenery.cpp
    src/campaign/PropMotion.cpp
    src/campaign/ScriptLinks.cpp
    src/campaign/Supplies.cpp
    src/campaign/Travel.cpp
    src/campaign/TravelSweep.cpp
    src/campaign/WorldEvents.cpp
    src/ui/EndpointEntry.cpp
    src/ui/Backpack.cpp
    src/ui/RadioControl.cpp
    src/ui/ChatControl.cpp
    src/ui/ChatDraft.cpp
    src/ui/ChatScene.cpp
    src/ui/ChatView.cpp
    src/ui/InventoryScene.cpp
    src/ui/HUD.cpp
    src/ui/MissionResults.cpp
    src/ui/SpectatorPanel.cpp
    src/ui/ItemArt.cpp
    src/ui/Lobby.cpp
    src/ui/LobbyScene.cpp
    src/ui/LobbyAccess.cpp
    src/ui/Moderation.cpp
    src/ui/SquadMedia.cpp
    src/ui/ScreenShare.cpp
    src/ui/ScreenViewer.cpp
    src/ui/Operator.cpp
    src/ui/LobbyView.cpp)
add_library(bMultiplayer::SDK ALIAS bMultiplayer)
target_include_directories(bMultiplayer PUBLIC include)
target_compile_features(bMultiplayer PUBLIC cxx_std_23)
target_link_libraries(bMultiplayer PRIVATE CampaignNetwork Opus::opus PUBLIC bFoundry::SDK)
include(cmake/ScreenShare.cmake)
foreach(target CampaignNetwork bMultiplayer)
    target_compile_definitions(${target} PRIVATE MULTIPLAYER_BUILD)
    set_target_properties(${target} PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON SKIP_BUILD_RPATH ON)
    if(NOT MSVC)
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror=shadow)
    endif()
endforeach()
if(NOT MSVC)
    target_link_options(bMultiplayer PRIVATE "LINKER:--no-undefined" "LINKER:--exclude-libs,ALL")
endif()

foundry_add_mod(bMultiplayer ID bmultiplayer LIBRARY bMultiplayer UUID db196f8c-a167-409e-90fd-be46fad97684
    NAME "bMultiplayer" AUTHOR rydev DESCRIPTION "Campaign co-op over TCP and UDP."
    MANIFEST "${CMAKE_CURRENT_SOURCE_DIR}/mod.json.in" PACKAGE_DIR "${package}")
foreach(file LICENSE licenses/BLACK-XBEMultiplayer.txt licenses/black-seamless-coop.txt assets/translations/menu.json)
    configure_file("${file}" "${package}/${file}" COPYONLY)
    set_property(TARGET bMultiplayer APPEND PROPERTY LINK_DEPENDS "${package}/${file}")
endforeach()
configure_file("vendor/opus/COPYING" "${package}/licenses/opus.txt" COPYONLY)
set_property(TARGET bMultiplayer APPEND PROPERTY LINK_DEPENDS "${package}/mod.json" "${package}/licenses/opus.txt")
add_custom_command(TARGET bMultiplayer POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E tar cf "${CMAKE_BINARY_DIR}/bmultiplayer@${PROJECT_VERSION}.bmod"
        --format=zip mod.json lib LICENSE licenses assets
    WORKING_DIRECTORY "${package}" VERBATIM)

option(BMULTIPLAYER_BUILD_SCENARIOS "Include the local integration test driver in bMultiplayer" OFF)
if(BMULTIPLAYER_BUILD_SCENARIOS)
    target_compile_definitions(bMultiplayer PRIVATE MULTIPLAYER_SCENARIOS)
    target_include_directories(bMultiplayer PRIVATE tests)
    target_sources(bMultiplayer PRIVATE tests/Characters.cpp tests/Scenario.cpp)
endif()

brunner_test_option(BMULTIPLAYER_BUILD_TESTS "Build bMultiplayer tests")
if(BMULTIPLAYER_BUILD_TESTS)
    enable_testing()
    brunner_add_test(campaign-radio tests/RadioTest.cpp LIBRARIES bMultiplayer::SDK)
    brunner_add_test(campaign-screen tests/ScreenTest.cpp LIBRARIES bMultiplayer::SDK)
    if(screen_abis)
        brunner_add_test(campaign-screen-codec tests/ScreenCodecTest.cpp LIBRARIES bMultiplayer::SDK)
    endif()
    brunner_add_test(campaign-chat tests/ChatTest.cpp LIBRARIES bMultiplayer::SDK)
    brunner_add_test(campaign-access tests/AccessTest.cpp LIBRARIES bMultiplayer::SDK)
    brunner_add_test(campaign-animation tests/WeaponClipsTest.cpp LIBRARIES bMultiplayer::SDK)
    brunner_add_test(campaign-weapon-detail tests/WeaponDetailTest.cpp LIBRARIES bMultiplayer::SDK)
    brunner_add_test(campaign-validation tests/ValidationTest.cpp LIBRARIES bMultiplayer::SDK)
    brunner_add_test(campaign-movement tests/MovementTest.cpp LIBRARIES bMultiplayer::SDK)
    brunner_add_test(campaign-camera tests/FollowCameraTest.cpp LIBRARIES bMultiplayer::SDK)
    brunner_add_test(campaign-shield tests/ShieldTest.cpp LIBRARIES bMultiplayer::SDK)
    brunner_add_test(campaign-scorecard tests/ScorecardTest.cpp LIBRARIES bMultiplayer::SDK)
    brunner_add_test(campaign-presentation tests/PlayerTrackTest.cpp LIBRARIES bMultiplayer::SDK)
    brunner_add_test(campaign-items tests/TransferTest.cpp LIBRARIES bMultiplayer::SDK)
    brunner_add_test(campaign-reload tests/ReloadTest.cpp LIBRARIES bMultiplayer::SDK)
    brunner_add_test(campaign-stock tests/StockTest.cpp LIBRARIES bMultiplayer::SDK)
    brunner_add_test(campaign-actions tests/ActionTest.cpp LIBRARIES bMultiplayer::SDK)
    brunner_add_test(campaign-recovery tests/RecoveryTest.cpp LIBRARIES bMultiplayer::SDK)
    brunner_add_test(campaign-health tests/HealthTest.cpp LIBRARIES bMultiplayer::SDK)
    brunner_add_test(campaign-online-frame tests/OnlineFrameTest.cpp LIBRARIES bMultiplayer::SDK)
    brunner_add_test(campaign-online-guest tests/OnlineGuestTest.cpp LIBRARIES bMultiplayer::SDK)
    brunner_add_test(campaign-online-lobby tests/OnlineLobbyTest.cpp LIBRARIES bMultiplayer::SDK)
    brunner_add_test(campaign-network tests/NetworkTest.cpp LIBRARIES bMultiplayer::SDK)
    brunner_add_test(campaign-server tests/ServerTest.cpp LIBRARIES bMultiplayer::SDK)
endif()
