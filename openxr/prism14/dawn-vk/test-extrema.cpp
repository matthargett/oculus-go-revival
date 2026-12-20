// SPDX-License-Identifier: GPL-3.0-only
#include "extrema.h"
#include <cassert>
using namespace prism::extrema;
int main(){
    using Words=std::vector<uint32_t>;
    Words s={0x07230203u,0x10000,0,40,0,
        (6u<<16)|11,1,0,0,0,0,
        (4u<<16)|15,4,2,0,
        (7u<<16)|12,3,4,1,79,5,6,
        (7u<<16)|12,3,7,1,80,5,6,
        (8u<<16)|12,3,8,1,81,5,6,9,
        (7u<<16)|12,3,10,11,79,5,6};
    std::memcpy(&s[7],"GLSL.std.450",13);
    auto orig=s;
    Edit edit;
    assert(edit.prepare(s.data(),s.size()));
    assert(s==orig && edit.mins==1 && edit.maxes==1 && edit.clamps==1);
    Words compare=s;
    compare[19]=37;compare[26]=40;compare[33]=43;
    assert(edit.words==compare);
    auto unchanged=[&](const Words& input){
        assert(!edit.prepare(input.data(),input.size()));
    };
    unchanged(compare);
    for(auto i:{0,3,5,6,7,11,12,15,29}){
        auto bad=s;bad[i]=0;unchanged(bad);
    }
    auto cut=s;cut.pop_back();unchanged(cut);
    auto duplicate=s;duplicate.insert(duplicate.end(),s.begin()+11,s.begin()+15);
    unchanged(duplicate);
    auto wrong=s;wrong[33]=80;unchanged(wrong);
    assert(!edit.prepare(nullptr,s.size()));
    assert(!edit.prepare(s.data(),(1u<<20)+1));
}
