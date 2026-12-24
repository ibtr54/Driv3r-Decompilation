// The cars' sounds: see carsound.h (BOOT_TO_MENU.md section 115).
#include "carsound.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

bool CarSounds::Load(const std::string& vsb)
{
    Clear();
    FILE* f = fopen(vsb.c_str(), "rb");
    if (!f) return false;
    std::vector<uint8_t> d;
    uint8_t buf[4096];
    for (size_t n; (n = fread(buf, 1, sizeof(buf), f)) > 0;) d.insert(d.end(), buf, buf + n);
    fclose(f);
    auto u32 = [&d](size_t at) { uint32_t v = 0; if (at + 4 <= d.size()) memcpy(&v, &d[at], 4); return v; };
    if (d.size() < 16 || u32(0) != 0x56533138) {  // "81SV"
        if (log) log("Car sounds: %s is no VSB file", vsb.c_str());
        return false;
    }
    const uint32_t first = u32(4), count = u32(8);
    for (uint32_t i = 0; i < count && first + (i + 1) * 0x120 <= d.size(); ++i) {
        Record r;
        memcpy(r.bytes, &d[first + i * 0x120], 0x120);
        memcpy(&r.id, r.bytes, 4);
        records_.push_back(r);
    }
    if (log) log("Car sounds: %s, %zu vehicle records", vsb.c_str(), records_.size());
    return true;
}

bool CarSounds::LoadGameData(const std::string& dat)
{
    gun_.voice.Stop();
    health_.voice.Stop();
    gun_ = Flat(), health_ = Flat();
    FILE* f = fopen(dat.c_str(), "rb");
    if (!f) return false;
    std::vector<uint8_t> d(65536);
    d.resize(fread(d.data(), 1, d.size(), f));
    fclose(f);
    auto u32 = [&d](size_t at) { uint32_t v = 0; if (at + 4 <= d.size()) memcpy(&v, &d[at], 4); return v; };
    if (u32(0) != 0x47533233) {  // "32SG"
        if (log) log("Pickup sounds: %s is no GAMEDATA file", dat.c_str());
        return false;
    }
    auto read = [&d](size_t at, Flat& s) {
        if (at + 3 <= d.size()) s.bank = int8_t(d[at]), s.index = int8_t(d[at + 1]), s.percent = int8_t(d[at + 2]);
    };
    if (u32(0x28)) read(u32(0x28), gun_);
    if (const uint32_t block = u32(0x4c)) read(size_t(block) + u32(size_t(block) + 4), health_);
    if (log)
        log("Pickup sounds: gun bank %d sample %d at %d%%, health bank %d sample %d at %d%%", gun_.bank, gun_.index,
            gun_.percent, health_.bank, health_.index, health_.percent);
    return true;
}

void CarSounds::PickupGun()
{
    if (!gun_.voice.buffer) StartFlat(gun_, "gun");
}

void CarSounds::PickupHealth()
{
    health_.voice.Stop();
    StartFlat(health_, "health");
}

void CarSounds::StartFlat(Flat& f, const char* what)
{
    if (f.bank < 0 || f.index < 0 || f.index > 0x1f || !ds_) return;  // 0x596f80
    const float v = std::min(1.0f, std::max(0.0f, overall_ * effects_ * float(f.percent) * 0.01f));
    if (v < 1e-4f) return;  // 0x594da0
    uint32_t rate = 0;
    IDirectSoundBuffer* master = MasterOf(f.bank, f.index, true, rate);
    if (!master || FAILED(ds_->DuplicateSoundBuffer(master, &f.voice.buffer))) {
        f.voice.buffer = nullptr;
        return;
    }
    f.voice.buffer->SetVolume(LONG(std::lround(0.30103 * std::log2(double(v)) * 2000.0)));
    f.voice.rate = rate;
    f.voice.buffer->SetFrequency(DWORD(float(rate) * pace_));
    f.voice.buffer->Play(0, 0, 0);
    ++started;
    if (log && started <= 60) log("Pickup sounds: %s, bank %d sample %d at %d%%", what, f.bank, f.index, f.percent);
}

void CarSounds::Voice::Stop()
{
    if (spatial) spatial->Release();
    if (buffer) {
        buffer->Stop();
        buffer->Release();
    }
    spatial = nullptr;
    buffer = nullptr;
    held = 0;
}

