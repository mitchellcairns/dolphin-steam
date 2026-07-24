// Copyright 2008 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "DolphinNoGUI/Platform.h"

#include <OptionParser.h>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <unistd.h>
#else
#include <windows.h>
#endif

#include "Common/Logging/Log.h"
#include "Common/ScopeGuard.h"
#include "Core/Boot/Boot.h"
#include "Core/BootManager.h"
#include "Core/Core.h"
#include "Core/DolphinAnalytics.h"
#include "Core/Host.h"
#include "Core/System.h"

#include <filesystem>

#include "InputCommon/ControllerInterface/ControllerInterface.h"
#include "UICommon/CommandLineParse.h"
#ifdef USE_DISCORD_PRESENCE
#include "UICommon/DiscordPresence.h"
#endif
#include "UICommon/Steam/SteamManager.h"
#include "UICommon/Steam/SteamShortcut.h"
#include "UICommon/UICommon.h"

static std::unique_ptr<Platform> s_platform;

static void signal_handler(int)
{
  constexpr char message[] = "A signal was received. A second signal will force Dolphin to stop.\n";
#ifdef _WIN32
  puts(message);
#else
  if (write(STDERR_FILENO, message, sizeof(message)) < 0)
  {
  }
#endif

  s_platform->RequestShutdown();
}

std::vector<std::string> Host_GetPreferredLocales()
{
  return {};
}

void Host_PPCSymbolsChanged()
{
}

void Host_PPCBreakpointsChanged()
{
}

bool Host_UIBlocksControllerState()
{
  return false;
}

void Host_Message(const HostMessageID id)
{
  if (id == HostMessageID::WMUserStop)
    s_platform->Stop();
}

void Host_UpdateTitle(const std::string& title)
{
  s_platform->SetTitle(title);
}

void Host_UpdateDisasmDialog()
{
}

void Host_JitCacheInvalidation()
{
}

void Host_JitProfileDataWiped()
{
}

void Host_RequestRenderWindowSize(int width, int height)
{
}

bool Host_RendererHasFocus()
{
  return s_platform->IsWindowFocused();
}

bool Host_RendererHasFullFocus()
{
  // Mouse capturing isn't implemented
  return Host_RendererHasFocus();
}

bool Host_RendererIsFullscreen()
{
  return s_platform->IsWindowFullscreen();
}

bool Host_TASInputHasFocus()
{
  return false;
}

void Host_YieldToUI()
{
}

void Host_TitleChanged()
{
#ifdef USE_DISCORD_PRESENCE
  Discord::UpdateDiscordPresence();
#endif
}

void Host_UpdateDiscordClientID(const std::string& client_id)
{
#ifdef USE_DISCORD_PRESENCE
  Discord::UpdateClientID(client_id);
#endif
}

bool Host_UpdateDiscordPresenceRaw(const std::string& details, const std::string& state,
                                   const std::string& large_image_key,
                                   const std::string& large_image_text,
                                   const std::string& small_image_key,
                                   const std::string& small_image_text,
                                   const int64_t start_timestamp, const int64_t end_timestamp,
                                   const int party_size, const int party_max)
{
#ifdef USE_DISCORD_PRESENCE
  return Discord::UpdateDiscordPresenceRaw(details, state, large_image_key, large_image_text,
                                           small_image_key, small_image_text, start_timestamp,
                                           end_timestamp, party_size, party_max);
#else
  return false;
#endif
}

std::unique_ptr<GBAHostInterface> Host_CreateGBAHost(std::weak_ptr<HW::GBA::Core> core)
{
  return nullptr;
}

static std::unique_ptr<Platform> GetPlatform(const optparse::Values& options)
{
  std::string platform_name = static_cast<const char*>(options.get("platform"));

#if HAVE_X11
  if (platform_name == "x11" || platform_name.empty())
    return Platform::CreateX11Platform();
#endif

#ifdef __linux__
  if (platform_name == "fbdev" || platform_name.empty())
    return Platform::CreateFBDevPlatform();
#endif

#ifdef _WIN32
  if (platform_name == "win32" || platform_name.empty())
    return Platform::CreateWin32Platform();
#endif
#ifdef __APPLE__
  if (platform_name == "macos" || platform_name.empty())
    return Platform::CreateMacOSPlatform();
#endif

  if (platform_name == "headless" || platform_name.empty())
    return Platform::CreateHeadlessPlatform();

  return nullptr;
}

