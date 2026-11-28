#ifndef KYTY_COMMON_EMULATOR_CONFIG_H_
#define KYTY_COMMON_EMULATOR_CONFIG_H_

#include "common/common.h"

#include <cstddef>
#include <array>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace Config {

void Initialize();
void Shutdown();

struct Lifecycle {
	static constexpr const char* name       = "Config";
	static constexpr auto        initialize = Config::Initialize;
	static constexpr auto        shutdown   = Config::Shutdown;
};

enum class LogDirection { Silent, Console, File };

enum class PresentMode { Fifo, Mailbox, Immediate };

enum class PssrUpscaler { Linear, DLSS, FSR };

// What the emulator does when the pipelines it has to compile ahead of the game would take long:
// ask the player whether to wait for them or play at once, wait without asking, or play at once.
enum class PipelinePrecompile { Ask, Wait, Play };

using Keymap = std::vector<std::string>;
using ControllerColor = std::array<uint8_t, 3>;

// Stages of the emulated GPU that run on threads of their own; see GpuPipelineStages().
enum GpuPipelineStage : uint32_t {
	GPU_PIPELINE_RECORDING = 1u << 0u, // Vulkan command recording and submission.
	// The command processor runs ahead of the execution of the operations it produces.
	GPU_PIPELINE_COMMAND_PROCESSOR = 1u << 1u,
	// Shader programs and resource tables of draws are resolved ahead of their execution
	// (requires the command processor stage).
	GPU_PIPELINE_RESOLVE = 1u << 2u,
	GPU_PIPELINE_ALL =
	    GPU_PIPELINE_RECORDING | GPU_PIPELINE_COMMAND_PROCESSOR | GPU_PIPELINE_RESOLVE,
};

constexpr uint32_t DEFAULT_CONSOLE_LANGUAGE = 1;
constexpr uint32_t MAX_CONSOLE_LANGUAGE     = 29;
constexpr std::size_t MAX_USER_NAME_LENGTH = 16;
constexpr int32_t DEFAULT_USER_ID           = 1000;

constexpr int     MAX_PLAYERS         = 4;
constexpr int32_t PLAYER_USER_ID_STEP = 0x100;
constexpr int32_t MAX_USER_ID =
    std::numeric_limits<int32_t>::max() - (MAX_PLAYERS - 1) * PLAYER_USER_ID_STEP;

constexpr bool IsConfiguredUserIdValid(int32_t user_id) {
	constexpr int32_t USER_ID_EVERYONE = 0xfe;
	constexpr int32_t USER_ID_SYSTEM   = 0xff;
	return user_id >= 0 && user_id <= MAX_USER_ID && user_id != USER_ID_EVERYONE &&
	       user_id != USER_ID_SYSTEM;
}