void CarSounds::Hold(bool on)
{
    auto one = [on](Voice& v) {
        DWORD status = 0;
        if (!v.buffer) return;
        if (on && !v.held && SUCCEEDED(v.buffer->GetStatus(&status)) && (status & DSBSTATUS_PLAYING)) {
            v.held = 1 + (status & DSBSTATUS_LOOPING ? DSBPLAY_LOOPING : 0);
            v.buffer->Stop();  // keeps its place
        } else if (!on && v.held) {
            v.buffer->Play(0, 0, v.held - 1);
            v.held = 0;
        }
    };
    for (Slot& s : slots_) one(s.door), one(s.siren);
    one(gun_.voice), one(health_.voice);
}

void CarSounds::SetPace(float pace)
{
    if (pace == pace_) return;
    pace_ = pace;
    auto one = [pace](Voice& v) {
        if (v.buffer) v.buffer->SetFrequency(DWORD(float(v.rate) * pace));
    };
    for (Slot& s : slots_) one(s.door), one(s.siren);
    one(gun_.voice), one(health_.voice);
}

void CarSounds::Clear()
{
    for (Slot& s : slots_) {
        s.door.Stop();
        s.siren.Stop();
        s = Slot();
    }
    gun_.voice.Stop();
    health_.voice.Stop();
    records_.clear();
    refresh_ = 1;
    phase_ = 0;
    haveCamera_ = false;
}

void CarSounds::ReleaseSamples()
{
    for (Sample& s : samples_)
        if (s.master) s.master->Release();
    samples_.clear();
}

void CarSounds::SetDevice(IDirectSound8* ds)
{
    if (ds == ds_) return;
    for (Slot& s : slots_) s.door.Stop(), s.siren.Stop();
    gun_.voice.Stop(), health_.voice.Stop();
    ReleaseSamples();
    if (listener_) listener_->Release();
    if (primary_) primary_->Release();
    if (ds_) ds_->Release();
    listener_ = nullptr;
    primary_ = nullptr;
    ds_ = ds;
    if (!ds_) return;
    ds_->AddRef();
    // the listener belongs to a primary buffer made with 3D control
    DSBUFFERDESC desc = {};
    desc.dwSize = sizeof(desc);
    desc.dwFlags = DSBCAPS_PRIMARYBUFFER | DSBCAPS_CTRL3D;
    if (SUCCEEDED(ds_->CreateSoundBuffer(&desc, &primary_, nullptr)))
        primary_->QueryInterface(IID_IDirectSound3DListener, reinterpret_cast<void**>(&listener_));
    if (!listener_ && log) log("Car sounds: no 3D listener");
}

// The sample's buffer, made once; every sound is a duplicate of it (0x5959f0).
IDirectSoundBuffer* CarSounds::MasterOf(int bank, int index, bool flat, uint32_t& rate)
{
    for (Sample& s : samples_)
        if (s.bank == bank && s.index == index && s.flat == flat) {
            rate = s.rate;
            return s.master;
        }
    Sample s;
    s.bank = bank, s.index = index, s.flat = flat, s.rate = 0;
    if (sample && ds_ && sample(bank, index, s.pcm, s.rate) && !s.pcm.empty() && s.rate) {
        WAVEFORMATEX wf = {};
        wf.wFormatTag = WAVE_FORMAT_PCM;
        wf.nChannels = 1;
        wf.nSamplesPerSec = s.rate;
        wf.wBitsPerSample = 16;
        wf.nBlockAlign = 2;
        wf.nAvgBytesPerSec = s.rate * 2;
        DSBUFFERDESC desc = {};
        desc.dwSize = sizeof(desc);
        desc.dwFlags = DSBCAPS_CTRL3D | DSBCAPS_CTRLVOLUME | DSBCAPS_CTRLFREQUENCY | DSBCAPS_STATIC | DSBCAPS_GETCURRENTPOSITION2;
        desc.dwBufferBytes = DWORD(s.pcm.size() & ~size_t(1));
        desc.lpwfxFormat = &wf;
        desc.guid3DAlgorithm = DS3DALG_DEFAULT;
        if (flat) desc.dwFlags &= ~DWORD(DSBCAPS_CTRL3D);
        if (SUCCEEDED(ds_->CreateSoundBuffer(&desc, &s.master, nullptr))) {
            void* p = nullptr;
            DWORD n = 0;
            if (SUCCEEDED(s.master->Lock(0, desc.dwBufferBytes, &p, &n, nullptr, nullptr, 0))) {
                memcpy(p, s.pcm.data(), n);
                s.master->Unlock(p, n, nullptr, 0);
            }
        } else {
            s.master = nullptr;
        }
    }
    if (!s.master && log) log("Car sounds: bank %d sample %d cannot be played", bank, index);
    rate = s.rate;
    samples_.push_back(std::move(s));
    return samples_.back().master;
}

