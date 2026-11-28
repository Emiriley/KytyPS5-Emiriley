#include "graphics/host_gpu/renderer/emirileyDiagnostics.h"

#include "common/debugCounters.h"
#include "common/emulatorConfig.h"
#include "common/logging/log.h"
#include "graphics/host_gpu/graphicContext.h"
#include "graphics/host_gpu/renderer/commandRecorder.h"
#include "kernel/memory.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include <fmt/format.h>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h> // IWYU pragma: keep
#endif

namespace Libs::Graphics::EmirileyDiagnostics {

namespace {

using Clock   = std::chrono::steady_clock;
using Counter = Common::DebugCounters::Counter;

// Pairs of timestamps in the ring: ~16 frames of 2,000 commands.
constexpr uint32_t Pairs          = 32768;
constexpr auto     ReportPeriod   = std::chrono::seconds(5);
constexpr double   HitchMs        = 100.0;
// A pair the GPU has not finished this long after a later one did was never submitted.
constexpr auto     StuckAfter     = std::chrono::seconds(3);
// A gap longer than this between two commands spans an idle GPU (another submit), not work.
constexpr double   MaxGapMs       = 20.0;
constexpr size_t   TopShown       = 15;
constexpr uint64_t GapKey         = 0;

struct Key {
	uint64_t first  = 0;
	uint64_t second = 0;
	Kind     kind   = Kind::Draw;
	bool     operator==(const Key& other) const = default;
};

struct KeyHash {
	size_t operator()(const Key& key) const noexcept {
		return std::hash<uint64_t> {}(key.first * 0x9E3779B97F4A7C15ull ^ key.second ^
		                               static_cast<uint64_t>(key.kind));
	}
};

struct Cost {
	double   ms    = 0.0;
	uint64_t count = 0;
};

struct CounterSnapshot {
	std::array<uint64_t, static_cast<size_t>(Counter::Count)> values {};
	void Take() {
		for (size_t i = 0; i < values.size(); i++) {
			values[i] = Common::DebugCounters::Get(static_cast<Counter>(i));
		}
	}
	[[nodiscard]] uint64_t Delta(const CounterSnapshot& before, Counter counter) const {
		const auto i = static_cast<size_t>(counter);
		return values[i] - before.values[i];
	}
};

struct TextureKey {
	uint64_t address = 0;
	uint64_t size    = 0;
	bool     operator==(const TextureKey& other) const = default;
};

struct TextureKeyHash {
	size_t operator()(const TextureKey& key) const noexcept {
		return std::hash<uint64_t> {}(key.address * 0x9E3779B97F4A7C15ull ^ key.size);
	}
};

struct TextureUploads {
	uint64_t    count  = 0;
	uint64_t    bytes  = 0;
	double      cpu_ms = 0.0;
	uint64_t    blocks_changed  = 0; // Over the compared uploads.
	uint64_t    blocks_compared = 0;
	uint32_t    width  = 0;
	uint32_t    height = 0;
	uint32_t    format = 0;
	const char* reason = "";
};

constexpr size_t StackDepth = 8;

struct WaitStack {
	std::array<uint64_t, StackDepth> frames {};
	bool operator==(const WaitStack& other) const = default;
};

struct WaitStackHash {
	size_t operator()(const WaitStack& key) const noexcept {
		uint64_t h = 0;
		for (const auto frame: key.frames) {
			h = h * 0x100000001B3ull ^ frame;
		}
		return std::hash<uint64_t> {}(h);
	}
};

// The guest bytes of an image at its last upload, for the images sent most.
struct Shadow {
	std::vector<uint8_t> bytes;
	bool                 valid = false;
};
constexpr uint64_t ShadowBlock    = 64u * 1024u;
constexpr uint64_t ShadowMaxSize  = 32u * 1024u * 1024u;
constexpr size_t   ShadowMaxCount = 16;
// Uploads of one image in the session before it is compared.
constexpr uint64_t ShadowAfter    = 3;

constexpr uint32_t EventStackSample = 32;
constexpr const char* EventName(Event event) {
	switch (event) {
		case Event::Barrier: return "pipeline barriers";
		case Event::Barrier2: return "pipeline barriers (sync2)";
		case Event::RenderingBegin: return "rendering begins";
		case Event::RenderingEnd: return "rendering ends";
		case Event::Submit: return "queue submits";
		default: return "?";
	}
}

struct PipelineWait {
	std::string reason;
	uint64_t    count = 0;
	double      ms    = 0.0;
	double      worst = 0.0;
};

class State {
public:
	bool Init(GraphicContext& graphics) {
		if (m_tried) {
			return m_pool != nullptr;
		}
		m_tried  = true;
		m_device = graphics.device;
		if (!graphics.host_query_reset_enabled) {
			Log::WriteToConsoleAndLog("[EMIRILEY] GPU timing off: the device has no hostQueryReset\n");
			return false;
		}
		uint32_t family_count = 0;
		graphics.physical_device.getQueueFamilyProperties(&family_count, nullptr);
		std::vector<vk::QueueFamilyProperties> families(family_count);
		graphics.physical_device.getQueueFamilyProperties(&family_count, families.data());
		if (graphics.queue_family >= families.size() ||
		    families[graphics.queue_family].timestampValidBits == 0) {
			Log::WriteToConsoleAndLog("[EMIRILEY] GPU timing off: the queue has no timestamps\n");
			return false;
		}
		m_valid_mask = families[graphics.queue_family].timestampValidBits >= 64
		                   ? ~uint64_t {0}
		                   : (uint64_t {1} << families[graphics.queue_family].timestampValidBits) - 1u;
		m_period_ms  = graphics.physical_device_properties.limits.timestampPeriod / 1.0e6;
		vk::QueryPoolCreateInfo info {};
		info.queryType  = vk::QueryType::eTimestamp;
		info.queryCount = Pairs * 2u;
		if (m_device.createQueryPool(&info, nullptr, &m_pool) != vk::Result::eSuccess) {
			m_pool = nullptr;
			Log::WriteToConsoleAndLog("[EMIRILEY] GPU timing off: vkCreateQueryPool failed\n");
			return false;
		}
		m_device.resetQueryPool(m_pool, 0, Pairs * 2u);
		m_keys.resize(Pairs);
		m_ticks.resize(Pairs);
		Log::WriteToConsoleAndLog(fmt::format(
		    "[EMIRILEY] diagnostics on: GPU time per shader, frame pacing and counters every {} s\n",
		    std::chrono::duration_cast<std::chrono::seconds>(ReportPeriod).count()));
		return true;
	}

