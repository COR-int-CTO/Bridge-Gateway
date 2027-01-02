#include "event_log.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <utility>

namespace chzdr
{
namespace
{
constexpr std::size_t kCapacity=200;
constexpr std::uint32_t kEpochFloor=1600000000U;
constexpr auto kDedupWindow=std::chrono::seconds(300);
bool critical(std::uint8_t t)
{
    return t==1 || t==2 || t==3 || t==4 || t==5 || t==51;
}
bool deduplicated(std::uint8_t t)
{
    return t==11 || t==12 || t==31 || t==33 || t==40 || t==35 || t==36;
}
}

EventLog::EventLog(std::string directory)
    : directory_(std::move(directory)), filePath_(directory_+"/events.log") {}

bool EventLog::initialize(std::string* error)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if(initialized_) return true;
    std::error_code ec;
    std::filesystem::create_directories(directory_,ec);
    if(ec) { if(error)*error="не удалось создать каталог журнала: "+ec.message(); return false; }
    if(!loadLocked(error)) return false;
    bootId_=static_cast<std::uint16_t>(bootId_+1U);
    started_=std::chrono::steady_clock::now();
    lastWsReceive_=started_;
    initialized_=true;
    EventRecord r;
    r.seq=static_cast<std::uint16_t>(++sequence_);
    r.boot=bootId_;
    r.type=static_cast<std::uint8_t>(EventType::Boot);
    r.uptimeSec=0;
    const auto now=std::time(nullptr);
    if(now>static_cast<std::time_t>(kEpochFloor)) r.epochSec=static_cast<std::uint32_t>(now);
    records_.push_back(r);
    while(records_.size()>kCapacity) records_.pop_front();
    if(!saveLocked(error)) { initialized_=false; return false; }
    if(error) error->clear();
    return true;
}

bool EventLog::loadLocked(std::string* error)
{
    std::ifstream in(filePath_);
    if(!in) {
        if(errno!=ENOENT && std::filesystem::exists(filePath_)) {
            if(error)*error="не удалось открыть файл журнала";
            return false;
        }
        return true;
    }
    std::string magic;
    unsigned version=0, boot=0, seq=0, count=0;
    if(!(in>>magic>>version>>boot>>seq>>count) || magic!="CHZDR-EVENTS" || version!=1 || count>kCapacity) {
        if(error)*error="повреждён заголовок журнала событий";
        return false;
    }
    std::deque<EventRecord> loaded;
    for(unsigned i=0;i<count;++i) {
        EventRecord r;
        unsigned type=0, reason=0;
        if(!(in>>r.seq>>r.boot>>r.uptimeSec>>r.epochSec>>type>>reason>>r.p1>>r.p2) ||
           type>255U || reason>255U) {
            if(error)*error="повреждена запись журнала событий";
            return false;
        }
        r.type=static_cast<std::uint8_t>(type);
        r.reason=static_cast<std::uint8_t>(reason);
        loaded.push_back(r);
    }
    records_=std::move(loaded);
    bootId_=static_cast<std::uint16_t>(boot);
    sequence_=static_cast<std::uint16_t>(seq);
    return true;
}