void CarSounds::Door(const void* key, int at, const char* what)
{
    Slot* slot = nullptr;
    for (Slot& s : slots_)
        if (s.key && s.key == key) slot = &s;
    if (!slot || !slot->record) {
        ++dropped;
        if (log && dropped <= 20) log("Car sounds: door %s of a car without a sound slot", what);
        return;
    }
    if (slot->door.buffer) {  // 0x4ac2f0: the handle is busy
        ++dropped;
        if (log && dropped <= 20) log("Car sounds: door %s not started, the slot's sound still plays", what);
        return;
    }
    Start(*slot, slot->door, at, what);
}

bool CarSounds::Start(Slot& slot, Voice& voice, int at, const char* what)
{
    const int8_t bank = int8_t(slot.record->bytes[at]), index = int8_t(slot.record->bytes[at + 1]);
    const int percent = int8_t(slot.record->bytes[at + 2]);
    const bool loop = slot.record->bytes[at + 3] == 1;  // the 4th byte (0x4adae0 reads +3)
    // 0x5971a0: bank 0..0x7f, sample 0..0x1f, else nothing
    if (bank < 0 || index < 0 || index > 0x1f || !ds_) return false;
    const float dx = slot.pos[0] - listen_[12], dy = slot.pos[1] - listen_[13], dz = slot.pos[2] - listen_[14];
    const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (distance > 100.0f) {  // 0x594da0: out of hearing, stopped at once
        if (log && !loop && started + dropped < 200) log("Car sounds: %s %.1f m away, not heard", what, distance);
        return false;
    }
    // 0x595110 / 0x595150: overall x effects x the record's share, in
    // millibels: 2000 log10, -10000 below 1e-5
    float v = std::min(1.0f, std::max(0.0f, overall_ * effects_ * float(percent) * 0.01f));
    if (v < 1e-4f) return false;  // 0x594da0: [0x78e914]
    uint32_t rate = 0;
    IDirectSoundBuffer* master = MasterOf(bank, index, false, rate);
    if (!master) return false;
    IDirectSoundBuffer* b = nullptr;
    if (FAILED(ds_->DuplicateSoundBuffer(master, &b))) return false;
    voice.buffer = b;
    if (SUCCEEDED(b->QueryInterface(IID_IDirectSound3DBuffer, reinterpret_cast<void**>(&voice.spatial)))) {
        IDirectSound3DBuffer* s = voice.spatial;
        s->SetMode(DS3DMODE_NORMAL, DS3D_DEFERRED);
        s->SetMinDistance(5.0f, DS3D_DEFERRED);
        s->SetMaxDistance(100.0f, DS3D_DEFERRED);
        s->SetPosition(slot.pos[0], slot.pos[1], slot.pos[2], DS3D_DEFERRED);
        s->SetVelocity(slot.vel[0], slot.vel[1], slot.vel[2], DS3D_DEFERRED);
    }
    b->SetVolume(v < 1e-5f ? -10000 : LONG(std::lround(0.30103 * std::log2(double(v)) * 2000.0)));
    voice.rate = rate;
    b->SetFrequency(DWORD(float(rate) * pace_));  // pitch 1
    if (listener_) listener_->CommitDeferredSettings();
    b->Play(0, 0, loop ? DSBPLAY_LOOPING : 0);
    ++started;
    if (log && started <= 60)
        log("Car sounds: %s, bank %d sample %d at %d%%%s, %.1f m from the listener", what, bank, index, percent,
            loop ? " looping" : "", distance);
    return true;
}