struct ConfigOptions {
	uint32_t               screen_width                = 1280;
	uint32_t               screen_height               = 720;
	std::string            user_name                   = "Kyty";
	int32_t                user_id                     = DEFAULT_USER_ID;
	std::string            audio_input_device;
	std::optional<ControllerColor> controller_color;
	uint32_t               controller_speaker_volume      = 50;
	uint32_t               controller_vibration_intensity = 100;
	// 0 shares player 1 with the first gamepad; 1..MAX_PLAYERS dedicates that player to the keyboard.
	uint32_t               keyboard_player                = 0;
	PresentMode            present_mode                = PresentMode::Mailbox;
	int32_t                gpu_index                   = -1;
	bool                   fullscreen_enabled          = false;
	bool                   hdr_enabled                 = false;
	bool                   hide_cursor_enabled         = false;
	bool                   stretch_enabled             = false;
	bool                   splash_enabled              = true;
	bool                   vr_enabled                  = false;
	bool                   pro_enabled                 = false;
	PssrUpscaler           pssr_upscaler               = PssrUpscaler::Linear;
	std::filesystem::path  dlss_folder;
	uint32_t               dlss_preset                 = 0; // 0 is the model default
	std::filesystem::path  fsr_folder;
	bool                   amd_cpu_enabled             = false;
	bool                   guest_tsc_enabled           = false;
	bool                   network_connected           = false;
	bool                   psn_emulation_enabled       = false;
	uint32_t               vblank_frequency            = 60;
	// Emiriley: frames per second at most (0: as the game flips). 30 shows each frame for two
	// vblanks at 60 Hz, like a game that sets a 30 Hz flip rate on the console.
	uint32_t               fps_limit                   = 0;
	// Emiriley: GPU time per shader, frame pacing and counters in the session log every 5 s.
	bool                   emiriley_diagnostics        = false;
	// Emiriley: on GPUs with much memory the texture cache frees images only past ~65% of the
	// budget and after ~4 s unused, instead of from 7.5 GB and after 16 frames (fewer re-uploads).
	bool                   keep_textures               = false;
	// Emiriley (Windows): commit guest direct memory when the game maps it, not 12+ GB at start.
	bool                   lazy_direct_memory          = false;
	// Emiriley (experimental): no barrier when a render target goes back to an access it covers.
	bool                   relaxed_target_barriers     = false;
	// Emiriley (experimental): finished command lists wait for the next queued one before a submit.
	bool                   batch_submits               = false;
	// Emiriley: GET_LOD_STATS emulation with fewer atomics / without recording (experimental).
	bool                   fast_mip_stats              = false;
	bool                   skip_mip_stats              = false;
	uint32_t               console_language            = DEFAULT_CONSOLE_LANGUAGE;
	bool                   vulkan_validation_enabled   = false;
	bool                   shader_validation_enabled   = false;
	bool                   shader_cache_enabled        = false;
	bool                   pipeline_catalog_enabled   = true;
	bool                   pipeline_catalog_record    = false;
	PipelinePrecompile     pipeline_precompile         = PipelinePrecompile::Ask;
	LogDirection           shader_log_direction        = LogDirection::Silent;
	std::filesystem::path  shader_log_folder           = "_Shaders";
	bool                   command_buffer_dump_enabled = false;
	std::filesystem::path  command_buffer_dump_folder  = "_Buffers";
	bool                   graphics_debug_dump_enabled = false;
	LogDirection           printf_direction            = LogDirection::Silent;
	std::filesystem::path  printf_output_file          = "_kyty.txt";
	// See GetErrorLogFile(). Empty: none.
	std::filesystem::path  error_log_file;
	bool                   profiler_enabled            = false;
	bool                   spirv_debug_printf_enabled  = false;
	bool                   gpu_assisted_validation_enabled = false;
	bool                   renderdoc_enabled           = false;
	bool                   readback_linear_images      = false;
	bool                   readback_tiled_images       = false;
	bool                   readback_storage_images     = false;
	bool                   sync_raw_image_buffers      = false;
	uint32_t               flush_draws                 = 0; // 0 is off
	bool                   tessellation_enabled        = false;
	bool                   occlusion_queries_enabled   = false;
	bool                   relaxed_shader_float        = false;
	bool                   native_rt                   = false;
	bool                   background_pipelines        = false;
	bool                   rt_stats_enabled            = false;
	bool                   trophy_enabled              = true;
	uint32_t               trophy_duration_seconds     = 6;
	bool                   perf_overlay_enabled            = false;
	bool                   playgo_hack_enabled         = false;
	bool                   skip_notice_screen          = false;
	uint32_t               gpu_pipeline_stages         = GPU_PIPELINE_ALL;
#if KYTY_PLATFORM == KYTY_PLATFORM_WINDOWS
	bool red_zone_protection_enabled = false;
#endif
	Keymap keymap;
	// Ordinary boots need a non-null argv[0]; --guest-exec supplies the caller's arguments.
	std::vector<std::string> guest_arguments {""};
};

void Load(const ConfigOptions& cfg);

