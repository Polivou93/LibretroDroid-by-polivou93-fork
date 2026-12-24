#include "nds_netpacket_bridge.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cstring>
#include <mutex>
#include <string>

namespace vulkanst {
namespace nds_netpacket {

namespace {
    std::mutex g_mutex;
    RetroNetpacketCallback g_callbacks{};
    bool g_callbacksInstalled = false;

    std::atomic<int> g_udpSocket{-1};
    sockaddr_in g_peerAddr{};
    std::atomic<bool> g_hasPeer{false};
    std::atomic<uint16_t> g_localClientId{0};
    std::string g_username = "Jugador";

    void sendPacketCallback(int /*flags*/, const void* buf, size_t len, uint16_t /*client_id*/) {
        const int fd = g_udpSocket.load(std::memory_order_relaxed);
        if (fd < 0 || !g_hasPeer.load(std::memory_order_relaxed) || buf == nullptr || len == 0 || len > 4096) {
            return;
        }
        // Prefix 5-byte VulkanST tag "VKN1\x04" so packets match NdsLanManager framing.
        uint8_t packet[4101];
        packet[0] = 'V';
        packet[1] = 'K';
        packet[2] = 'N';
        packet[3] = '1';
        packet[4] = 0x04;
        std::memcpy(packet + 5, buf, len);
        (void)sendto(
            fd,
            packet,
            len + 5,
            MSG_DONTWAIT,
            reinterpret_cast<const sockaddr*>(&g_peerAddr),
            sizeof(g_peerAddr)
        );
    }

    void pollReceiveCallback() {
        const int fd = g_udpSocket.load(std::memory_order_relaxed);
        if (fd < 0) return;
        uint8_t rx[4101];
        sockaddr_in from{};
        socklen_t fromLen = sizeof(from);
        for (int i = 0; i < 16; ++i) {
            const ssize_t n = recvfrom(
                fd,
                rx,
                sizeof(rx),
                MSG_DONTWAIT,
                reinterpret_cast<sockaddr*>(&from),
                &fromLen
            );
            if (n < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                break;
            }
            if (n > 5 && rx[0] == 'V' && rx[1] == 'K' && rx[2] == 'N' && rx[3] == '1' && rx[4] == 0x04) {
                if (g_callbacksInstalled && g_callbacks.receive != nullptr) {
                    g_callbacks.receive(rx + 5, static_cast<size_t>(n - 5), 0);
                }
            }
        }
    }
} // namespace

bool handleEnvironmentSetNetpacketInterface(void* data) {
    if (data == nullptr) return false;
    std::lock_guard<std::mutex> lock(g_mutex);
    std::memcpy(&g_callbacks, data, sizeof(RetroNetpacketCallback));
    g_callbacksInstalled = (g_callbacks.start != nullptr && g_callbacks.receive != nullptr);
    return g_callbacksInstalled;
}

void setActiveUsername(const char* utf8Username) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (utf8Username != nullptr && utf8Username[0] != '\0') {
        g_username = utf8Username;
    }
}

const char* getActiveUsername() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_username.c_str();
}

bool startUdpBridge(uint16_t localClientId, const char* peerIp, uint16_t port) {
    stopUdpBridge();
    if (peerIp == nullptr || peerIp[0] == '\0') return false;

    const int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return false;

    const int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    sockaddr_in bindAddr{};
    bindAddr.sin_family = AF_INET;
    bindAddr.sin_addr.s_addr = INADDR_ANY;
    bindAddr.sin_port = htons(port);
    int reuse = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    if (bind(fd, reinterpret_cast<const sockaddr*>(&bindAddr), sizeof(bindAddr)) < 0) {
        close(fd);
        return false;
    }

    std::memset(&g_peerAddr, 0, sizeof(g_peerAddr));
    g_peerAddr.sin_family = AF_INET;
    g_peerAddr.sin_port = htons(port);
    if (inet_pton(AF_INET, peerIp, &g_peerAddr.sin_addr) != 1) {
        close(fd);
        return false;
    }

    g_localClientId.store(localClientId, std::memory_order_relaxed);
    g_udpSocket.store(fd, std::memory_order_relaxed);
    g_hasPeer.store(true, std::memory_order_relaxed);

    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_callbacksInstalled && g_callbacks.start != nullptr) {
        g_callbacks.start(
            localClientId,
            reinterpret_cast<void*>(&sendPacketCallback),
            reinterpret_cast<void*>(&pollReceiveCallback)
        );
    }
    return true;
}

void pollNetpacketInRetroRun() {
    pollReceiveCallback();
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_callbacksInstalled && g_callbacks.poll != nullptr) {
        g_callbacks.poll();
    }
}

void stopUdpBridge() {
    g_hasPeer.store(false, std::memory_order_relaxed);
    const int fd = g_udpSocket.exchange(-1, std::memory_order_relaxed);
    if (fd >= 0) close(fd);
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_callbacksInstalled && g_callbacks.stop != nullptr) {
        g_callbacks.stop();
    }
}

} // namespace nds_netpacket
} // namespace vulkanst

extern "C" JNIEXPORT void JNICALL
Java_com_swordfish_libretrodroid_LibretroDroid_nativeSetNdsUsername(
    JNIEnv* env, jclass /*clazz*/, jstring jName
) {
    if (jName == nullptr) return;
    const char* chars = env->GetStringUTFChars(jName, nullptr);
    if (chars != nullptr) {
        vulkanst::nds_netpacket::setActiveUsername(chars);
        env->ReleaseStringUTFChars(jName, chars);
    }
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_swordfish_libretrodroid_LibretroDroid_nativeStartNdsLanBridge(
    JNIEnv* env, jclass /*clazz*/, jint clientId, jstring jPeerIp, jint port
) {
    if (jPeerIp == nullptr) return JNI_FALSE;
    const char* ip = env->GetStringUTFChars(jPeerIp, nullptr);
    const bool ok = vulkanst::nds_netpacket::startUdpBridge(
        static_cast<uint16_t>(clientId), ip, static_cast<uint16_t>(port)
    );
    env->ReleaseStringUTFChars(jPeerIp, ip);
    return ok ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL
Java_com_swordfish_libretrodroid_LibretroDroid_nativeStopNdsLanBridge(
    JNIEnv* /*env*/, jclass /*clazz*/
) {
    vulkanst::nds_netpacket::stopUdpBridge();
}