bool EventLog::saveLocked(std::string* error) const
{
    const std::string temp=filePath_+".tmp";
    {
        std::ofstream out(temp,std::ios::trunc);
        if(!out) { if(error)*error="не удалось создать временный файл журнала"; return false; }
        out<<"CHZDR-EVENTS 1 "<<bootId_<<' '<<sequence_<<' '<<records_.size()<<'\n';
        for(const auto& r:records_)
            out<<r.seq<<' '<<r.boot<<' '<<r.uptimeSec<<' '<<r.epochSec<<' '
               <<static_cast<unsigned>(r.type)<<' '<<static_cast<unsigned>(r.reason)<<' '
               <<r.p1<<' '<<r.p2<<'\n';
        out.flush();
        if(!out) { if(error)*error="ошибка записи журнала событий"; return false; }
    }
    int fd=::open(temp.c_str(),O_RDONLY|O_CLOEXEC);
    if(fd<0) { if(error)*error="не удалось открыть временный файл для синхронизации"; return false; }
    const bool synced=::fsync(fd)==0;
    ::close(fd);
    if(!synced || ::rename(temp.c_str(),filePath_.c_str())!=0) {
        if(error)*error="не удалось атомарно сохранить журнал событий";
        return false;
    }
    int dirfd=::open(directory_.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if(dirfd>=0) { (void)::fsync(dirfd); ::close(dirfd); }
    (void)::chmod(filePath_.c_str(),0600);
    return true;
}

bool EventLog::deduplicateLocked(EventType type, std::uint8_t reason)
{
    const auto raw=static_cast<std::uint8_t>(type);
    if(!deduplicated(raw) || records_.empty()) return false;
    auto& last=records_.back();
    const auto now=std::chrono::steady_clock::now();
    const auto lastTime=started_+std::chrono::seconds(last.uptimeSec);
    if(last.type!=raw || last.reason!=reason || now-lastTime>=kDedupWindow) return false;
    if(last.p1<UINT16_MAX) ++last.p1;
    return true;
}

void EventLog::record(EventType type, std::uint8_t reason, std::uint16_t p1, std::uint16_t p2)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if(!initialized_) return;
    if(deduplicateLocked(type,reason)) { (void)saveLocked(); return; }
    EventRecord r;
    r.uptimeSec=static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::steady_clock::now()-started_).count());
    const auto now=std::time(nullptr);
    if(now>static_cast<std::time_t>(kEpochFloor)) r.epochSec=static_cast<std::uint32_t>(now);
    r.seq=static_cast<std::uint16_t>(++sequence_);
    r.boot=bootId_;
    r.type=static_cast<std::uint8_t>(type);
    r.reason=reason; r.p1=p1; r.p2=p2;
    records_.push_back(r);
    while(records_.size()>kCapacity) records_.pop_front();
    if(critical(r.type)) (void)saveLocked();
    else (void)saveLocked();
}

void EventLog::markWsReceive()
{
    std::lock_guard<std::mutex> lock(mutex_);
    lastWsReceive_=std::chrono::steady_clock::now();
}

const char* EventLog::typeName(std::uint8_t type)
{
    switch(type) {
    case 1:return "BOOT"; case 2:return "WDT_REBOOT"; case 3:return "PANIC";
    case 4:return "BROWNOUT"; case 5:return "FACTORY_RESET"; case 6:return "SW_RESET";
    case 10:return "WS_CONNECTED"; case 11:return "WS_DISCONNECTED"; case 12:return "WS_ERROR";
    case 13:return "WS_SOFT_RESTART"; case 14:return "WS_STUCK"; case 15:return "WS_AUTH_OK";
    case 16:return "WS_AUTH_FAIL"; case 20:return "BACKEND_SILENT"; case 21:return "HEARTBEAT_LOST";
    case 30:return "ETH_UP"; case 31:return "ETH_DOWN"; case 32:return "WIFI_UP";
    case 33:return "WIFI_DOWN"; case 34:return "NET_READY"; case 35:return "NET_LOST";
    case 36:return "DEF_NETIF_LOST"; case 37:return "FAILOVER_SWITCH";
    case 40:return "HEAP_LOW"; case 41:return "HEAP_CRITICAL"; case 42:return "SNTP_SYNCED";
    case 50:return "OTA_START"; case 51:return "OTA_DONE"; case 52:return "OTA_FAIL";
    default:return "UNKNOWN";
    }
}

std::string EventLog::toJson(std::size_t count) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    if(count==0) count=16;
    count=std::min(count,kCapacity);
    const std::size_t n=std::min(count,records_.size());
    std::ostringstream out;
    out<<"{\"command_type\":\"event_log\",\"boot_id\":"<<bootId_
       <<",\"count\":"<<n<<",\"events\":[";
    for(std::size_t i=0;i<n;++i) {
        const auto& r=records_[records_.size()-1U-i];
        if(i) out<<',';
        out<<"{\"seq\":"<<r.seq<<",\"boot\":"<<r.boot
           <<",\"up\":"<<r.uptimeSec<<",\"ep\":"<<r.epochSec
           <<",\"type\":\""<<typeName(r.type)<<"\",\"reason\":"<<static_cast<unsigned>(r.reason)
           <<",\"p1\":"<<r.p1<<",\"p2\":"<<r.p2<<'}';
    }
    out<<"]}";
    return out.str();
}

std::size_t EventLog::size() const { std::lock_guard<std::mutex> lock(mutex_); return records_.size(); }
} // namespace chzdr
