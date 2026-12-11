#ifndef SENTINELBIO_ROCKBLOCK_PROTOCOL_HPP
#define SENTINELBIO_ROCKBLOCK_PROTOCOL_HPP
#include <string>
#include <functional>
#include <stdexcept>
#include <cmath>
namespace Nos3 {
/* Bounded ASCII subset of the 9603 AT protocol. Time is injected for tests. */
class RockblockProtocol {
public:
    bool network=true, antenna=true;
    double supply=5.0, delay=5.0;
    std::function<void(const std::string&)> output;
    std::function<bool(unsigned,const std::string&)> deliver;
    std::function<void(bool)> power;
    explicit RockblockProtocol(double seconds=5.0):delay(seconds) {
        if(!std::isfinite(seconds)||seconds<0||seconds>90) throw std::invalid_argument("session-seconds must be 0..90");
    }
    void feed(const unsigned char *p,size_t n,double now) {
        for(size_t i=0;i<n;i++) {
            if(p[i]=='\n' && line.empty()) continue;
            if(p[i]=='\r') {
                std::string request=line; line.clear();
                if(overflow) { overflow=false; text=false; send("\r\nERROR\r\n"); }
                else command(request,now);
            } else if(line.size()<360) line+=(char)p[i];
            else overflow=true;
        }
    }
    void tick(double now) {
        if(!busy || now<deadline) return;
        busy=false;
        unsigned status=!antenna?33:(!network?32:0);
        if(status==0 && !mo.empty() && (!deliver || !deliver(sequence,mo))) status=17;
        send("\r\n+SBDIX: "+std::to_string(status)+", "+std::to_string(sequence)+", 0, 0, 0, 0\r\n\r\nOK\r\n");
        if(status==0 && !mo.empty()) sequence=(sequence+1)%65536;
        if(power) power(false);
    }
private:
    std::string line,mo;
    bool overflow=false,text=false,busy=false,echo=true;
    unsigned sequence=0;
    double deadline=0;
    void send(const std::string& s) { if(output) output(s); }
    void command(const std::string& s,double now) {
        if(supply<4.5 || supply>5.5) return; // unpowered/out-of-range: no UART response
        if(busy) { send("\r\nERROR\r\n"); return; }
        if(text) {
            text=false;
            if(s.size()>340) send("\r\nERROR\r\n");
            else { mo=s; send("\r\n0\r\nOK\r\n"); }
            return;
        }
        if(echo) send(s+"\r");
        if(s=="AT" || s=="AT&K0") send("\r\nOK\r\n");
        else if(s=="ATE0" || s=="ATE1") { echo=s=="ATE1"; send("\r\nOK\r\n"); }
        else if(s=="AT+CSQ") send(network&&antenna?"\r\n+CSQ: 5\r\nOK\r\n":"\r\n+CSQ: 0\r\nOK\r\n");
        else if(s=="AT+SBDD0") { mo.clear(); send("\r\n0\r\nOK\r\n"); }
        else if(s=="AT+SBDWT") { text=true; send("\r\nREADY\r\n"); }
        else if(s.compare(0,9,"AT+SBDWT=")==0) {
            if(s.size()-9>120) send("\r\nERROR\r\n");
            else { mo=s.substr(9); send("\r\n0\r\nOK\r\n"); }
        } else if(s=="AT+SBDIX") {
            busy=true; deadline=now+delay; if(power) power(true);
        } else send("\r\nERROR\r\n");
    }
};
}
#endif
