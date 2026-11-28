#ifndef LAUNCHER_INCLUDE_GAMEPROFILES_H_
#define LAUNCHER_INCLUDE_GAMEPROFILES_H_

#include "configuration.h"

#include <QObject>
#include <QString>
#include <QStringList>

#include <array>

// Emiriley: settings tuned for one game, applied over its configuration when "Game profiles" is on
// in the main window.
namespace GameProfiles {

struct Profile {
	const char* name;
	// Title IDs of every region of the game.
	std::array<const char*, 4> title_ids;
	// What the profile changes, for the session log and the tooltip.
	const char* summary;
	void (*apply)(Configuration* info);
};

// SILENT HILL: The Short Message. Reading every small tiled and storage image back from the GPU
// at each submit costs little indoors, but facing the outdoor area (fog, lights) it moved ~250 MB/s
// back from the GPU and ~430 MB/s back to it: 13-19 FPS with frames up to 550 ms on an RTX 3090,
// against 40+ FPS with both off. The game needs neither (no visual difference was seen).
inline void ApplySilentHillShortMessage(Configuration* info) {
	info->readback_tiled_images   = false;
	info->readback_storage_images = false;
	// With "Emiriley diagnostics" on, adds the shaders and pipelines each session creates to the
	// game's pipeline catalog in _PipelineCache (hashes and state only), which Emiriley can ship so
	// that the game compiles them at startup. Recording turns the shader cache off, so not for
	// normal play.
	if (info->emiriley_diagnostics) {
		info->pipeline_catalog_record = true;
	}
}

inline constexpr std::array<Profile, 1> PROFILES {{
    {"SILENT HILL: The Short Message",
     {"PPSA10112", nullptr, nullptr, nullptr},
     "tiled and storage image readback off",
     &ApplySilentHillShortMessage},
}};

[[nodiscard]] inline const Profile* Find(const QString& title_id) {
	for (const auto& profile: PROFILES) {
		for (const char* id: profile.title_ids) {
			if (id != nullptr && title_id.compare(QLatin1String(id), Qt::CaseInsensitive) == 0) {
				return &profile;
			}
		}
	}
	return nullptr;
}

// Applies the profile of the game, if there is one. Returns it.
inline const Profile* Apply(Configuration* info) {
	const auto* profile = Find(info->title_id);
	if (profile != nullptr) {
		profile->apply(info);
	}
	return profile;
}

[[nodiscard]] inline QString Tooltip() {
	QStringList lines;
	for (const auto& profile: PROFILES) {
		lines << QStringLiteral("%1: %2").arg(QLatin1String(profile.name),
		                                      QLatin1String(profile.summary));
	}
	return QObject::tr("Applies settings tuned for these games over their configuration:\n%1")
	    .arg(lines.join(QLatin1Char('\n')));
}

} // namespace GameProfiles

#endif /* LAUNCHER_INCLUDE_GAMEPROFILES_H_ */
