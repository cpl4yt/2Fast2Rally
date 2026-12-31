cmake_minimum_required(VERSION 3.20)
project(2Fast2Rally VERSION 1.3.0 LANGUAGES C CXX)

# The game on The Prarie Engine, which lives in the sibling folder and is pulled
# in as a subdirectory; PRARIE_ENGINE_DIR overrides where to find it. See its
# cmake/PrarieEngine.cmake for pe_add_game().
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# It needs engine 1.0. While that is a branch, its worktree is used if the
# engine folder itself is still on 0.2.
set(_engine "${CMAKE_CURRENT_SOURCE_DIR}/../The Prarie Engine")
if(NOT EXISTS "${_engine}/include/pe/gfx" AND EXISTS "${_engine}/.claude/worktrees/v1/include/pe/gfx")
    set(_engine "${_engine}/.claude/worktrees/v1")
endif()
set(PRARIE_ENGINE_DIR "${_engine}" CACHE PATH "Path to a Prarie Engine 1.0 checkout")
if(NOT EXISTS "${PRARIE_ENGINE_DIR}/include/pe/gfx")
    message(FATAL_ERROR "The Prarie Engine 1.0 was not found at ${PRARIE_ENGINE_DIR} - set PRARIE_ENGINE_DIR")
endif()
# Web requests for the online list; no scripts.
set(PE_WITH_HTTP ON CACHE BOOL "" FORCE)
set(PE_WITH_LUA OFF CACHE BOOL "" FORCE)
add_subdirectory("${PRARIE_ENGINE_DIR}" prarie_engine)

# Copies res/ and SDL3.dll next to the exe. PE_SHOW_CONSOLE keeps a console window for logs.
pe_add_game(2Fast2Rally
    DISPLAY_NAME "2Fast2Rally"
    VERSION ${PROJECT_VERSION}
    COMPANY "Christian Larsen"
    COPYRIGHT "Copyright (c) 2026 Christian Larsen"
    ICON res/icon.ico
    SOURCES
        src/main.cpp
        src/core/app.cpp
        src/core/flat.cpp
        src/core/audio.cpp
        src/core/physicsEngine.cpp
        src/core/settings.cpp
        src/core/input.cpp
        src/core/audioSynth.cpp
        src/core/soundMaker.cpp
        src/core/ui.cpp
        src/core/noise.cpp
        src/game/carSpec.cpp
        src/game/vehicle.cpp
        src/game/damage.cpp
        src/game/stage.cpp
        src/game/stageGen.cpp
        src/game/paceNotes.cpp
        src/game/voice.cpp
        src/game/sfx.cpp
        src/game/surfaces.cpp
        src/game/world.cpp
        src/game/scenery.cpp
        src/game/carRender.cpp
        src/game/carInterior.cpp
        src/game/particles.cpp
        src/game/tyreMarks.cpp
        src/game/session.cpp
        src/game/serverList.cpp
        src/game/leaderboard.cpp
        src/game/arcade.cpp
        src/game/game.cpp
        src/game/gameMenus.cpp
        src/game/gameOnline.cpp
        src/game/gameStage.cpp
        src/game/gameHud.cpp
        src/game/gameArcade.cpp
        src/game/editor.cpp
        src/game/career.cpp
        src/game/wiring.cpp
        src/game/diagnostics.cpp
        src/game/gameGarage.cpp
)
target_include_directories(2Fast2Rally PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
