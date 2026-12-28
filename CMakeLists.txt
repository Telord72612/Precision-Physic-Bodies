cmake_minimum_required(VERSION 3.21)

project(PPB LANGUAGES CXX VERSION 3.0.0)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# PPB - Precision Physic Bodies. One SKSE VR plugin. See BUILD.md.

# --- Paths on your machine (cmake --preset vr -DCOMMONLIB_PATH=... -DPPB_HAVOK_SDK_SOURCE=...) ---
set(COMMONLIB_PATH       "" CACHE PATH "Path to the CommonLibSSE-NG source (VR enabled)")
set(PPB_HAVOK_SDK_SOURCE "" CACHE PATH "Path to the Source folder of the Havok 2010.2 SDK")
if(NOT EXISTS "${COMMONLIB_PATH}/CMakeLists.txt")
    message(FATAL_ERROR "Set COMMONLIB_PATH to a CommonLibSSE-NG source folder (see BUILD.md)")
endif()
if(NOT IS_DIRECTORY "${PPB_HAVOK_SDK_SOURCE}")
    message(FATAL_ERROR "Set PPB_HAVOK_SDK_SOURCE to the Source folder of the Havok 2010.2 SDK (see BUILD.md)")
endif()

# VR-only runtime.
set(ENABLE_SKYRIM_SE OFF CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_AE OFF CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_VR ON  CACHE BOOL "" FORCE)
set(BUILD_TESTS      OFF CACHE BOOL "" FORCE)

add_subdirectory("${COMMONLIB_PATH}" CommonLibSSE EXCLUDE_FROM_ALL)

add_library(PPB SHARED
    src/main.cpp                # SKSE entry: load order of every install step, console commands, save and load
    src/Hooks.cpp               # the engine call sites PPB chains on (all of them sit on top of PLANCK's hooks)
    src/PPBHook.cpp             # the per-NPC work of one physics frame: heel follow, pose conform, drive weights, joint targets
    src/CapFix.cpp              # writes the capsules of an NPC: size, shape and body measurements (reScale, reShape)
    src/PivFix.cpp              # joint positions: the XP32 joints, the shoulder that follows the clavicle, the size check
    src/Tuning.cpp              # reads PPB_tuning.txt, checked once a second
    src/Ini.cpp                 # reads PPB.ini and PPB_Options.ini
    src/UserSettings.cpp        # reads PPB_Settings.ini and the installer's choice files
    src/Natives.cpp             # Papyrus functions of the script PPB_Native
    src/HoldGuard.cpp           # the SetDontMove guard
    src/Restraint.cpp           # which NPCs the SetDontMove guard covers
    src/Interop.cpp             # HIGGS, VRIK, PLANCK and RaceMenu interfaces
    src/DeviceGesture.cpp       # equip, undress and plug gestures
    src/HandStop.cpp            # measures how deep a hand goes into a body (log only)
    src/PushStep.cpp            # push, shove, trip and leg sweep
    src/RagFrame.cpp            # logs a ragdoll frame by frame
    src/OutfitTag.cpp           # marks worn items as part of an outfit (parked)
    src/HoldPool.cpp            # keeps NPCs the way the player dressed or undressed them
    src/HiggsDropTag.cpp        # removes HIGGS's dropped-object mark from living NPCs
    src/OutfitGuard.cpp         # answers the game's "re-dress her" question for those NPCs
    src/PpbApi.cpp              # the touch sensor and the public touch API
    src/TouchSurface.cpp        # what a hand can touch: the live physics parts first, the fixed capsules where none stands
    src/YoungRace.cpp           # the child guard: who counts as a child although the game does not say so
    src/DismemberGuard.cpp      # Next-Gen Decapitations and Dismembering Framework support
    src/GenitalProbe.cpp        # is the player exposed, and how far is he raised
    src/Orifice.cpp             # the simple openings without Havok parts
    src/Probe.cpp               # dumps the state of the NPC in the crosshair
    src/Diag.cpp                # diagnostics
    src/PerfSys.cpp             # the frame master: the order in which PPB's systems run each frame, and the collision filter
    src/RayTel.cpp              # counts ray casts that meet PPB's bodies
    src/PoseSmooth.cpp          # filter for single-frame pose jumps (off)
    src/FrameLanes.cpp          # which thread runs what; releases held 3D on the main thread
    src/NpcFingerTest.cpp       # touch chains on SMP hair and tails, the mouth gate, the older capsule names
    src/FsmpLink.cpp            # hands push SMP hair and tails (FSMP plugin interface)
    src/HandBox.cpp             # the player's finger boxes, palm, head box and simple shaft
    src/breast/BreastTuning.cpp # the breast's tuning values
    src/breast/BreastFit.cpp    # where the breast's pieces sit on her skin
    src/breast/ShapeMatch.cpp   # shape memory of the breast
    src/breast/Engine.cpp       # makes Havok bodies, shapes and joints
    src/breast/SkinMesh.cpp     # reads the live skin of an NPC
    src/breast/SoftbodyData.cpp # reads the breast's body list
    src/breast/Softbody.cpp     # the Havok breast: builds, drives and writes it, and the copies of what it touches
    src/breast/PrivateWorld.cpp # bare Havok worlds and PPB's worker threads
    src/breast/OwnSkinMap.cpp   # PPB's bone weights, laid on a body by its texture coordinates
    src/breast/OwnSkin.cpp      # gives a body PPB's own bones while the game loads it
    src/WeaponSwing.cpp         # sheathed and held weapons as solid objects
    src/LegSet.cpp              # hands out the World Collider interface to other plugins
    src/WcBody.cpp              # the World Colliders: a simple stand-in body per NPC, fitted to what she wears (reFit)
    src/RigWorld.cpp            # the Private Collider Worlds: one Havok world per NPC, its room, floor, neighbours and guests
    src/RigWorldTest.cpp        # test guest for a Private Collider World (developer switch)
    src/HugRowTest.cpp          # test guest for garment fitting (developer switch)
    src/butt/HavokButt.cpp      # the Havok butt
    src/lips/HavokLips.cpp      # the Havok lips
    src/pelvis/HavokPelvis.cpp  # the Havok openings
    src/OStrandsLink.cpp        # asks OStrands and Squirt FX for their effects
    src/TestSeq.cpp             # console test scripts (developer switch)
    src/StandLink.cpp           # link to the StandPoint mod (developer tests)
    src/HopLog.cpp              # jitter log (developer switch)
    src/AirMovers.cpp           # spells, shouts, breath and arrows as moving air
    src/CapsuleDescriptor.cpp   # what every collision capsule of every skeleton family means (role, name, area, side)
    src/BodyPartSurface.cpp     # the fixed touch surface of the body parts
    src/DressGate.cpp           # closes an NPC's openings to touch while she is dressed
    src/tail/HavokTail.cpp      # the Havok tail
    src/tail/TailWeather.cpp    # wind and water on tails
    src/shlong/HavokShlong.cpp  # the Havok shaft of the player and of NPCs
    src/EyeTouch.cpp            # an NPC closes the eye that is touched
    src/PpbCheck.cpp            # the self-test at the start of the game and the console command ppbcheck
    src/PcwCheck.cpp            # the self-test of the Private Collider Worlds at the main menu
    src/SceneGate.cpp           # who is in an OStim or SexLab scene
)