#ifdef _WIN32
#define main app_main
#endif

int main(const int argc, char* argv[])
{
  const auto parser =
      CommandLineParse::CreateParser(CommandLineParse::ParserOptions::OmitGUIOptions);
  parser->add_option("-p", "--platform")
      .action("store")
      .help("Window platform to use [%choices]")
      .choices({"headless"
#ifdef __linux__
                ,
                "fbdev"
#endif
#if HAVE_X11
                ,
                "x11"
#endif
#ifdef _WIN32
                ,
                "win32"
#endif
#ifdef __APPLE__
                ,
                "macos"
#endif
      });

  optparse::Values& options = CommandLineParse::ParseArguments(parser.get(), argc, argv);
  std::vector<std::string> args = parser->args();

  std::optional<std::string> save_state_path;
  if (options.is_set("save_state"))
  {
    save_state_path = static_cast<const char*>(options.get("save_state"));
  }

  std::string user_directory;
  if (options.is_set("user"))
    user_directory = static_cast<const char*>(options.get("user"));

  UICommon::SetUserDirectory(user_directory);
  UICommon::Init();

  // These two must run after UICommon::Init(): AddGameShortcut()/etc. write into the user's real
  // config directory via File::GetUserPath(), which isn't set up correctly until
  // SetUserDirectory() has run - and logging isn't initialized before Init() either, so any
  // errors from these calls would otherwise vanish silently. They also have to run before the
  // boot-parameter parsing below, since neither passes -e/--nand-title/a positional arg and
  // that block's fallback is to print help and exit.
  if (options.is_set("add_steam_shortcut"))
  {
    std::string shortcut_target = static_cast<const char*>(options.get("add_steam_shortcut"));
    std::string game_title = std::filesystem::path(shortcut_target).stem().string();
    if (UICommon::SteamShortcutManager::AddGameShortcut(game_title, shortcut_target))
      printf("Successfully added shortcut for '%s' to Steam.\n", game_title.c_str());
    else
      printf("Failed to add shortcut for '%s' to Steam.\n", game_title.c_str());
    UICommon::Shutdown();
    return 0;
  }

  if (options.is_set("set_steam_launch_options"))
  {
    const std::string arg = static_cast<const char*>(options.get("set_steam_launch_options"));
    const size_t separator = arg.find('|');
    if (separator == std::string::npos)
    {
      fprintf(stderr, "Expected format: <app_name>|<launch_options>\n");
      UICommon::Shutdown();
      return 1;
    }
    const std::string app_name = arg.substr(0, separator);
    const std::string launch_options = arg.substr(separator + 1);
    if (UICommon::SteamShortcutManager::SetShortcutLaunchOptions(app_name, launch_options))
      printf("Successfully updated LaunchOptions for Steam shortcut '%s'.\n", app_name.c_str());
    else
      printf("Failed to update '%s' - no Steam shortcut with that name was found.\n",
             app_name.c_str());
    UICommon::Shutdown();
    return 0;
  }

  std::unique_ptr<BootParameters> boot;
  bool game_specified = false;
  if (options.is_set("exec"))
  {
    const std::list<std::string> paths_list = options.all("exec");
    const std::vector<std::string> paths{std::make_move_iterator(std::begin(paths_list)),
                                         std::make_move_iterator(std::end(paths_list))};
    boot = BootParameters::GenerateFromFile(
        paths, BootSessionData(save_state_path, DeleteSavestateAfterBoot::No));
    game_specified = true;
  }
  else if (options.is_set("nand_title"))
  {
    const std::string hex_string = static_cast<const char*>(options.get("nand_title"));
    if (hex_string.length() != 16)
    {
      fprintf(stderr, "Invalid title ID\n");
      parser->print_help();
      UICommon::Shutdown();
      return 1;
    }
    const u64 title_id = std::stoull(hex_string, nullptr, 16);
    boot = std::make_unique<BootParameters>(BootParameters::NANDTitle{title_id});
  }
  else if (args.size())
  {
    boot = BootParameters::GenerateFromFile(
        args.front(), BootSessionData(save_state_path, DeleteSavestateAfterBoot::No));
    args.erase(args.begin());
    game_specified = true;
  }
  else
  {
    parser->print_help();
    UICommon::Shutdown();
    return 0;
  }

  if (options.is_set("steam_mode"))
  {
    const auto steam_init_result = UICommon::SteamManager::GetInstance().Initialize();
    if (steam_init_result == UICommon::SteamInitResult::RestartingThroughSteam)
    {
      // Steam is relaunching us through the client; this process must exit now.
      UICommon::Shutdown();
      return 0;
    }
    if (steam_init_result == UICommon::SteamInitResult::Success)
    {
      UICommon::SteamManager::GetInstance().SetSteamMode(true);
    }
    else
    {
      ERROR_LOG_FMT(COMMON, "Steam Mode requested but SteamAPI init failed; Steam Input unavailable");
    }
  }

  // Config must be fully loaded (and, in --steam-mode, the forced-fullscreen override already
  // applied) before the platform creates its render window: window creation reads
  // MAIN_FULLSCREEN and the saved window position/size directly out of Config.
  s_platform = GetPlatform(options);
  if (!s_platform || !s_platform->Init())
  {
    fprintf(stderr, "No platform found, or failed to initialize.\n");
    UICommon::Shutdown();
    return 1;
  }

  const WindowSystemInfo wsi = s_platform->GetWindowSystemInfo();

  UICommon::InitControllers(wsi);

  // Steam Mode intentionally does NOT override GCPadNew.ini - it uses whatever the user has
  // configured/calibrated normally (e.g. via any Dolphin GUI build, which shares the same
  // Documents/Dolphin Emulator/Config/GCPadNew.ini regardless of which Dolphin build wrote it).

  if (options.is_set("steam_mode"))
  {
    // ControllerInterface::Init() (called from InitControllers() above) only ever calls
    // RefreshDevices() once, at that exact moment. In a Qt build, the Controllers config window's
    // "Refresh" button is the only other caller - there's no such thing here, so whatever devices
    // existed at that single instant are all this process will ever see. For a Steam-launched
    // non-Steam shortcut, that instant lands only ~1s after Steam finishes swapping this
    // process's tracked identity from the shortcut's own app ID to the spoofed one (see
    // SteamManager::Initialize's ForceInputAppId comment) - not enough time in practice for Steam
    // to finish handing the physical controller to the new session (confirmed: neither the
    // SteamInput nor the stock XInput backend saw any device on that first pass in testing, where
    // both later succeeded once retried manually via a GUI's Refresh button). Retry a few times
    // here so this race gets the same chance to resolve that manual refreshing gave it.
    for (int i = 0; i < 6; ++i)
    {
      std::this_thread::sleep_for(std::chrono::seconds(1));
      g_controller_interface.RefreshDevices();
    }
  }

  Common::ScopeGuard ui_common_guard([] {
    UICommon::ShutdownControllers();
    UICommon::Shutdown();
  });

  if (save_state_path && !game_specified)
  {
    fprintf(stderr, "A save state cannot be loaded without specifying a game to launch.\n");
    return 1;
  }

  auto core_state_changed_hook = Core::AddOnStateChangedCallback([](const Core::State state) {
    if (state == Core::State::Uninitialized)
      s_platform->Stop();
  });

#ifdef _WIN32
  std::signal(SIGINT, signal_handler);
  std::signal(SIGTERM, signal_handler);
#else
  // Shut down cleanly on SIGINT and SIGTERM
  struct sigaction sa;
  sa.sa_handler = signal_handler;
  sigemptyset(&sa.sa_mask);
  sa.sa_flags = SA_RESTART | SA_RESETHAND;
  sigaction(SIGINT, &sa, nullptr);
  sigaction(SIGTERM, &sa, nullptr);
#endif

  DolphinAnalytics::Instance().ReportDolphinStart("nogui");

  if (!BootManager::BootCore(Core::System::GetInstance(), std::move(boot), wsi))
  {
    fprintf(stderr, "Could not boot the specified file\n");
    return 1;
  }

#ifdef USE_DISCORD_PRESENCE
  Discord::UpdateDiscordPresence();
#endif

  s_platform->MainLoop();
  Core::Stop(Core::System::GetInstance());

  Core::Shutdown(Core::System::GetInstance());
  s_platform.reset();

  return 0;
}

#ifdef _WIN32
int wmain(int, wchar_t*[], wchar_t*[])
{
  std::vector<std::string> args = Common::CommandLineToUtf8Argv(GetCommandLineW());
  const int argc = static_cast<int>(args.size());
  std::vector<char*> argv(args.size());
  for (size_t i = 0; i < args.size(); ++i)
    argv[i] = args[i].data();

  return main(argc, argv.data());
}

#undef main
#endif
