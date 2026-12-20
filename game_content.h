// The Full Package is two discs. Disc 1 is the game. Disc 2 installs the rest on a console's hard
// disk: title update 3 for the executable and four packages with the add-ons. The app does what that
// disc's installer does, with the files where they are: title_update.bin next to the disc image and
// the packages in a DLC folder beside it.
//
// The translated code is the updated executable, so the update is not optional.

#pragma once

#include <chrono>
#include <filesystem>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>

#include <rex/filesystem/file_system.h>
#include <rex/filesystem/mount.h>
#include <rex/kernel/title_paths.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/ppc/image.h>
#include <rex/xam/content_manager.h>

namespace sr3 {

inline constexpr const char* kTitleUpdate = "title_update.bin";

// The Third Pack, The Second, The First and The Fourth.
inline constexpr const char* kPackages[] = {
    "15E7D80C51B8AEFA298F7446F9A617C3B5D735D954", "56A41823AAAFAD98E2647400E37B17CEF662677554",
    "89BF5F2631E4146B4E6E05A4D49948E308E1898054", "A78A13B309964BE4C87173F4E25C809F45E5DC6E54"};

inline bool HasTitleUpdate(const std::filesystem::path& folder) {
  std::error_code ec;
  return std::filesystem::is_regular_file(folder / kTitleUpdate, ec);
}

namespace detail {

inline rex::ppc::RegisterModulesFunc g_register_modules = nullptr;

// Mounts the update package as the console's update: drive. The runtime looks for the executable's
// patch next to the executable, in the disc image, so a link sends that one name to the package.
inline void MountTitleUpdate(rex::kernel::TitleRuntime& title) {
  // Not under \Device\Harddisk0: the runtime answers for all of that device itself.
  constexpr std::string_view kUpdate = "\\Device\\TitleUpdate";
  rex::filesystem::IFileSystem& files = title.GetFileSystem();
  const std::filesystem::path package =
      title.GetTitlePaths().game_root.Get().parent_path() / kTitleUpdate;
  if (auto mounted = files.Mount(
          {std::string(kUpdate), rex::filesystem::ProviderType::kSTFS, package, {}, {}});
      !mounted) {
    REXLOG_ERROR("Title update '{}' cannot be used: {}", package.string(),
                 mounted.error().GetDescription());
    return;
  }
  const auto game = files.FindLink("game:");
  if (!game) {
    REXLOG_ERROR("Title update: game: is not linked");
    return;
  }
  const auto drive = files.Link("update:", kUpdate);
  const auto patch =
      files.Link(*game + "\\default.xexp", std::string(kUpdate) + "\\default.xexp");
  REXLOG_INFO("Title update mounted{} for {}", drive && patch ? "" : ", but not linked,", *game);
}

}  // namespace detail

// The image with the update mounted at the one moment it can be: after the runtime has made its
// drives and before it loads the executable.
inline rex::ppc::PPCImage WithTitleUpdate(rex::ppc::PPCImage image) {
  detail::g_register_modules = image.register_modules;
  image.register_modules = [](rex::kernel::IModuleRegistry& modules) {
    if (rex::kernel::TitleRuntime* title = REX_RUNTIME()) {
      detail::MountTitleUpdate(*title);
    }
    if (detail::g_register_modules) {
      detail::g_register_modules(modules);
    }
  };
  return image;
}

// Registers the add-on packages found in the DLC folder. They are read where they are, so
// this only writes a note for each and takes milliseconds; doing it at every start keeps the notes
// right when iOS moves the app's folder. The game runs without any of them.
inline void RegisterPackages(rex::kernel::TitleRuntime& title) {
  const auto start = std::chrono::steady_clock::now();
  const std::filesystem::path folder = title.GetTitlePaths().game_root.Get().parent_path() / "DLC";
  int ready = 0;
  for (const char* name : kPackages) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(folder / name, ec)) {
      REXLOG_INFO("Add-on package '{}' is not there", name);
      continue;
    }
    rex::xam::InstallOptions options;
    options.require_running_title = true;
    options.extract = false;
    if (auto result = title.GetContentManager().InstallContent(folder / name, options); !result) {
      REXLOG_ERROR("Add-on package '{}' failed: {}", name, result.error().GetDescription());
      continue;
    }
    ++ready;
  }
  REXLOG_INFO("Add-ons: {} of {} packages ready in {} ms", ready, std::size(kPackages),
              std::chrono::duration_cast<std::chrono::milliseconds>(
                  std::chrono::steady_clock::now() - start)
                  .count());
}

}  // namespace sr3