# The three contracts other plugins copy: PPB logs the md5 of the header it was built with, so both sides can compare.
foreach(pair "PpbWorldColliderAPI.h|PPB_WC_API_MD5|LegSet.cpp" "PpbRigWorldAPI.h|PPB_RW_API_MD5|RigWorld.cpp" "PpbTouchAPI.h|PPB_TOUCH_API_MD5|PpbApi.cpp")
    string(REPLACE "|" ";" parts "${pair}")
    list(GET parts 0 header)
    list(GET parts 1 define)
    list(GET parts 2 unit)
    file(MD5 "${CMAKE_CURRENT_SOURCE_DIR}/src/${header}" sum)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/${header}")
    set_source_files_properties(src/${unit} PROPERTIES COMPILE_DEFINITIONS "${define}=\"${sum}\"")
endforeach()

target_precompile_headers(PPB PRIVATE src/PCH.h)

# The Havok SDK is visible to these three files only.
set_source_files_properties(src/PivFix.cpp src/NpcFingerTest.cpp src/HandBox.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${PPB_HAVOK_SDK_SOURCE}"
)

# Bullet 3.24 headers (extern/bullet324/src), for the FSMP link only.
set_source_files_properties(src/FsmpLink.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/extern/bullet324/src"
)

target_link_libraries(PPB PRIVATE CommonLibSSE::CommonLibSSE)

# A PDB in Release too, with the layout of a plain Release build: crash-log addresses resolve to function names.
target_compile_options(PPB PRIVATE "$<$<CONFIG:Release>:/Zi>")
target_link_options(PPB PRIVATE "$<$<CONFIG:Release>:/DEBUG;/OPT:REF;/OPT:ICF>")

set_target_properties(PPB PROPERTIES OUTPUT_NAME "PPB" DEBUG_POSTFIX "")

# Optional: -DMOD_OUTPUT="C:/.../mods/<your PPB mod>/SKSE/Plugins" copies the DLL there after every build.
set(MOD_OUTPUT "" CACHE PATH "Copy PPB.dll into this folder after every build (empty = no copy)")
if(MOD_OUTPUT)
    add_custom_command(TARGET PPB POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${MOD_OUTPUT}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:PPB>" "${MOD_OUTPUT}/"
        COMMENT "Copying PPB.dll to ${MOD_OUTPUT}"
    )
endif()
