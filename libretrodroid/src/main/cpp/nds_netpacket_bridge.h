#pragma once

#include <jni.h>
#include <cstddef>
#include <cstdint>

namespace vulkanst {
namespace nds_netpacket {

/**
 * Intercepts `RETRO_ENVIRONMENT_SET_NETPACKET_INTERFACE` (ID 78) inside LibretroDroid's
 * environment callback and bridges `send_fn` / `poll_fn` to VulkanST's non-blocking
 * UDP socket manager (`NdsLanManager`) via POSIX `O_NONBLOCK` UDP or JNI.
 */
constexpr unsigned RETRO_ENV_SET_NETPACKET_INTERFACE = 78;

struct RetroNetpacketCallback {
    void (*start)(uint16_t client_id, void* send_fn, void* poll_receive_fn);
    void (*receive)(const void* buf, size_t len, uint16_t client_id);
    void (*stop)(void);
    void (*poll)(void);
    void (*connected)(uint16_t client_id);
    void (*disconnected)(uint16_t client_id);
    const char* protocol_version;
};

bool handleEnvironmentSetNetpacketInterface(void* data);
void setActiveUsername(const char* utf8Username);
const char* getActiveUsername();

bool startUdpBridge(uint16_t localClientId, const char* peerIp, uint16_t port);
void pollNetpacketInRetroRun();
void stopUdpBridge();

} // namespace nds_netpacket
} // namespace vulkanst