uint32_t GetScreenWidth();
uint32_t GetScreenHeight();
const std::string& GetUserName();
int32_t  GetUserId();
const std::string& GetAudioInputDevice();
const std::optional<ControllerColor>& GetControllerColor();
uint32_t GetControllerSpeakerVolume();
uint32_t GetControllerVibrationIntensity();
uint32_t GetKeyboardPlayer();
// Player 0 is the configured user; later players derive their IDs from it.
int32_t  GetPlayerUserId(int player);
// Returns -1 when the user ID does not belong to any player.
int      GetPlayerFromUserId(int32_t user_id);
// Players after the first are guests: they have no profile, trophies or NP account.
bool     IsGuestUserId(int32_t user_id);
PresentMode GetPresentMode();
int32_t GetGpuIndex();
bool     FullscreenEnabled();
bool     HdrEnabled();
bool     HideCursorEnabled();
bool     StretchEnabled();
bool     VrEnabled();
bool     Ps5ProEnabled();
PssrUpscaler GetPssrUpscaler();
const std::filesystem::path& GetDlssFolder();
uint32_t GetDlssPreset();
const std::filesystem::path& GetFsrFolder();
bool     AmdCpuEnabled();
bool     GuestTscEnabled();
bool     IsNetworkConnected();
bool     PsnEmulationEnabled();
uint32_t GetVblankFrequency();
// Vblanks each frame stays on screen at least: 1 without --fps-limit.
uint32_t GetMinFlipInterval();
bool     EmirileyDiagnosticsEnabled();
bool     KeepTexturesEnabled();
bool     LazyDirectMemoryEnabled();
bool     RelaxedTargetBarriersEnabled();
bool     BatchSubmitsEnabled();
bool     FastMipStatsEnabled();
bool     SkipMipStatsEnabled();
uint32_t GetConsoleLanguage();
bool     VulkanValidationEnabled();

bool                   ShaderValidationEnabled();
bool                   ShaderCacheEnabled();
// Programs and pipelines named in the title's pipeline catalog are created once the guest maps
// their shaders.
bool                   PipelineCatalogEnabled();
// The programs and pipelines the session creates are added to the title's catalog in
// _PipelineCache.
bool                   PipelineCatalogRecord();
// See PipelinePrecompile.
PipelinePrecompile     GetPipelinePrecompile();
LogDirection           GetShaderLogDirection();
std::filesystem::path  GetShaderLogFolder();

bool                  CommandBufferDumpEnabled();
std::filesystem::path GetCommandBufferDumpFolder();

bool GraphicsDebugDumpEnabled();

LogDirection          GetPrintfDirection();
std::filesystem::path GetPrintfOutputFile();
// --error-log: the console messages of the session and the report of a fatal error, without the
// printf log (see Log::WriteToSessionLog).
std::filesystem::path GetErrorLogFile();

bool ProfilerEnabled();

bool SpirvDebugPrintfEnabled();

bool GpuAssistedValidationEnabled();

bool RenderDocEnabled();
bool ReadbackLinearImagesEnabled();
bool ReadbackTiledImagesEnabled();
bool ReadbackStorageImagesEnabled();
bool SyncRawImageBuffersEnabled();
uint32_t GetFlushDraws();
bool TessellationEnabled();
bool OcclusionQueriesEnabled();
bool RelaxedShaderFloatEnabled();
bool NativeRtEnabled();
// --background-pipelines: draws whose new pipeline the driver is still compiling are skipped
// instead of waiting for it.
bool BackgroundPipelinesEnabled();
// Experimental, --native-rt, like NativeRtEnabled(): the ray tracing
// passes the shader recompiler recognizes trace with the host's ray tracing hardware (see
// NativeRayTracing). Off, the device enables no ray tracing feature and no shader is patched.
bool NativeRayTracingEnabled();
// With native ray tracing: the patched shaders count on the GPU the rays they send back to the
// guest traversal, for the "[RT]" summaries (see NativeRayTracing). Costs a ballot per wave.
bool RayTracingStatsEnabled();
bool TrophyEnabled();
uint32_t GetTrophyDurationSeconds();
bool PlayGoHackEnabled();
bool SkipNoticeScreen();
// GpuPipelineStage bits (all of them; tools and tests without a configuration run the GPU inline).
uint32_t GpuPipelineStages();

// Threads of a pipelined GPU. KYTY_GPU_THREAD_CPUS lists the logical processors the command
// processor, execution, recording, resolve and host copy threads are pinned to ("off" leaves
// them unpinned); KYTY_GPU_THREAD_PRIORITY=0 keeps their normal priority.
enum class GpuStageThread : uint32_t {
	CommandProcessor = 0,
	Execution        = 1,
	Recording        = 2,
	Resolve          = 3,
	HostCopy         = 4
};
// Applies the priority and affinity of `stage` to the calling thread.
void ConfigureGpuStageThread(GpuStageThread stage);
#if KYTY_PLATFORM == KYTY_PLATFORM_WINDOWS
bool RedZoneProtectionEnabled();
#endif

const Keymap& GetKeymap();
const std::vector<std::string>& GetGuestArguments();

} // namespace Config

#endif /* KYTY_COMMON_EMULATOR_CONFIG_H_ */
