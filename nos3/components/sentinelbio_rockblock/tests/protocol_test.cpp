#include "rockblock_protocol.hpp"
#include <cassert>
#include <iostream>
int main() {
    Nos3::RockblockProtocol m(5); std::string reply,delivered; int count=0; bool tx=false;
    m.output=[&](const std::string& s){reply+=s;};
    m.deliver=[&](unsigned,const std::string& s){delivered=s; count++; return true;};
    m.power=[&](bool active){tx=active;};
    auto feed=[&](const std::string& s){reply.clear(); m.feed((const unsigned char*)s.data(),s.size(),0);};
    feed("AT\r"); assert(reply.find("OK")!=std::string::npos);
    feed("ATE0\r"); feed("AT&K0\r");
    feed("AT+SBD"); assert(reply.empty()); feed("WT\r"); assert(reply.find("READY")!=std::string::npos);
    std::string max(340,'X'); feed(max+"\r"); assert(reply.find("OK")!=std::string::npos);
    feed("AT+SBDIX\r"); assert(tx&&reply.empty()); m.tick(4.9); assert(count==0);
    m.tick(5); assert(count==1&&delivered==max&&!tx&&reply.find("+SBDIX: 0,")!=std::string::npos);
    m.tick(6); assert(count==1);
    feed("AT+SBDWT\r"); feed(std::string(341,'x')+"\r"); assert(reply.find("ERROR")!=std::string::npos);
    feed("AT+SBDWT="+std::string(121,'x')+"\r"); assert(reply.find("ERROR")!=std::string::npos);
    m.network=false; feed("AT+SBDIX\r"); m.tick(5); assert(count==1&&reply.find("+SBDIX: 32,")!=std::string::npos);
    m.network=true; m.antenna=false; feed("AT+SBDIX\r"); m.tick(5); assert(count==1);
    m.antenna=true; m.supply=0; feed("AT\r"); assert(reply.empty());
    m.supply=5; feed(std::string(1000,'x')+"\rAT\r"); assert(reply.find("ERROR")!=std::string::npos&&reply.find("OK")!=std::string::npos);
    std::cout<<"RockBLOCK protocol: fragmentation, limits, delay, failure, power, recovery passed\n";
}
