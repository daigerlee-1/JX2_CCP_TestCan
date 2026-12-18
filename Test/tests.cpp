#include "../Source/Diagnostic.h"
#include "../Source/Lamp.h"
#include <cassert>
using namespace uds;
int main() {
    Frame tx;
    lamp::CurrentRequest req;
    for (unsigned port=2;port<=9;++port) {
        for (unsigned current=0;current<=255;++current) {
            assert(lamp::currentRequest(port,current,req));
            assert(req.first.id==0x784 && req.last.id==0x784);
            assert(req.first.dlc==8 && req.last.dlc==8);
            const std::array<uint8_t,8> ff{0x10,13,0x31,1,0xFA,0xCC,10,static_cast<uint8_t>(port)};
            const std::array<uint8_t,8> cf{0x21,static_cast<uint8_t>(current),0,0,0,0,0,0};
            assert(req.first.data==ff && req.last.data==cf);
        }
    }
    assert(!lamp::currentRequest(1,80,req) && !lamp::currentRequest(10,80,req));
    assert(!lamp::currentRequest(3,256,req));
    for (unsigned n=0;n<=101;++n) {
        assert(lamp::encode(n,tx));
        assert(tx.id==0x041 && tx.dlc==8 && tx.data[0]==0x06);
        uint64_t payload=0;
        for (unsigned i=0;i<8;++i) payload|=uint64_t{tx.data[i]}<<(8*i);
        assert(payload==((uint64_t{n}<<30)|6U));
    }
    assert(!lamp::encode(102,tx) && !lamp::encode(~0U,tx));
    assert(lamp::encode(30,tx) && tx.data[3]==0x80 && tx.data[4]==0x07);
    for (auto bad : {L"",L" ",L"0 1",L"0x10",L"gg",L"0102030405060708"})
        assert(!encode(physical,bad,tx));
    assert(encode(functional,L"3e 00",tx));
    assert(tx.id==0x7DF && tx.dlc==8 && tx.data[0]==2 && tx.data[3]==0);
    Frame rx{0x780,8,{2,0x7E,0}};
    assert(classify(functional,tx,rx)==Result::Positive);
    assert(classify(physical,tx,rx)==Result::Ignore);
    assert(encode(physical,L"2E 12 34 01 02 03 04",tx));
    assert(tx.id==0x784 && tx.data[0]==7 && tx.data[7]==4);
    auto check = [&](Frame f,Result r){assert(classify(physical,tx,f)==r);};
    check({0x78C,4,{3,0x6E,0x12,0x34}},Result::Positive);
    check({0x78C,4,{3,0x6E,0x12,0x35}},Result::Ignore);
    check({0x78C,3,{3,0x6E,0x12}},Result::Invalid);
    check({0x78C,8,{0x10,0x12}},Result::Unsupported);
    check({0x78C,8,{3,0x7F,0x2E,0x78}},Result::Pending);
    check({0x78C,8,{3,0x7F,0x2E,0x31}},Result::Negative);
    check({0x78C,8,{3,0x7F,0x22,0x31}},Result::Ignore);
}
