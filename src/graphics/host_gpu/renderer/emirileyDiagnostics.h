#ifndef EMULATOR_SRC_GRAPHICS_HOST_GPU_RENDERER_EMIRILEYDIAGNOSTICS_H_
#define EMULATOR_SRC_GRAPHICS_HOST_GPU_RENDERER_EMIRILEYDIAGNOSTICS_H_

#include <cstdint>
#include <limits>

namespace Libs::Graphics {

class CommandRecorder;
struct GraphicContext;

// Emiriley (--emiriley-diagnostics): what a frame costs, in the session log every 5 s.
//
// - GPU time per shader: a bottom-of-pipe timestamp before and after every draw and dispatch. The
//   span between a pair is charged to its shaders; the span from one command's end to the next
//   command's start (copies, uploads, detiling, barriers the emulator records in between) is
//   charged to "emulator work between commands". Results are read once the GPU made them
//   available, never waited for, so the diagnostics add no stall of their own.
// - Frame pacing: frames, FPS, worst frame and every frame over 100 ms ("hitch") as it happens,
//   with what the emulator did during it (pipelines created, CPU waits on the GPU).
// - The performance panel's counters per frame: draws, dispatches, submits, transfers.
namespace EmirileyDiagnostics {

enum class Kind : uint8_t { Draw, Dispatch };

// Commands that make the GPU wait between draws: counted per frame, and 1 in 32 has its call stack
// captured so the report can say where they come from.
enum class Event : uint8_t { Barrier, Barrier2, RenderingBegin, RenderingEnd, Submit, Count };
void NoteEvent(Event event);

constexpr uint32_t NoStamp = std::numeric_limits<uint32_t>::max();

[[nodiscard]] bool Enabled();

// Before a draw or dispatch: records its first timestamp. `first`/`second`: the shader hashes
// (draw: vertex and pixel; dispatch: compute and 0). `submit_tick`: the command buffer the command
// goes into (CommandScheduler::CurrentTick()), to tell the gaps inside a submit from those between
// submits. Returns the pair to pass to End(), or NoStamp.
[[nodiscard]] uint32_t Begin(GraphicContext& graphics, const CommandRecorder& recorder, Kind kind,
                             uint64_t first, uint64_t second, uint64_t submit_tick);
void                   End(const CommandRecorder& recorder, uint32_t pair);

// Once per frame the game flips: collects the timestamps the GPU finished and writes the report.
void OnFrame();

// A texture went to the GPU: the guest range, the bytes sent, its size and format, and why (the
// image's state when it was refreshed). The report lists the images sent most and how often the
// same one comes back.
// `cpu_ms`: the time the refresh took on the CPU. An image sent again and again is also compared,
// in 64 KB blocks, with its guest bytes at its previous upload: how much of it really changed.
void NoteTextureUpload(uint64_t address, uint64_t guest_size, uint64_t bytes, uint32_t width,
                       uint32_t height, uint32_t format, const char* reason, double cpu_ms);

// The CPU waited this long for the GPU (MasterSemaphore::Wait): the call stack is captured and the
// report lists the stacks that waited most, as offsets in kyty_emulator.exe (resolve them with the
// linker map of the build).
void NoteGpuWait(double milliseconds);

// A draw had to wait for its pipeline (it could not be skipped): why, and how long it took.
void NotePipelineWait(const char* reason, double milliseconds, uint64_t vs, uint64_t ps);

// The texture cache freed an image to save memory. `gpu_written`: the GPU had written it, so what
// comes back from guest memory may be stale (a suspect for garbage textures).
void NoteTextureEviction(uint64_t address, uint64_t size, bool gpu_written, bool pressured);

} // namespace EmirileyDiagnostics

} // namespace Libs::Graphics

#endif /* EMULATOR_SRC_GRAPHICS_HOST_GPU_RENDERER_EMIRILEYDIAGNOSTICS_H_ */