	uint32_t Begin(GraphicContext& graphics, const CommandRecorder& recorder, Kind kind,
	               uint64_t first, uint64_t second, uint64_t submit_tick) {
		std::lock_guard lock(m_mutex);
		if (!Init(graphics)) {
			return NoStamp;
		}
		if (m_head - m_tail >= Pairs) {
			m_dropped++;
			return NoStamp;
		}
		const auto pair = static_cast<uint32_t>(m_head % Pairs);
		m_head++;
		m_keys[pair]  = {first, second, kind};
		m_ticks[pair] = submit_tick;
		recorder.writeTimestamp(vk::PipelineStageFlagBits::eBottomOfPipe, m_pool, pair * 2u);
		return pair;
	}

	void End(const CommandRecorder& recorder, uint32_t pair) {
		if (pair == NoStamp) {
			return;
		}
		recorder.writeTimestamp(vk::PipelineStageFlagBits::eBottomOfPipe, m_pool, pair * 2u + 1u);
	}

	void NotePipelineWait(const char* reason, double ms, uint64_t vs, uint64_t ps) {
		std::lock_guard lock(m_mutex);
		auto& wait = m_waits[reason];
		wait.reason = reason;
		wait.count++;
		wait.ms += ms;
		if (ms > wait.worst) {
			wait.worst = ms;
		}
		if (ms >= 50.0) {
			Log::WriteToSessionLog(fmt::format(
			    "[EMIRILEY] pipeline wait {:.0f} ms ({}) vs={:016x} ps={:016x}\n", ms, reason, vs, ps));
		}
	}

