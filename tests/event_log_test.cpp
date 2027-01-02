#include "event_log.hpp"
#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

int main()
{
    const std::string dir="/tmp/chzdr-event-log-test-"+std::to_string(::getpid());
    std::filesystem::remove_all(dir);
    {
        chzdr::EventLog log(dir);
        std::string error;
        assert(log.initialize(&error));
        assert(log.size()==1);
        log.record(chzdr::EventType::WsDisconnected, 7, 0);
        log.record(chzdr::EventType::WsDisconnected, 7, 0);
        const std::string deduplicated = log.toJson(1);
        assert(deduplicated.find("\\\"p1\\\":1") != std::string::npos);
        assert(log.size()==2);
        for(unsigned i=0;i<205;++i)
            log.record(chzdr::EventType::WsConnected,0,static_cast<std::uint16_t>(i));
        assert(log.size()==200);
        const std::string json=log.toJson(2);
        assert(json.find("\"command_type\":\"event_log\"")!=std::string::npos);
        assert(json.find("\"count\":2")!=std::string::npos);
        assert(json.find("\"type\":\"WS_CONNECTED\"")!=std::string::npos);
    }
    {
        chzdr::EventLog log(dir);
        assert(log.initialize());
        assert(log.size()<=200);
        assert(log.toJson(1).find("\"boot_id\":2")!=std::string::npos);
    }
    std::filesystem::remove_all(dir);
}
