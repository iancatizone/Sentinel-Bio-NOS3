/* Exercise the production protocol core against fs_comms through a PTY. */
#include "rockblock_protocol.hpp"
#include <unistd.h>
#include <poll.h>
#include <chrono>
#include <fstream>
int main(int argc,char **argv) {
    if(argc!=2) return 2;
    Nos3::RockblockProtocol modem(1);
    modem.output=[](const std::string& s){size_t off=0; while(off<s.size()) { ssize_t n=write(1,s.data()+off,s.size()-off); if(n<=0) return; off+=(size_t)n; }};
    modem.deliver=[&](unsigned,const std::string& s){std::ofstream f(argv[1],std::ios::app); f<<s<<"\n"; f.flush(); return bool(f);};
    auto now=[](){return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();};
    for(;;) {
        struct pollfd fd={0,POLLIN,0};
        if(poll(&fd,1,10)>0 && (fd.revents&POLLIN)) {
            unsigned char bytes[512]; ssize_t n=read(0,bytes,sizeof bytes);
            if(n>0) modem.feed(bytes,(size_t)n,now());
        }
        modem.tick(now());
    }
}