	void NoteTextureUpload(uint64_t address, uint64_t guest_size, uint64_t bytes, uint32_t width,
	                       uint32_t height, uint32_t format, const char* reason, double cpu_ms) {
		std::lock_guard lock(m_mutex);
		auto& uploads  = m_textures[{address, guest_size}];
		uploads.count++;
		uploads.bytes += bytes;
		uploads.cpu_ms += cpu_ms;
		auto& session_count = m_session_uploads[{address, guest_size}];
		session_count++;
		if (session_count >= ShadowAfter && guest_size <= ShadowMaxSize) {
			auto it = m_shadows.find({address, guest_size});
			if (it == m_shadows.end() && m_shadows.size() < ShadowMaxCount) {
				it = m_shadows.emplace(TextureKey {address, guest_size}, Shadow {}).first;
			}
			if (it != m_shadows.end()) {
				m_scratch.resize(guest_size);
				if (Libs::LibKernel::Memory::TryReadBacking(address, m_scratch.data(), guest_size)) {
					auto& shadow = it->second;
					if (shadow.valid && shadow.bytes.size() == guest_size) {
						for (uint64_t at = 0; at < guest_size; at += ShadowBlock) {
							const auto n = std::min(ShadowBlock, guest_size - at);
							uploads.blocks_changed +=
							    std::memcmp(shadow.bytes.data() + at, m_scratch.data() + at, n) != 0 ? 1u : 0u;
							uploads.blocks_compared++;
						}
					}
					shadow.bytes.swap(m_scratch);
					shadow.valid = true;
				}
			}
		}
		uploads.width  = width;
		uploads.height = height;
		uploads.format = format;
		uploads.reason = reason;
		auto& by_reason = m_upload_reasons[reason];
		by_reason.count++;
		by_reason.bytes += bytes;
		// Sent before in this session: a re-upload.
		if (!m_textures_seen.emplace(TextureKey {address, guest_size}, 0).second) {
			m_reuploads++;
			m_reupload_bytes += bytes;
		}
	}

	void NoteEvent(Event event) {
		const auto index = static_cast<size_t>(event);
		const auto count = m_events[index].fetch_add(1, std::memory_order_relaxed);
		if (count % EventStackSample != 0) {
			return;
		}
		WaitStack stack;
#if defined(_WIN32)
		std::array<void*, StackDepth> frames {};
		const auto captured =
		    RtlCaptureStackBackTrace(2, static_cast<DWORD>(StackDepth), frames.data(), nullptr);
		static const auto base = reinterpret_cast<uint64_t>(GetModuleHandleW(nullptr));
		for (size_t i = 0; i < captured; i++) {
			const auto address = reinterpret_cast<uint64_t>(frames[i]);
			stack.frames[i]    = address >= base ? address - base : address;
		}
#endif
		std::lock_guard lock(m_mutex);
		m_event_stacks[index][stack]++;
	}

	void NoteGpuWait(double ms) {
		WaitStack stack;
#if defined(_WIN32)
		std::array<void*, StackDepth> frames {};
		// Skips this function; inlining may fold the wrapper and MasterSemaphore::Wait.
		const auto captured =
		    RtlCaptureStackBackTrace(1, static_cast<DWORD>(StackDepth), frames.data(), nullptr);
		static const auto base = reinterpret_cast<uint64_t>(GetModuleHandleW(nullptr));
		for (size_t i = 0; i < captured; i++) {
			const auto address = reinterpret_cast<uint64_t>(frames[i]);
			stack.frames[i]    = address >= base ? address - base : address;
		}
#endif
		std::lock_guard lock(m_mutex);
		auto& cost = m_waits_by_stack[stack];
		cost.ms += ms;
		cost.count++;
	}

