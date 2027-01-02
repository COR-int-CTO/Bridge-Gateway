#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <chrono>

namespace chzdr
{
enum class EventType : std::uint8_t
{
    Boot=1, WdtReboot=2, Panic=3, Brownout=4, FactoryReset=5, SwReset=6,
    WsConnected=10, WsDisconnected=11, WsError=12, WsSoftRestart=13,
    WsStuck=14, WsAuthOk=15, WsAuthFail=16,
    BackendSilent=20, HeartbeatLost=21,
    EthUp=30, EthDown=31, WifiUp=32, WifiDown=33, NetReady=34,
    NetLost=35, DefaultNetifLost=36, FailoverSwitch=37,
    HeapLow=40, HeapCritical=41, SntpSynced=42,
    OtaStart=50, OtaDone=51, OtaFail=52
};

struct EventRecord
{
    std::uint32_t uptimeSec=0;
    std::uint32_t epochSec=0;
    std::uint16_t seq=0;
    std::uint16_t boot=0;
    std::uint16_t p1=0;
    std::uint16_t p2=0;
    std::uint8_t type=0;
    std::uint8_t reason=0;
};

class EventLog
{
public:
    explicit EventLog(std::string directory);
    bool initialize(std::string* error=nullptr);
    void record(EventType type, std::uint8_t reason=0, std::uint16_t p1=0, std::uint16_t p2=0);
    void markWsReceive();
    std::string toJson(std::size_t count=16) const;
    std::size_t size() const;
private:
    bool loadLocked(std::string* error);
    bool saveLocked(std::string* error=nullptr) const;
    static const char* typeName(std::uint8_t type);
    bool deduplicateLocked(EventType type, std::uint8_t reason);
    std::string directory_;
    std::string filePath_;
    mutable std::mutex mutex_;
    std::deque<EventRecord> records_;
    std::uint16_t bootId_=0;
    std::uint16_t sequence_=0;
    std::chrono::steady_clock::time_point started_{};
    std::chrono::steady_clock::time_point lastWsReceive_{};
    bool initialized_=false;
};
} // namespace chzdr
