#include <rockblock_protocol.hpp>
#include <sim_i_hardware_model.hpp>
#include <sim_hardware_model_factory.hpp>
#include <Uart/Client/Uart.hpp>
#include <boost/property_tree/json_parser.hpp>
#include <chrono>
#include <thread>
#include <mutex>
#include <memory>
#include <fstream>
#include <functional>
#include <cstdlib>
#include <cstdio>
namespace Nos3 {
class Rockblock9603 : public SimIHardwareModel {
    std::unique_ptr<NosEngine::Uart::Uart> uart;
    RockblockProtocol modem;
    std::mutex mutex;
    std::string capture,state;
    void trace(const char *direction,const std::string& bytes) {
        static const char hex[]="0123456789abcdef"; std::string encoded;
        for(unsigned char c:bytes) { encoded+=hex[c>>4]; encoded+=hex[c&15]; }
        boost::property_tree::ptree p; p.put("direction",direction);
        p.put("timestamp_unix",std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count());
        p.put("ascii",bytes); p.put("hex",encoded);
        std::ofstream f((capture+".uart.jsonl").c_str(),std::ios::app);
        if(f) boost::property_tree::write_json(f,p,false);
    }
    static double now() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    void load(bool tx) {
        if(state.empty()) return;
        const std::string temp=state+".tmp";
        const char *mode=(modem.supply<4.5||modem.supply>5.5)?"off":(tx?"transmit":"idle");
        { std::ofstream f(temp.c_str()); f<<"rockblock_mode="<<mode<<"\n"; if(!f) return; }
        std::rename(temp.c_str(),state.c_str());
    }
    bool delivered(unsigned sequence,const std::string& payload) {
        static const char hex[]="0123456789abcdef"; std::string bytes;
        for(unsigned char c:payload) { bytes+=hex[c>>4]; bytes+=hex[c&15]; }
        boost::property_tree::ptree p;
        p.put("kind","simulated_sbd_mo"); p.put("momsn",sequence);
        p.put("timestamp_unix",std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count());
        p.put("bytes",payload.size()); p.put("ascii",payload); p.put("hex",bytes);
        std::ofstream f(capture.c_str(),std::ios::app); if(!f) return false;
        boost::property_tree::write_json(f,p,false); f.flush(); return bool(f);
    }
    void receive(const uint8_t* bytes,size_t count) {
        std::lock_guard<std::mutex> lock(mutex);
        trace("obc_to_modem",std::string(reinterpret_cast<const char*>(bytes),count));
        modem.feed(bytes,count,now());
    }
public:
    explicit Rockblock9603(const boost::property_tree::ptree& cfg):SimIHardwareModel(cfg),
      modem(cfg.get("simulator.hardware-model.session-seconds",5.0)),
      capture(cfg.get("simulator.hardware-model.capture-file",std::string("rockblock-mo.jsonl"))),
      state(std::getenv("FS_ROCKBLOCK_STATE_FILE")?std::getenv("FS_ROCKBLOCK_STATE_FILE"):"") {
        modem.network=cfg.get("simulator.hardware-model.network-available",true);
        modem.antenna=cfg.get("simulator.hardware-model.antenna-connected",true);
        modem.supply=cfg.get("simulator.hardware-model.supply-voltage",5.0);
        if(!std::isfinite(modem.supply)||modem.supply<0) throw std::invalid_argument("invalid supply-voltage");
        const std::string uri=cfg.get("common.nos-connection-string",std::string("tcp://nos-engine-server:12001"));
        const std::string bus=cfg.get("simulator.hardware-model.uart-bus",std::string("usart_2"));
        const int port=cfg.get("simulator.hardware-model.node-port",42);
        modem.deliver=[this](unsigned seq,const std::string& s) { return delivered(seq,s); };
        modem.power=[this](bool tx) { load(tx); };
        uart.reset(new NosEngine::Uart::Uart(_hub,"rockblock-9603",uri,bus));
        uart->open(port);
        modem.output=[this](const std::string& s) {
            trace("modem_to_obc",s);
            uart->write(reinterpret_cast<const uint8_t*>(s.data()),s.size());
        };
        uart->set_read_callback(std::bind(&Rockblock9603::receive,this,std::placeholders::_1,std::placeholders::_2));
        load(false);
    }
    ~Rockblock9603() override { uart->close(); }
    void run() override {
        for(;;) {
            { std::lock_guard<std::mutex> lock(mutex); modem.tick(now()); }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
};
REGISTER_HARDWARE_MODEL(Rockblock9603,"SENTINELBIO_ROCKBLOCK9603");
}