	void NoteTextureEviction(uint64_t address, uint64_t size, bool gpu_written, bool pressured) {
		std::lock_guard lock(m_mutex);
		m_evictions++;
		m_eviction_bytes += size;
		if (gpu_written) {
			m_gpu_evictions++;
			if (m_gpu_evictions_logged < 40) {
				m_gpu_evictions_logged++;
				Log::WriteToSessionLog(fmt::format(
				    "[EMIRILEY] evicted a GPU-written image {:#014x} ({:.1f} KB){}\n", address,
				    static_cast<double>(size) / 1024.0, pressured ? " under memory pressure" : ""));
			}
		}
	}

	void OnFrame() {
		const auto now = Clock::now();
		std::lock_guard lock(m_mutex);
		if (m_last_frame == Clock::time_point {}) {
			m_last_frame   = now;
			m_report_start = now;
			m_report_counters.Take();
			m_frame_counters.Take();
			return;
		}
		const double frame_ms = std::chrono::duration<double, std::milli>(now - m_last_frame).count();
		m_last_frame = now;
		m_frames++;
		m_worst_ms = std::max(m_worst_ms, frame_ms);
		CounterSnapshot counters;
		counters.Take();
		if (frame_ms >= HitchMs) {
			m_hitches++;
			const auto created = counters.Delta(m_frame_counters, Counter::PipelinesCreated);
			const double create_ms =
			    static_cast<double>(counters.Delta(m_frame_counters, Counter::PipelineCreateNs)) / 1e6;
			const double wait_ms =
			    static_cast<double>(counters.Delta(m_frame_counters, Counter::GpuWaitNs)) / 1e6;
			const double tex_mb =
			    static_cast<double>(counters.Delta(m_frame_counters, Counter::TextureUploadBytes) +
			                        counters.Delta(m_frame_counters, Counter::TextureDownloadBytes)) /
			    1048576.0;
			Log::WriteToSessionLog(fmt::format(
			    "[EMIRILEY] hitch {:.0f} ms at {:.1f} s: {} pipelines created ({:.0f} ms), CPU waited "
			    "on the GPU {:.0f} ms, {:.1f} MB of textures moved\n",
			    frame_ms, Seconds(now), created, create_ms, wait_ms, tex_mb));
		}
		m_frame_counters = counters;
		Collect(now);
		if (now - m_report_start >= ReportPeriod) {
			Report(now, counters);
		}
	}

private:
	double Seconds(Clock::time_point now) const {
		return std::chrono::duration<double>(now - m_start).count();
	}

	// Reads the pairs the GPU finished, oldest first, and frees their slots.
	void Collect(Clock::time_point now) {
		if (m_pool == nullptr) {
			return;
		}
		while (m_tail < m_head) {
			const auto first = static_cast<uint32_t>(m_tail % Pairs);
			const auto run   = static_cast<uint32_t>(std::min<uint64_t>(m_head - m_tail, Pairs - first));
			m_results.resize(static_cast<size_t>(run) * 4u);
			(void)m_device.getQueryPoolResults(
			    m_pool, first * 2u, run * 2u, m_results.size() * sizeof(uint64_t), m_results.data(),
			    2u * sizeof(uint64_t),
			    vk::QueryResultFlagBits::e64 | vk::QueryResultFlagBits::eWithAvailability);
			uint32_t done = 0;
			for (; done < run; done++) {
				const auto* r = &m_results[static_cast<size_t>(done) * 4u];
				if (r[1] == 0 || r[3] == 0) {
					break;
				}
				Account(m_keys[first + done], m_ticks[first + done], r[0] & m_valid_mask,
				        r[2] & m_valid_mask);
			}
			if (done != 0) {
				m_device.resetQueryPool(m_pool, first * 2u, done * 2u);
				m_tail += done;
				m_stuck_since = {};
			}
			if (done == run) {
				continue;
			}
			// The oldest pair is not finished. Skipped if it stays so while later ones are done
			// (its command buffer was dropped before it reached the GPU).
			const auto* next = done + 1u < run ? &m_results[static_cast<size_t>(done + 1u) * 4u] : nullptr;
			if (next != nullptr && next[1] != 0 && next[3] != 0) {
				if (m_stuck_since == Clock::time_point {}) {
					m_stuck_since = now;
				} else if (now - m_stuck_since >= StuckAfter) {
					m_device.resetQueryPool(m_pool, (first + done) * 2u, 2u);
					m_tail++;
					m_skipped++;
					m_stuck_since = {};
					m_has_previous = false;
					continue;
				}
			}
			break;
		}
	}

