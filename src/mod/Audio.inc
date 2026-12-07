#include "mod/ModCore.h"
#include "mod/RenderSupport.h"

namespace ysm {

void Mod::recordAudio(IClientInstance& client, SoundCue const& cue, std::string const& result) {
    if (!debugOverlay || audio.audioHistory.size() >= 64) return;
    auto engine = client.getSoundEngine();
    Json active = Json::array();
    for (auto const& voice : audio.voices) {
        Json report{{"handle", voice.handle}, {"owner", voice.owner},
        {"id", voice.id ? Json(*voice.id) : Json()}, {"first_person", voice.firstPerson},
        {"looping", voice.looping}, {"playing", voice.handle != UINT64_MAX && engine->isPlayingSound(voice.handle)},
        {"observed_playing", voice.observedPlaying}, {"event", voice.event},
        {"origin", voice.playback.position}, {"authored_volume", voice.playback.authoredVolume},
        {"volume", voice.playback.volume}};
        if (voice.lastUpdate.position) report["last_sampled_channel_position"] = *voice.lastUpdate.position;
        if (voice.lastUpdate.volume) report["last_sampled_channel_volume"] = *voice.lastUpdate.volume;
        if (voice.handle != UINT64_MAX) {
            if (auto attributes = engine->tryGetPlayingSoundAttributes(voice.handle))
                report["engine"] = {{"spatial", static_cast<bool>(attributes->mIs3D)},
                    {"pitch", static_cast<float>(attributes->mPitch)}, {"volume", static_cast<float>(attributes->mVolume)},
                    {"min_distance", static_cast<float>(attributes->mMinDistance)},
                    {"max_distance", static_cast<float>(attributes->mMaxDistance)}};
        }
        active.push_back(std::move(report));
    }
    audio.audioHistory.push_back({{"sound", cue.name}, {"owner", cue.owner}, {"id", cue.id ? Json(*cue.id) : Json()},
        {"stop_id", cue.stopId}, {"force", cue.force}, {"result", result}, {"audio.voices", std::move(active)}});
    reports.write("sound-status.json", audio.audioHistory);
}

void Mod::stopModelAudio(IClientInstance& client, bool all) {
    if (!audio.voices.empty()) {
        auto engine = client.getSoundEngine();
        auto stopped = std::erase_if(audio.voices, [&](auto const& voice) {
            if (!all && voice.source) return false;
            if (voice.handle != UINT64_MAX) engine->stop(voice.handle);
            return true;
        });
        if (stopped) {
            self->getLogger().info("Stopped {} model sound handles", stopped);
            recordAudio(client, {"*", {}}, "model_stopped");
        }
    }
    audio.missingSounds.clear();
    audio.reportedSounds.clear();
}

uint64 Mod::playRawSound(SoundSystemBase& system, std::string const& name, std::vector<unsigned char> const& bytes,
    Vec3 const& origin, float volume, float pitch, bool looping) {
    Core::Path path(name);
    if (!system.loadFromMemory(path, reinterpret_cast<char const*>(bytes.data()), bytes.size())) return UINT64_MAX;
    return system.playAt(path, nullptr, "", system.getNewSoundHandle(), origin.x, origin.y, origin.z,
        volume, pitch, true, 1.f, 16.f, false, false, std::nullopt, looping ? -1 : 0, 1.f);
}

void Mod::updateModelAudio(IClientInstance& client) {
    if (audio.voices.empty()) return;
    auto engine = client.getSoundEngine();
    std::vector<std::pair<SoundCue, char const*>> reports;
    int percent = uiSettings.value("sound_volume", 100);
    bool startedDecode = false;
    std::erase_if(audio.voices, [&](AudioHost::Voice& voice) {
        auto context = voice.entity.lock();
        auto actor = context.tryUnwrap<Actor>();
        if (!actor || (voice.source && voice.source->expired())) {
            if (voice.handle != UINT64_MAX) engine->stop(voice.handle);
            return true;
        }
        auto report = [&](char const* result) {
            SoundCue cue{voice.owner, voice.event, voice.firstPerson};
            cue.id = voice.id;
            reports.emplace_back(std::move(cue), result);
        };
        auto feet = actor->getFeetPos();
        if (voice.handle == UINT64_MAX && voice.decode) {
            auto status = voice.decode->status.load();
            if (status == AudioTicket::Failed) { report("decode_failed"); return true; }
            if (status == AudioTicket::Waiting || startedDecode) return false;
            startedDecode = true;
            auto gain = PlayingSoundState::scaledVolume(voice.playback.authoredVolume, percent);
            voice.handle = playRawSound(**engine->mSoundSystem, voice.soundPath, voice.decode->bytes,
                feet, gain, voice.pitch, voice.looping);
            if (voice.handle == UINT64_MAX) { report("rejected"); return true; }
            voice.startDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            voice.playback.position = {feet.x, feet.y, feet.z};
            voice.playback.volume = gain;
        }
        if (!engine->isPlayingSound(voice.handle)) {
            if (voice.observedPlaying) return true;
            if (std::chrono::steady_clock::now() < voice.startDeadline) return false;
            engine->stop(voice.handle);
            report("start_timeout");
            return true;
        }
        if (!voice.observedPlaying) { voice.observedPlaying = true; report("started"); }
        voice.playback.follow({feet.x, feet.y, feet.z}, percent, [&](auto* pos, float const* gain) {
            bool sample = audio.audioHistory.size() < 64 && (gain || !voice.reportedMove);
            if (!updatePlayingSound(**engine->mSoundSystem, voice.handle, pos, gain, sample ? &voice.lastUpdate : nullptr)) return false;
            if (sample) report("updated");
            if (pos) voice.reportedMove = true;
            return true;
        });
        return false;
    });

    for (auto const& [cue, result] : reports) recordAudio(client, cue, result);
}

bool Mod::matchesAudioOwner(AudioHost::Voice const& voice, SoundCue const& cue, std::shared_ptr<void const> const& source) const {
    if (voice.owner != cue.owner || voice.firstPerson != cue.firstPerson) return false;
    return source ? (voice.source && voice.source->lock() == source) : !voice.source;
}

void Mod::stopModelCue(IClientInstance& client, SoundCue const& cue, std::shared_ptr<void const> const& source) {
    auto engine = client.getSoundEngine();
    auto previousCount = audio.voices.size();
    std::erase_if(audio.voices, [&](AudioHost::Voice const& voice) {
        if (!matchesAudioOwner(voice, cue, source)) return false;
        if (cue.stopId && (!cue.id || voice.id != cue.id)) return false;
        if (voice.handle != UINT64_MAX) engine->stop(voice.handle);
        if (audio.reportedSounds.size() < 16 && audio.reportedSounds.insert("stop:" + voice.owner).second)
            self->getLogger().info("Stopped animation sound handle={}", voice.handle);
        return true;
    });
    if (audio.voices.size() != previousCount || cue.stopId) recordAudio(client, cue, "stopped");
}

void Mod::playModelCue(IClientInstance& client, ModelPack const& model, Vec3 const& origin, WeakEntityRef const& entity,
    SoundCue const& cue, std::shared_ptr<void const> const& source) {
    auto engine = client.getSoundEngine();
    auto gameSound = resolveGameSound(cue.name);
    auto found = model.sounds.find(cue.name);
    if (!gameSound && (cue.name.find(':') != std::string::npos || found == model.sounds.end())) {
        if (audio.missingSounds.size() < 64 && audio.missingSounds.insert(cue.name).second)
            self->getLogger().warn("Unresolved animation sound: {}", cue.name);
        recordAudio(client, cue, "missing");
        return;
    }
    if (cue.id) {
        auto old = std::find_if(audio.voices.begin(), audio.voices.end(), [&](AudioHost::Voice const& voice) {
            return matchesAudioOwner(voice, cue, source) && voice.id == cue.id;
        });
        if (old != audio.voices.end()) {
            if (!cue.force && (!old->observedPlaying || engine->isPlayingSound(old->handle))) {
                recordAudio(client, cue, "duplicate"); return;
            }
            if (old->handle != UINT64_MAX) engine->stop(old->handle);
            audio.voices.erase(old);
        }
    }
    if (audio.voices.size() >= 256) { recordAudio(client, cue, "voice_limit"); return; }
    auto localVolume = PlayingSoundState::scaledVolume(cue.volume, uiSettings.value("sound_volume", 100));
    uint64 handle = UINT64_MAX;
    std::shared_ptr<AudioTicket> decode;
    std::string soundPath;
    if (gameSound) {
        handle = engine->play(PlaySoundOptions{gameSound->name, origin, localVolume,
            cue.pitch * gameSound->pitchMultiplier, cue.looping ? -1 : 0, std::nullopt,
            false, std::nullopt, SoundPriority::Default});
    } else {
        auto const& clip = *found->second;
        soundPath = "sounds/ysm_bedrock/" + model.localContentKey + "/" + cue.name + (clip.info.opus ? ".wav" : ".ogg");
        if (clip.readEncoded) {
            decode = audio.deferredAudio.request(found->second);
            if (!decode) { recordAudio(client, cue, "decode_limit"); return; }
        } else {
            handle = playRawSound(**engine->mSoundSystem, soundPath, clip.info.opus ? clip.wave : clip.encoded,
                origin, localVolume, cue.pitch, cue.looping);
        }
    }
    bool playing = handle != UINT64_MAX && engine->isPlayingSound(handle);
    bool pending = decode || (handle != UINT64_MAX && !playing);
    if (playing || pending) audio.voices.push_back({handle, cue.owner, cue.firstPerson,
        gameSound ? nullptr : found->second, cue.id, cue.looping, playing, entity,
        {cue.volume, {origin.x, origin.y, origin.z}, localVolume}, false,
        gameSound ? gameSound->name : cue.name,
        source ? std::optional(std::weak_ptr(source)) : std::nullopt, {}, decode, std::move(soundPath), cue.pitch});
    recordAudio(client, cue, playing ? "playing" : pending ? "pending" : "rejected");
    if (audio.reportedSounds.size() < 16 && audio.reportedSounds.insert(cue.name).second)
        self->getLogger().info("Animation sound {} source={} handle={} playing={}", cue.name,
            gameSound ? gameSound->name : found->second->info.opus ? "Opus" : "Vorbis", handle, playing);
}

void Mod::playModelAudio(IClientInstance& client, ModelPack const& model, WeakEntityRef const& entity, std::span<SoundCue const> cues,
    std::shared_ptr<void const> const& source) {
    if (cues.empty()) return;
    auto context = entity.lock();
    auto actor = context.tryUnwrap<Actor>();
    if (!actor) return;
    auto origin = actor->getFeetPos();
    for (auto const& cue : cues) {
        if (cue.name.empty()) stopModelCue(client, cue, source);
        else playModelCue(client, model, origin, entity, cue, source);
    }
}

}
