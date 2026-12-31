/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "MainlineAudio_Routing"

#include "routing/RoutingController.h"

#include <sstream>

#include <android-base/logging.h>

#include "alsa/AlsaMixer.h"

namespace aidl::android::hardware::audio::core::mainline::routing {

namespace {

void EnableUcmDevice(ucm::UcmManager* ucm, int card, const std::string& ucm_device,
                     const std::function<void(int card)>& listener) {
    if (const int err = ucm->EnableDevice(ucm_device); err < 0) {
        LOG(ERROR) << "Acquire: enabling UCM device \"" << ucm_device << "\" failed (" << err
                   << "), audio may be inaudible";
        return;
    }
    LOG(INFO) << "Acquire: enabled UCM device \"" << ucm_device << "\" on card " << card;
    // Only the HDA profile leaves its volumes for a desktop sound server;
    // other profiles (ASoC boards and phones) set amplifier gains on
    // purpose. Before the listener, which re-applies the user's mixer
    // values.
    if (const ucm::UcmDevice* device = ucm->FindDevice(ucm_device);
        device != nullptr && device->HasPlayback() && ucm->variables().count("HDA") > 0) {
        std::vector<std::string> elements;
        for (const std::string* e : {&device->playback_master_elem, &device->playback_mixer_elem}) {
            if (!e->empty()) elements.push_back(*e);
        }
        alsa::SetPlaybackLevelUnity(card, elements);
    }
    if (listener) listener(card);
}

}  // namespace

RoutingController::RoutingController(std::shared_ptr<DeviceInventory> inventory)
    : inventory_(std::move(inventory)) {}

void RoutingController::SetDeviceEnabledListener(std::function<void(int card)> listener) {
    std::lock_guard guard(lock_);
    device_enabled_listener_ = std::move(listener);
}

std::string RoutingController::Key(const Endpoint& endpoint) {
    return std::to_string(endpoint.card) + "/" + endpoint.ucm_device;
}

void RoutingController::Acquire(const Endpoint& endpoint) {
    if (endpoint.ucm_device.empty()) return;
    std::lock_guard guard(lock_);
    const int count = ++refcounts_[Key(endpoint)];
    LOG(DEBUG) << __func__ << ": \"" << endpoint.ucm_device << "\" on card " << endpoint.card
               << " refcount " << count;
    ucm::UcmManager* ucm = inventory_->UcmForCard(endpoint.card);
    if (ucm == nullptr) {
        if (count == 1) {
            LOG(WARNING) << __func__ << ": no UCM manager for card " << endpoint.card;
        }
        return;
    }
    // Re-enable even when count > 1 if a conflicting UCM device previously
    // switched this device off while another stream still held a reference.
    if (count != 1 && ucm->IsDeviceEnabled(endpoint.ucm_device)) return;
    EnableUcmDevice(ucm, endpoint.card, endpoint.ucm_device, device_enabled_listener_);
}

void RoutingController::Release(const Endpoint& endpoint) {
    if (endpoint.ucm_device.empty()) return;
    std::lock_guard guard(lock_);
    auto it = refcounts_.find(Key(endpoint));
    if (it == refcounts_.end() || it->second <= 0) {
        LOG(WARNING) << __func__ << ": \"" << endpoint.ucm_device << "\" was not acquired";
        return;
    }
    const int count = --it->second;
    LOG(DEBUG) << __func__ << ": \"" << endpoint.ucm_device << "\" on card " << endpoint.card
               << " refcount " << count;
    if (count != 0) return;
    refcounts_.erase(it);
    ucm::UcmManager* ucm = inventory_->UcmForCard(endpoint.card);
    if (ucm == nullptr) return;
    if (const int err = ucm->DisableDevice(endpoint.ucm_device); err < 0) {
        LOG(WARNING) << __func__ << ": disabling UCM device \"" << endpoint.ucm_device
                     << "\" failed (" << err << ")";
    } else {
        LOG(INFO) << __func__ << ": disabled UCM device \"" << endpoint.ucm_device << "\" on card "
                  << endpoint.card;
    }
    // Restore any still-acquired conflicting UCM device on the same card
    // that was switched off when this device was enabled.
    if (const ucm::UcmDevice* device = ucm->FindDevice(endpoint.ucm_device); device != nullptr) {
        const std::string card_prefix = std::to_string(endpoint.card) + "/";
        for (const std::string& conflict : device->conflicting_devices) {
            const auto cit = refcounts_.find(card_prefix + conflict);
            if (cit != refcounts_.end() && cit->second > 0 && !ucm->IsDeviceEnabled(conflict)) {
                LOG(INFO) << __func__ << ": restoring conflicting UCM device \"" << conflict
                          << "\" on card " << endpoint.card << " (refcount=" << cit->second << ")";
                EnableUcmDevice(ucm, endpoint.card, conflict, device_enabled_listener_);
                break;
            }
        }
    }
}

int RoutingController::UseCount(const Endpoint& endpoint) const {
    if (endpoint.ucm_device.empty()) return 0;
    std::lock_guard guard(lock_);
    const auto it = refcounts_.find(Key(endpoint));
    return it != refcounts_.end() ? it->second : 0;
}

std::string RoutingController::Dump() const {
    std::lock_guard guard(lock_);
    std::ostringstream os;
    os << "RoutingController: " << refcounts_.size() << " active UCM device(s)\n";
    for (const auto& [key, count] : refcounts_) {
        os << "  " << key << " refcount=" << count << "\n";
    }
    return os.str();
}

}  // namespace aidl::android::hardware::audio::core::mainline::routing