	void Account(const Key& key, uint64_t tick, uint64_t begin, uint64_t end) {
		if (end >= begin) {
			auto& cost = m_costs[key];
			cost.ms += static_cast<double>(end - begin) * m_period_ms;
			cost.count++;
		}
		if (m_has_previous && begin >= m_previous_end) {
			const double gap = static_cast<double>(begin - m_previous_end) * m_period_ms;
			if (gap <= MaxGapMs) {
				// second = 0: between commands of one command buffer; 1: across a queue submit.
				const uint64_t across = tick != m_previous_tick ? 1u : 0u;
				auto&          cost   = m_costs[Key {GapKey, across, Kind::Draw}];
				cost.ms += gap;
				cost.count++;
			}
		}
		m_previous_end  = std::max(begin, end);
		m_previous_tick = tick;
		m_has_previous  = true;
	}

	void Report(Clock::time_point now, const CounterSnapshot& counters) {
		const double seconds = std::chrono::duration<double>(now - m_report_start).count();
		const double frames  = std::max<double>(1.0, static_cast<double>(m_frames));
		const auto   per_frame = [&](Counter counter) {
            return static_cast<double>(counters.Delta(m_report_counters, counter)) / frames;
		};
		const auto mb_per_s = [&](Counter counter) {
			return static_cast<double>(counters.Delta(m_report_counters, counter)) / 1048576.0 / seconds;
		};
		std::string out = fmt::format(
		    "[EMIRILEY] report at {:.0f} s: {:.1f} FPS, worst frame {:.0f} ms, {} hitches over {:.0f} "
		    "ms\n[EMIRILEY]   per frame: {:.0f} draws, {:.0f} dispatches, {:.1f} submits, CPU waited "
		    "on the GPU {:.1f} ms ({:.1f} waits), {:.1f} pipelines created\n[EMIRILEY]   transfers: "
		    "textures {:.1f} MB/s up, {:.1f} MB/s down; buffers {:.1f} MB/s up, {:.1f} MB/s down\n",
		    Seconds(now), static_cast<double>(m_frames) / seconds, m_worst_ms, m_hitches, HitchMs,
		    per_frame(Counter::Draws), per_frame(Counter::Dispatches), per_frame(Counter::QueueSubmits),
		    per_frame(Counter::GpuWaitNs) / 1e6, per_frame(Counter::GpuWaits),
		    per_frame(Counter::PipelinesCreated), mb_per_s(Counter::TextureUploadBytes),
		    mb_per_s(Counter::TextureDownloadBytes), mb_per_s(Counter::BufferUploadBytes),
		    mb_per_s(Counter::BufferDownloadBytes));
		if (m_pool != nullptr) {
			double total = 0.0;
			std::vector<std::pair<Key, Cost>> sorted(m_costs.begin(), m_costs.end());
			for (const auto& entry: sorted) {
				total += entry.second.ms;
			}
			std::ranges::sort(sorted, [](const auto& a, const auto& b) { return a.second.ms > b.second.ms; });
			out += fmt::format("[EMIRILEY]   GPU busy {:.1f} ms per frame; top costs (ms per frame, share, "
			                   "commands per frame):\n",
			                   total / frames);
			for (size_t i = 0; i < sorted.size() && i < TopShown; i++) {
				const auto& [key, cost] = sorted[i];
				std::string name;
				if (key.first == GapKey && key.second == 0 && key.kind == Kind::Draw) {
					name = "emulator work between commands in one submit (copies, uploads, barriers, state)";
				} else if (key.first == GapKey && key.second == 1 && key.kind == Kind::Draw) {
					name = "GPU gap across queue submits (idle until the next submit, its first commands)";
				} else if (key.kind == Kind::Dispatch) {
					name = fmt::format("dispatch cs={:016x}", key.first);
				} else {
					name = fmt::format("draw vs={:016x} ps={:016x}", key.first, key.second);
				}
				out += fmt::format("[EMIRILEY]     {:6.2f} ms {:5.1f}% {:7.1f}  {}\n", cost.ms / frames,
				                   total > 0.0 ? 100.0 * cost.ms / total : 0.0,
				                   static_cast<double>(cost.count) / frames, name);
			}
			if (m_dropped != 0 || m_skipped != 0) {
				out += fmt::format("[EMIRILEY]   timestamps dropped {} (ring full), skipped {}\n",
				                   m_dropped, m_skipped);
			}
		}
		if (!m_upload_reasons.empty()) {
			out += fmt::format("[EMIRILEY]   texture uploads by reason ({:.1f} MB/s re-uploads of images "
			                   "already sent this session, {:.1f} per frame):\n",
			                   static_cast<double>(m_reupload_bytes) / 1048576.0 / seconds,
			                   static_cast<double>(m_reuploads) / frames);
			for (const auto& [reason, uploads]: m_upload_reasons) {
				out += fmt::format("[EMIRILEY]     {:7.1f} MB/s {:6.1f}/frame  {}\n",
				                   static_cast<double>(uploads.bytes) / 1048576.0 / seconds,
				                   static_cast<double>(uploads.count) / frames, reason);
			}
			std::vector<std::pair<TextureKey, TextureUploads>> sorted(m_textures.begin(), m_textures.end());
			std::ranges::sort(sorted, [](const auto& a, const auto& b) { return a.second.bytes > b.second.bytes; });
			out += "[EMIRILEY]   textures sent most (MB/s, uploads in the period, address, size, format, why):\n";
			for (size_t i = 0; i < sorted.size() && i < 12; i++) {
				const auto& [key, uploads] = sorted[i];
				std::string changed;
				if (uploads.blocks_compared != 0) {
					changed = fmt::format(", changed {:.1f}% of its 64 KB blocks",
					                      100.0 * static_cast<double>(uploads.blocks_changed) /
					                          static_cast<double>(uploads.blocks_compared));
				}
				out += fmt::format(
				    "[EMIRILEY]     {:7.2f} MB/s {:5} x  {:#014x} {:7.1f} KB  {}x{} fmt {}  {}, CPU {:.2f} ms "
				    "each{}\n",
				    static_cast<double>(uploads.bytes) / 1048576.0 / seconds, uploads.count, key.address,
				    static_cast<double>(key.size) / 1024.0, uploads.width, uploads.height, uploads.format,
				    uploads.reason, uploads.cpu_ms / static_cast<double>(std::max<uint64_t>(1, uploads.count)),
				    changed);
			}
		}
		if (!m_waits_by_stack.empty()) {
			std::vector<std::pair<WaitStack, Cost>> sorted(m_waits_by_stack.begin(), m_waits_by_stack.end());
			std::ranges::sort(sorted, [](const auto& a, const auto& b) { return a.second.ms > b.second.ms; });
			out += "[EMIRILEY]   CPU waits on the GPU by call stack (ms per frame, waits per frame, "
			       "kyty_emulator.exe offsets):\n";
			for (size_t i = 0; i < sorted.size() && i < 8; i++) {
				const auto& [stack, cost] = sorted[i];
				std::string frames_text;
				for (const auto frame: stack.frames) {
					if (frame != 0) {
						frames_text += fmt::format(" {:#x}", frame);
					}
				}
				out += fmt::format("[EMIRILEY]     {:6.2f} ms {:5.1f} {}\n", cost.ms / frames,
				                   static_cast<double>(cost.count) / frames, frames_text);
			}
		}
		{
			std::string counts;
			for (size_t i = 0; i < static_cast<size_t>(Event::Count); i++) {
				const auto n = m_events[i].exchange(0, std::memory_order_relaxed);
				counts += fmt::format("{}{:.1f} {}", counts.empty() ? "" : ", ",
				                      static_cast<double>(n) / frames, EventName(static_cast<Event>(i)));
			}
			out += "[EMIRILEY]   per frame: " + counts + "\n";
			for (size_t i = 0; i < static_cast<size_t>(Event::Count); i++) {
				auto& stacks = m_event_stacks[i];
				if (stacks.empty()) {
					continue;
				}
				std::vector<std::pair<WaitStack, uint64_t>> sorted(stacks.begin(), stacks.end());
				std::ranges::sort(sorted, [](const auto& a, const auto& b) { return a.second > b.second; });
				out += fmt::format("[EMIRILEY]   {} by call stack (per frame, estimated from 1 in {}; "
				                   "kyty_emulator.exe offsets):\n",
				                   EventName(static_cast<Event>(i)), EventStackSample);
				for (size_t k = 0; k < sorted.size() && k < 6; k++) {
					std::string frames_text;
					for (const auto frame: sorted[k].first.frames) {
						if (frame != 0) {
							frames_text += fmt::format(" {:#x}", frame);
						}
					}
					out += fmt::format("[EMIRILEY]     {:6.1f} /f {}\n",
					                   static_cast<double>(sorted[k].second * EventStackSample) / frames,
					                   frames_text);
				}
				stacks.clear();
			}
		}
		if (m_evictions != 0) {
			out += fmt::format("[EMIRILEY]   texture evictions: {:.1f}/s ({:.1f} MB/s), of which GPU-written "
			                   "{:.1f}/s\n",
			                   static_cast<double>(m_evictions) / seconds,
			                   static_cast<double>(m_eviction_bytes) / 1048576.0 / seconds,
			                   static_cast<double>(m_gpu_evictions) / seconds);
		}
		for (const auto& [reason, wait]: m_waits) {
			out += fmt::format("[EMIRILEY]   pipeline waits ({}): {} draws, {:.0f} ms total, worst {:.0f} ms\n",
			                   reason, wait.count, wait.ms, wait.worst);
		}
		Log::WriteToSessionLog(out);
		Log::Flush();
		m_costs.clear();
		m_waits.clear();
		m_textures.clear();
		m_upload_reasons.clear();
		m_waits_by_stack.clear();
		m_reuploads      = 0;
		m_reupload_bytes = 0;
		m_evictions      = 0;
		m_eviction_bytes = 0;
		m_gpu_evictions  = 0;
		m_frames          = 0;
		m_hitches         = 0;
		m_worst_ms        = 0.0;
		m_dropped         = 0;
		m_skipped         = 0;
		m_report_start    = now;
		m_report_counters = counters;
	}

