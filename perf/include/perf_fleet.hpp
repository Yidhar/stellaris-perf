#pragma once
#include "perf_exhaust_math.hpp"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

// The strike crafts as the scene thread has them. perf_flock.cpp makes one Frame per main loop, on a
// thread of its own; the tape of a picture holds the newest. A craft keeps its row number as long as it lives, and every
// row says with the craft's full id (its generation included) who is in it: a number or an address used again is noticed.
namespace perf::fleet {

constexpr int kElement = 256, kInstances = 256, kLevels = 16;   // as perf_instances.cpp
constexpr uint16_t kNoClass = 0xffff;

struct Class {                      // crafts that differ in nothing but place and age; never changes once made
    unsigned char element[kElement];   // the constants of one object; matrix and age are filled in
    float sphere[4], reach, per_age;   // per_age: NaN = none
    int lods;
    std::vector<float> lod;
};
struct Row {
    uint32_t id, at;                // the craft's full id; its row number
    uint16_t cls, set;              // kNoClass: the engine draws the hull; 0 = no flames
    uint32_t seed;
    float world[16];
    float age;                      // of the craft
    int piece;                      // its trail; -1 = none
    double burning;                 // age of its flames
};
struct Vertex { float p[3]; uint32_t rest[2]; };
struct Piece { int row, start, n; };   // a trail: n vertices from `start` on, the newest last. All of them are one strip
struct Frame {
    std::atomic<int> refs{0};
    std::atomic<int> done{0};
    bool ok = true;
    uint64_t serial = 0;
    uint32_t rows_at = 0;           // row numbers are below this
    std::vector<Row> rows;
    std::shared_ptr<const std::vector<std::shared_ptr<const Class>>> classes;
    std::vector<Vertex> vertices;
    std::vector<Piece> pieces;
    void Wait() { for (int none = 0; !done.load(std::memory_order_acquire);) WaitOnAddress(&done, &none, sizeof none, INFINITE); }
    void Done() { done.store(1, std::memory_order_release), WakeByAddressAll(&done); }
};
struct Look {                       // one camera's view of them, as the main thread saw it
    float planes[16], eye[3];
    int view;
    bool main;                      // the player's camera: the scene thread takes its own instead
};

// a mesh item that stands for all crafts of a class and level: in the four bytes the engine leaves alone
constexpr uint32_t kTag = 0x5A000000;
inline uint32_t Tag(int cls, int level) { return kTag | (uint32_t)cls << 8 | (uint32_t)level; }
inline bool Tagged(uint32_t t) { return (t & 0xFF000000) == kTag; }

bool Usable();                      // instances: hulls can be drawn this way now
uint64_t LookOf(uintptr_t mesh, unsigned char* element);   // instances: all the mesh pass reads of it but place and age; 0 = it cannot stand for others
// the game's thread, while a frame is recorded: into the frame
void Carry(Frame* f);               // the crafts of this frame; the newest counts
void See(const Look& look);
void Hulls(int view, int cls, int level, int stages, uint32_t indices, bool instanced);
void Records(void* buffer, int view, const std::vector<int>& first, int room, uint32_t bytes);   // each set's records begin at first[set]
void FlameDraw(int view, int set, uint32_t indices);
void Trails();
}  // namespace perf::fleet
