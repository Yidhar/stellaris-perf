#pragma once
#include "border_prefix.hpp"
#include <vector>
#include <cstring>

namespace perf::fleet_path {
using P=uintptr_t;
using I=uint32_t;
using Node=gateway::border::Node;
struct Key {
    P fleet,source,country,access,table;
    I gen,fid,sid,cid,accessFlags,mode;
    uint8_t data[sdk::rt::SFleetPathfindData_bytes];
    bool operator==(const Key&) const = default;
};
// No capacity, slot or state survives its Calc call. Storage points only to
// other retained nodes; it never points back into the search's stack.
struct Cell {
    Node node{};
    I id{};
};
struct Prefix {
    static constexpr I limit=4096;
    Key key{};
    std::vector<Cell> cells;
    bool live=false, exhausted=false;
    void reset(){live=false;exhausted=false;}
    bool take(const Key& src,const Node* a,const uint8_t* state,I n,bool full) {
        reset();
        const I from=src.sid&sdk::rt::AStarSystem_index_mask;
        if(!n || n>limit || from>=n)return false;
        try { cells.resize(n); } catch(...){return false;}
        for(I i=0;i<n;++i){
            Cell& o=cells[i];
            if(state[i*sdk::rt::AStarState_stride]!=sdk::rt::AStarState_closed) {
                o.node.system=nullptr; continue;
            }
            Node v{};
            std::memcpy(&v,a+i,sizeof(v));
            // A refused system was also closed but has no path record.
            if(!v.system){o.node.system=nullptr;continue;}
            const I id=*reinterpret_cast<const I*>(P(v.system)+sdk::rt::CGalacticObject_id);
            if((id&sdk::rt::AStarSystem_index_mask)!=i)return false;
            if(v.prev) {
                const auto delta=P(v.prev)-P(a);
                if(delta>=n*sizeof(Node)||delta%sizeof(Node)||i==from)return false;
                const auto j=delta/sizeof(Node);
                if(j==i || state[j*sdk::rt::AStarState_stride]!=sdk::rt::AStarState_closed)return false;
                v.prev=&cells[j].node;
            } else if(i!=from)return false;
            o.node=v;o.id=id;
        }
        if(P(cells[from].node.system)!=src.source || cells[from].id!=src.sid)return false;
        key=src;exhausted=full;live=true;return true;
    }
    Node* path(I dst,P sys,bool& negative) {
        negative=false;
        const I end=dst&sdk::rt::AStarSystem_index_mask;
        if(!live || end>=cells.size())return nullptr;
        Cell& last=cells[end];
        if(!last.node.system){negative=exhausted;return nullptr;}
        if(P(last.node.system)!=sys || last.id!=dst)return nullptr;
        Node* v=&last.node;
        for(size_t i=0;i<cells.size() && v && v->system;++i) {
            if(!v->prev)return P(v->system)==key.source?&last.node:nullptr;
            v=v->prev;
        }
        return nullptr;
    }
};
}
