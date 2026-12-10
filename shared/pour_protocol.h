#pragma once
#include <stddef.h>
#include <stdint.h>

// One packet fits the default ATT payload (20 bytes). No packed-struct ABI.
namespace pour {
constexpr char kServiceUuid[] = "4fafc201-1fb5-459e-8fcc-c5c9c331914b";
constexpr char kCommandUuid[] = "beb5483e-36e1-4688-b7f5-ea07361b26a8";
constexpr char kAckUuid[] = "beb5483e-36e1-4688-b7f5-ea07361b26a9";
constexpr uint8_t kVersion = 2;
constexpr size_t kPacketBytes = 14;
enum class Kind : uint8_t { Request = 1, Ack = 2, Hello = 3 };
enum class Result : uint8_t { Ready = 0, Applied = 1, Full = 2, Busy = 3, Invalid = 4, Stale = 5, Empty = 6 };
struct Frame {
    Kind kind = Kind::Hello;
    char operation = 0;
    uint32_t session = 0;
    uint32_t sequence = 0;
    Result result = Result::Ready;
    uint8_t count = 0;
};
constexpr bool operationValid(char op) { return op == 'F' || op == 'A' || op == 'R'; }
inline uint32_t read32(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
inline void write32(uint8_t* p, uint32_t v) { for (unsigned i=0;i<4;++i) p[i]=uint8_t(v >> (8*i)); }
inline void encode(const Frame& f, uint8_t* p) {
    p[0]=0xd7; p[1]=kVersion; p[2]=uint8_t(f.kind); p[3]=uint8_t(f.operation);
    write32(p+4,f.session); write32(p+8,f.sequence); p[12]=uint8_t(f.result); p[13]=f.count;
}
inline bool decode(const uint8_t* p, size_t n, Frame& f) {
    if (!p || n!=kPacketBytes || p[0]!=0xd7 || p[1]!=kVersion || !read32(p+4)) return false;
    if (p[2]<1 || p[2]>3 || p[12]>uint8_t(Result::Empty)) return false;
    f.kind=Kind(p[2]); f.operation=char(p[3]); f.session=read32(p+4); f.sequence=read32(p+8);
    f.result=Result(p[12]); f.count=p[13];
    if (f.kind==Kind::Hello) return !f.operation && !f.sequence && !p[12] && !p[13];
    if (f.kind==Kind::Request) return operationValid(f.operation) && f.sequence && !p[12] && !p[13];
    return (!f.sequence && !f.operation && f.result==Result::Ready) ||
        (f.sequence && operationValid(f.operation) && f.result!=Result::Ready);
}
inline Frame reply(const Frame& request, Result result, uint8_t count) {
    Frame out=request; out.kind=Kind::Ack; out.result=result; out.count=count; return out;
}
// Owned exclusively by the aquarium animation loop. Reset for every BLE epoch.
class Receiver {
public:
    void reset() { session_=last_=0; cached_=Frame{}; }
    bool prepare(const Frame& request, Frame& response) {
        if (request.kind==Kind::Hello) {
            if (!session_) session_=request.session;
            // A connection accepts one session only; late HELLO cannot reset dedup.
            if (session_!=request.session) return false;
            response=reply(request,Result::Ready,0); return false;
        }
        if (request.session!=session_ || !session_) { response=reply(request,Result::Invalid,0); return false; }
        if (request.sequence==last_) { response=cached_; return false; }
        if (request.sequence<last_) { response=reply(request,Result::Stale,0); return false; }
        return true;
    }
    Frame finish(const Frame& request, Result result, uint8_t count) {
        last_=request.sequence; cached_=reply(request,result,count); return cached_;
    }
private:
    uint32_t session_=0, last_=0;
    Frame cached_;
};
}  // namespace pour