	std::mutex                               m_mutex;
	bool                                     m_tried = false;
	vk::Device                               m_device;
	vk::QueryPool                            m_pool = nullptr;
	uint64_t                                 m_valid_mask = ~uint64_t {0};
	double                                   m_period_ms  = 0.0;
	std::vector<Key>                         m_keys;
	std::vector<uint64_t>                    m_results;
	uint64_t                                 m_head = 0;
	uint64_t                                 m_tail = 0;
	uint64_t                                 m_dropped = 0;
	uint64_t                                 m_skipped = 0;
	Clock::time_point                        m_stuck_since {};
	bool                                     m_has_previous = false;
	uint64_t                                 m_previous_end = 0;
	uint64_t                                 m_previous_tick = 0;
	std::vector<uint64_t>                    m_ticks;
	std::unordered_map<Key, Cost, KeyHash>   m_costs;
	std::unordered_map<std::string, PipelineWait> m_waits;
	std::unordered_map<TextureKey, TextureUploads, TextureKeyHash> m_textures;
	std::unordered_map<TextureKey, char, TextureKeyHash>           m_textures_seen;
	std::unordered_map<TextureKey, uint64_t, TextureKeyHash>       m_session_uploads;
	std::unordered_map<TextureKey, Shadow, TextureKeyHash>         m_shadows;
	std::vector<uint8_t>                                           m_scratch;
	std::unordered_map<std::string, TextureUploads>                m_upload_reasons;
	std::unordered_map<WaitStack, Cost, WaitStackHash>             m_waits_by_stack;
	uint64_t                                                       m_reuploads      = 0;
	uint64_t                                                       m_reupload_bytes = 0;
	std::array<std::atomic<uint64_t>, static_cast<size_t>(Event::Count)> m_events {};
	std::array<std::unordered_map<WaitStack, uint64_t, WaitStackHash>, static_cast<size_t>(Event::Count)>
	    m_event_stacks;
	uint64_t                                                       m_evictions      = 0;
	uint64_t                                                       m_eviction_bytes = 0;
	uint64_t                                                       m_gpu_evictions  = 0;
	uint64_t                                                       m_gpu_evictions_logged = 0;
	const Clock::time_point                  m_start = Clock::now();
	Clock::time_point                        m_last_frame {};
	Clock::time_point                        m_report_start {};
	CounterSnapshot                          m_report_counters;
	CounterSnapshot                          m_frame_counters;
	uint64_t                                 m_frames   = 0;
	uint64_t                                 m_hitches  = 0;
	double                                   m_worst_ms = 0.0;
};

State& GetState() {
	static State state;
	return state;
}

} // namespace

bool Enabled() {
	return Config::EmirileyDiagnosticsEnabled();
}

uint32_t Begin(GraphicContext& graphics, const CommandRecorder& recorder, Kind kind, uint64_t first,
               uint64_t second, uint64_t submit_tick) {
	if (!Enabled()) {
		return NoStamp;
	}
	return GetState().Begin(graphics, recorder, kind, first, second, submit_tick);
}

void End(const CommandRecorder& recorder, uint32_t pair) {
	if (pair != NoStamp) {
		GetState().End(recorder, pair);
	}
}

void OnFrame() {
	if (Enabled()) {
		GetState().OnFrame();
	}
}

void NoteTextureUpload(uint64_t address, uint64_t guest_size, uint64_t bytes, uint32_t width,
                       uint32_t height, uint32_t format, const char* reason, double cpu_ms) {
	if (Enabled()) {
		GetState().NoteTextureUpload(address, guest_size, bytes, width, height, format, reason, cpu_ms);
	}
}

void NoteEvent(Event event) {
	if (Enabled()) {
		GetState().NoteEvent(event);
	}
}

void NoteGpuWait(double milliseconds) {
	if (Enabled()) {
		GetState().NoteGpuWait(milliseconds);
	}
}

void NoteTextureEviction(uint64_t address, uint64_t size, bool gpu_written, bool pressured) {
	if (Enabled()) {
		GetState().NoteTextureEviction(address, size, gpu_written, pressured);
	}
}

void NotePipelineWait(const char* reason, double milliseconds, uint64_t vs, uint64_t ps) {
	if (Enabled()) {
		GetState().NotePipelineWait(reason, milliseconds, vs, ps);
	}
}

} // namespace Libs::Graphics::EmirileyDiagnostics