// 0x4ae890 every 20 ticks: the 8 nearest cars within 150 m (0x50e470).
void CarSounds::Refresh(const std::vector<CarSoundCar>& cars)
{
    std::vector<std::pair<float, const CarSoundCar*>> nearest;
    for (const CarSoundCar& c : cars) {
        const float dx = c.pos[0] - listen_[12], dz = c.pos[2] - listen_[14];
        const float d2 = dx * dx + dz * dz;
        if (d2 < 150.0f * 150.0f) nearest.push_back({ d2, &c });
    }
    std::stable_sort(nearest.begin(), nearest.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    if (nearest.size() > 8) nearest.resize(8);
    for (Slot& s : slots_) {
        if (!s.key) continue;
        bool kept = false;
        for (auto& n : nearest)
            if (n.second && n.second->key == s.key) {
                s.keep = 20;
                n.second = nullptr;
                kept = true;
                break;
            }
        if (!kept && --s.keep < 1) {  // 0x4ad4e0
            s.door.Stop();
            s.siren.Stop();
            s = Slot();
        }
    }
    for (Slot& s : slots_) {
        if (s.key) continue;
        for (auto& n : nearest) {
            if (!n.second) continue;
            const Record* r = nullptr;  // 0x4aef80; 0x4acea0 fails without one
            for (const Record& x : records_)
                if (x.id == n.second->id) {
                    r = &x;
                    break;
                }
            if (!r) continue;
            s.key = n.second->key;
            s.record = r;
            s.keep = 20;
            memcpy(s.pos, n.second->pos, sizeof(s.pos));
            memcpy(s.vel, n.second->vel, sizeof(s.vel));
            n.second = nullptr;
            break;
        }
    }
}

void CarSounds::Listener()
{
    if (!listener_) return;
    const float* m = listen_;
    listener_->SetPosition(m[12], m[13], m[14], DS3D_DEFERRED);
    listener_->SetOrientation(-m[8], -m[9], -m[10], -m[4], -m[5], -m[6], DS3D_DEFERRED);
    listener_->SetVelocity(listenVel_[0], listenVel_[1], listenVel_[2], DS3D_DEFERRED);
}

void CarSounds::Tick(const float camera[16], const std::vector<CarSoundCar>& cars)
{
    // 0x539fc0: the camera and its motion per tick x 120
    for (int k = 0; k < 3; ++k) camVel_[k] = haveCamera_ ? (camera[12 + k] - camPrev_[k]) * 120.0f : 0.0f;
    memcpy(camPrev_, camera + 12, sizeof(camPrev_));
    memcpy(camera_, camera, sizeof(camera_));
    if (!haveCamera_) memcpy(listen_, camera, sizeof(listen_));
    haveCamera_ = true;
    // 0x4aabd0: the listener every 5 ticks
    if (++phase_ > 4) phase_ = 0;
    if (phase_ == 0) {
        memcpy(listen_, camera_, sizeof(listen_));
        memcpy(listenVel_, camVel_, sizeof(listenVel_));
        Listener();
    }
    // a car that is gone loses its slot (the game's slots are emptied when a
    // vehicle is deleted)
    for (Slot& s : slots_) {
        if (!s.key) continue;
        const CarSoundCar* c = nullptr;
        for (const CarSoundCar& x : cars)
            if (x.key == s.key) c = &x;
        if (!c) {
            s.door.Stop();
            s.siren.Stop();
            s = Slot();
            continue;
        }
        memcpy(s.pos, c->pos, sizeof(s.pos));
        memcpy(s.vel, c->vel, sizeof(s.vel));
        // 0x4adae0: the siren while the flag is on, started when the
        // handle is empty; stopped when it goes off
        if (c->siren && !s.siren.buffer && s.record) {
            Start(s, s.siren, 0xb4, "siren");
        } else if (!c->siren && s.siren.buffer) {
            s.siren.Stop();
            if (log && started <= 60) log("Car sounds: siren stopped");
        }
    }
    if (--refresh_ == 0) {
        Refresh(cars);
        refresh_ = 20;
    }
    // the pickups' sounds: the handle is emptied at the end (0x4a9a40)
    for (Flat* f : { &gun_, &health_ }) {
        DWORD status = 0;
        if (f->voice.buffer && (FAILED(f->voice.buffer->GetStatus(&status)) || !(status & DSBSTATUS_PLAYING))) f->voice.Stop();
    }
    // 0x594da0 per sound: follow the car, stop beyond 100 m or at the end
    for (Slot& s : slots_)
        for (Voice* pv : { &s.door, &s.siren }) {
        Voice& v = *pv;
        if (!v.buffer) continue;
        const float dx = s.pos[0] - listen_[12], dy = s.pos[1] - listen_[13], dz = s.pos[2] - listen_[14];
        DWORD status = 0;
        if (dx * dx + dy * dy + dz * dz > 100.0f * 100.0f || FAILED(v.buffer->GetStatus(&status)) ||
            !(status & DSBSTATUS_PLAYING)) {
            v.Stop();
            continue;
        }
        if (v.spatial) {
            v.spatial->SetPosition(s.pos[0], s.pos[1], s.pos[2], DS3D_DEFERRED);
            v.spatial->SetVelocity(s.vel[0], s.vel[1], s.vel[2], DS3D_DEFERRED);
        }
        }
    if (listener_) listener_->CommitDeferredSettings();
}
