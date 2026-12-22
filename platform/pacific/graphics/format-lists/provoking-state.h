// SPDX-License-Identifier: Apache-2.0
// Only for the byte-pinned Pacific Android 14 arm64 lab ICD.
#pragma once
#include <atomic>
#include <cstdint>
#include <cstring>

namespace pacific_pc {
using Address=uintptr_t;
static_assert(sizeof(Address)==8);

template<class T> static T load(Address p, size_t offset) {
    T value;
    memcpy(&value,reinterpret_cast<const void *>(p+offset),sizeof(value));
    return value;
}

constexpr uint32_t lastBit=1u<<10;
enum class Result {ok,object,owner,buffer,extent,stream,header,state};
struct Plan {
    Address mirror[2]{};
    Address payload[2]{};
    uint32_t words[2]{};
    unsigned count=0;
    void commit() const {
        for(unsigned i=0;i<count;++i) {
            uint32_t word=words[i]|lastBit;
            memcpy(reinterpret_cast<void *>(mirror[i]),&word,sizeof(word));
            memcpy(reinterpret_cast<void *>(payload[i]),&word,sizeof(word));
        }
        std::atomic_thread_fence(std::memory_order_release);
    }
};

// The 0x1010-byte pipeline owns its state allocation until destruction.
// Inspect both draw and optional binning streams before modifying either.
// Do not follow the pointer to the shared shader compiler/cache object.
static Result inspect(Address base,Address owner,Address p,Plan &plan) {
    if(!p || !base || (p&7) || load<Address>(p,0)!=base+0x188630 ||
       load<uint32_t>(p,8)!=12) return Result::object;
    if(!owner || load<Address>(p,0x58)!=owner) return Result::owner;
    auto bo=load<Address>(p,0xaa0);
    if(!bo || (bo&7) || load<Address>(bo,0)!=base+0x1890f0) return Result::buffer;
    auto cpu=load<Address>(bo,0x100);
    auto bytes=load<uint64_t>(bo,0xe0);
    auto primary=load<uint32_t>(p,0xab8);
    auto secondary=load<uint32_t>(p,0xbf0);
    if(!cpu || (cpu&3) || bytes>UINTPTR_MAX-cpu || primary<8 ||
       (secondary && primary!=secondary) ||
       (static_cast<uint64_t>(primary)+secondary)*4>bytes) return Result::extent;
    Plan pending;
    for(unsigned i=0;i<(secondary?2u:1u);++i) {
        auto stream=load<Address>(p,i?0xbe8:0xab0);
        if(stream!=cpu+static_cast<uint64_t>(i)*primary*4) return Result::stream;
        // Exact four type-4 register writes from the two packet builders.
        if(load<uint32_t>(stream,0)!=0x40e0a001 ||
           load<uint32_t>(stream,8)!=0x40e1b001 ||
           load<uint32_t>(stream,16)!=0x48e09401 ||
           load<uint32_t>(stream,24)!=0x40e38401) return Result::header;
        uint32_t word=load<uint32_t>(stream,28);
        size_t offset=i?0xa64:0x570;
        if((word&lastBit) || word!=load<uint32_t>(p,offset)) return Result::state;
        pending.words[i]=word;
        pending.mirror[i]=p+offset;
        pending.payload[i]=stream+28;
        ++pending.count;
    }
    plan=pending;
    return Result::ok;
}
}
