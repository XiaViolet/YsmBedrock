add_rules("mode.debug", "mode.release")
add_repositories("levimc-repo https://github.com/LiteLDev/xmake-repo.git")
set_project("YsmBedrock")
set_version("0.29.52")
set_languages("c++20")
set_runtimes("MD")
set_toolchains("clang-cl")
includes("packages/*.lua")
option("equipment_backend")
    set_default("legacy")
    set_values("legacy", "native", "compare")
    set_description("Player-skin add-on equipment: released path or LeviLamina 26.60.13 native pose")
option_end()
local equipment_backend = get_config("equipment_backend") or "legacy"
if equipment_backend == "legacy" then
    add_requires("levilamina 26.60.12", {configs = {target_type = "client"}})
else
    add_requires("levilamina 26.60.13", {configs = {target_type = "client"}})
end
add_requires("levibuildscript 0.6.1")
add_requires("tacz-sdk 1.2.0-beta.2")
add_requires("tacz-sdk-beta3 1.2.0-beta.3")
add_requires("miniz 3.1.0")
add_requires("libjpeg-turbo 3.1.2", {configs = {shared = false}})
add_requires("libwebp 1.6.0", {configs = {shared = false}})
add_requires("libavif 1.4.2", {configs = {shared = false}})
add_requires("libopusfile 0.12+20260328")

local core_sources = {
    "src/ModelPack.cpp", "src/ModelLibrary.cpp", "src/ModelTargets.cpp",
    "src/ContentHash.cpp", "src/ImageCodec.cpp", "src/LegacyBundle.cpp",
    "src/ClientGeometry.cpp", "src/BoneVisual.cpp", "src/ModelPreview.cpp", "src/PreviewDepthRenderer.cpp",
    "src/AnimationSampler.cpp", "src/AnimationControllers.cpp",
    "src/CodedAnimationPlayer.cpp", "src/DefaultAnimations.cpp",
    "src/HandAnimationController.cpp", "src/EntityQueries.cpp", "src/JavaVanillaInputs.cpp",
    "src/Molang.cpp", "src/MolangPhysics.cpp", "src/MolangRoaming.cpp", "src/MolangRoamingSession.cpp",
    "src/ModelAudio.cpp", "src/ModelParticles.cpp", "src/ModelRelay.cpp", "src/RoomAssets.cpp", "src/RoomProtocol.cpp", "src/ReplacedModelAssignments.cpp",
    "src/YsmUi.cpp", "src/YsmUiLayout.cpp", "src/UiMesh.cpp", "src/UiTextAtlas.cpp"
}

-- 分层目录按通配收录：新增 TU 不再需要改构建脚本。
local layered_sources = {"src/ui/*.cpp", "src/ui/screens/*.cpp", "src/mod/*.cpp", "src/molang/*.cpp"}

local function configure_shared_sources()
    add_packages("levilamina", "miniz", "libjpeg-turbo", "libwebp", "libavif", "libopusfile")
    add_syslinks("bcrypt", "user32", "gdi32", "winhttp", "crypt32", "d3d11", "d3dcompiler")
    add_defines("NOMINMAX", "UNICODE", "_HAS_CXX23=1")
    add_cxflags("/utf-8", "/W4", "/EHsc")
    add_includedirs("src")
    add_files(table.unpack(core_sources))
    add_files(table.unpack(layered_sources))
end

target("ysm-tacz-beta3")
    set_default(false)
    set_kind("object")
    add_packages("tacz-sdk-beta3")
    add_defines("NOMINMAX")
    add_cxflags("/utf-8", "/EHsc")
    add_files("src/TaczBeta3.cpp")

target("YsmBedrock")
    set_kind("shared")
    add_deps("ysm-tacz-beta3", {inherit = false})
    if equipment_backend ~= "legacy" then add_defines("YSM_LL13_EQUIPMENT") end
    if equipment_backend == "compare" then add_defines("YSM_COMPARE_EQUIPMENT") end
    after_build(function (target)
        io.writefile(path.join(target:targetdir(), "ysm-equipment-backend.txt"), equipment_backend)
    end)
    add_shflags("/MAP", "/DELAYLOAD:tacz.dll", {force = true})
    add_packages("tacz-sdk")
    add_syslinks("delayimp")
    add_rules("@levibuildscript/linkrule")
    configure_shared_sources()
    add_syslinks("shell32", "ole32", "uuid", "psapi")
    add_files("src/Native*.cpp", "src/AnimationRuntime.cpp", "src/SkinRuntime.cpp",
        "src/TaczCompat.cpp", "src/MemoryOperators.cpp", "src/Mod.cpp")

target("ysm-inspect")
    set_default(false)
    set_kind("binary")
    configure_shared_sources()
    add_files("tools/inspect.cpp")

target("YsmAttachableProbe")
    set_default(false)
    set_kind("shared")
    add_rules("@levibuildscript/linkrule")
    add_packages("levilamina")
    add_defines("NOMINMAX", "_HAS_CXX23=1")
    add_cxflags("/utf-8", "/EHsc")
    add_files("tests/native_attachable_probe.cpp", "src/MemoryOperators.cpp")

target("ysm-menu-touch-test")
    set_default(false)
    set_kind("binary")
    configure_shared_sources()
    add_files("tests/windows_menu_touch.cpp")


target("ysm-localization-test")
    set_default(false)
    set_kind("binary")
    add_includedirs("src")
    add_cxflags("/utf-8")
    add_files("tests/localization_regression.cpp")

target("ysm-preview-performance-test")
    set_default(false)
    set_kind("binary")
    add_includedirs("src")
    add_files("tests/preview_performance_regression.cpp")


target("ysm-native-render-test")
    set_default(false)
    set_kind("binary")
    add_packages("levilamina")
    add_includedirs("src")
    add_cxflags("/utf-8", "/EHsc")
    add_files("tests/native_render_regression.cpp", "src/BoneVisual.cpp")
