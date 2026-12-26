#pragma once
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>

// The parts of craft_exhaust (perf_exhaust.hpp) that need neither the game nor a graphics card: what the vertex shader reads,
// how it finds the particles that are alive, and the shader itself, made from the engine's own text.
namespace perf::exhaust {
struct Matrix { float m[4][4]; };

constexpr int kPool = 512;         // particles filmed per layer
constexpr int kSamples = 17;       // moments of each, from birth to death
constexpr int kTexels = 3;         // per moment: place and size; turn and length of its life; colour, red first
constexpr int kMaxFlames = 12;     // of one craft
constexpr int kMaxQuads = 16384;   // of one craft and layer, what 16 bit indices reach

struct Record {          // of one craft
    float a[4], b[4], c[4];   // its three axes in the world, the engine's row vectors; the fourth numbers are its place
    uint32_t whole;      // the age of its flames, whole seconds
    float part;          // and the rest
    uint32_t seed, unused;
};
static_assert(sizeof(Record) == 64);
inline Record Pack(const Matrix& w, double age, uint32_t seed) {
    Record r{};
    for (int k = 0; k < 3; ++k) r.a[k] = w.m[0][k], r.b[k] = w.m[1][k], r.c[k] = w.m[2][k];
    r.a[3] = w.m[3][0], r.b[3] = w.m[3][1], r.c[3] = w.m[3][2];
    age = age > 0 ? std::fmod(age, 4294967296.) : 0;
    r.whole = (uint32_t)age, r.part = (float)(age - r.whole), r.seed = seed;
    if (r.part >= 1.f) r.part = 0x1.fffffep-1f;   // rounded up
    return r;
}

struct Constants {       // of one draw: the flames of one kind on one hull, one layer
    float a[kMaxFlames][4], b[kMaxFlames][4], c[kMaxFlames][4];
    uint32_t flames, slots, first, base;
    float rate, jitter, scale;
    uint32_t fixed;
};
static_assert(sizeof(Constants) == kMaxFlames * 48 + 32);
// Particles a second as 16 whole bits and 16 of a fraction. The number of particles a flame has let go is counted with it in
// integers: with floats the flames would tremble after a few hours of battle.
inline uint32_t Fixed(float rate) { return (uint32_t)(rate * 65536. + .5); }
inline float Rate(uint32_t fixed) { return fixed / 65536.f; }
// How many of the newest have to be looked at so that none that lives is left out; one more where births are at random.
inline uint32_t Slots(float rate, float life, bool jitter) { return (uint32_t)std::ceil(rate * life) + 1 + jitter; }

// ---- the shader: the engine's own text, fed with what it would have found in its buffers

inline constexpr char kHead[] = R"(
struct ExCraft { float4 a, b, c; uint whole; float part; uint seed, unused; };
StructuredBuffer<ExCraft> ex_crafts : register(t60);
Buffer<float4> ex_film : register(t61);
cbuffer ExLayer : register(b5)
{
	float4 ex_a[12], ex_b[12], ex_c[12];
	uint ex_flames, ex_slots, ex_first, ex_base;
	float ex_rate, ex_jitter, ex_scale;
	uint ex_fixed;
};
static float2 ex_Scale;
static float4x4 ex_Matrices[1];
#define Scale ex_Scale
#define WorldMatrices ex_Matrices
uint ExHash( uint x ) { x = x * 747796405u + 2891336453u; x = ( ( x >> ( ( x >> 28u ) + 4u ) ) ^ x ) * 277803737u; return ( x >> 22u ) ^ x; }
float ExUnit( uint x ) { return ( ExHash( x ) >> 8 ) * ( 1.0f / 16777216.0f ); }
)";
inline constexpr char kTail[] = R"(
@OUT@ main( uint ex_vertex : SV_VertexID, uint ex_instance : SV_InstanceID )
{
	@OUT@ o = (@OUT@)0;
	o.vPosition = float4( 0, 0, -1, 1 );
	ExCraft c = ex_crafts[ex_first + ex_instance];
	uint quad = ex_vertex >> 2, flame = quad / ex_slots, slot = quad % ex_slots;
	uint own = ExHash( c.seed + flame * 7919u );
	// how many particles it has let go, as 16 whole bits and a fraction that stays exact however long the game runs
	uint fixed = c.whole * ex_fixed;
	float more = ( fixed & 65535 ) * ( 1.0f / 65536.0f ) + c.part * ex_rate - ExUnit( own );
	uint newest = (uint)( (int)( fixed >> 16 ) + (int)floor( more ) );
	if( c.whole < 64 && (float)slot > (float)c.whole * ex_rate + c.part * ex_rate - ExUnit( own ) ) return o;
	uint chance = ExHash( own ^ ( ( ( newest - slot ) & 65535 ) * 2654435761u ) );
	float age = ( slot + frac( more ) - ex_jitter * ExUnit( chance + 1 ) ) / ex_rate;
	uint at = ( ex_base + ( chance >> 7 ) % 512 ) * 51;
	float life = ex_film[at + 1].w, u = age / life;
	if( age < 0 || u >= 1 ) return o;
	float s = u * 16.0f;
	uint i = min( (uint)s, 15 ) * 3 + at;
	s -= min( floor( s ), 15.0f );
	float4 p = lerp( ex_film[i], ex_film[i + 3], s ), r = lerp( ex_film[i + 1], ex_film[i + 4], s ), q = lerp( ex_film[i + 2], ex_film[i + 5], s );
	// the flame's place on the hull, then the hull's in the world; the engine takes the lengths out and gives them back as scale
	float4 x = ex_a[flame], y = ex_b[flame], z = ex_c[flame];
	float3 X = x.x * c.a.xyz + x.y * c.b.xyz + x.z * c.c.xyz, Y = y.x * c.a.xyz + y.y * c.b.xyz + y.z * c.c.xyz, Z = z.x * c.a.xyz + z.y * c.b.xyz + z.z * c.c.xyz;
	float3 T = x.w * c.a.xyz + y.w * c.b.xyz + z.w * c.c.xyz + float3( c.a.w, c.b.w, c.c.w );
	float lx = length( X ), ly = length( Y ), lz = length( Z ), k = max( lx, max( ly, lz ) ) * ex_scale;
	X /= max( lx, 1e-9f ), Y /= max( ly, 1e-9f ), Z /= max( lz, 1e-9f );
	ex_Scale = float2( k, k );
	ex_Matrices[0] = float4x4( X.x, Y.x, Z.x, T.x, X.y, Y.y, Z.y, T.y, X.z, Y.z, Z.z, T.z, 0, 0, 0, 1 );
	@IN@ v = (@IN@)0;
	uint corner = ex_vertex & 3;
	v.vUV0 = float2( corner >> 1, corner == 1 || corner == 2 );
	v.vPosSize = p;
	v.vRotation = r.xyz;
	v.vColor = q;
	return ex_main( v );
}
)";
static_assert(kPool == 512 && kSamples * kTexels == 51 && kSamples == 17 && kMaxFlames == 12);   // written out in the text

inline bool Word(char c) { return isalnum((unsigned char)c) || c == '_'; }
inline bool Particles(const char* text) { return strstr(text, "vPosSize") != nullptr; }   // a shader that draws particles as quads
// false: a text of another form. One main with one argument is expected, that reads what the film has.
inline bool Transform(const std::string& s, std::string& out) {
    size_t q = std::string::npos, m = 0;
    int found = 0;
    while ((m = s.find("main", m)) != std::string::npos) {
        size_t k = m + 4;
        while (k < s.size() && isspace((unsigned char)s[k])) ++k;
        if (m && !Word(s[m - 1]) && k < s.size() && s[k] == '(') q = m, ++found;
        m += 4;
    }
    if (found != 1) return false;
    for (const char* need : {"vPosSize", "vRotation", "WorldMatrices", "Scale", "vPosition", "vUV0", "vColor"})
        if (s.find(need) == std::string::npos) return false;
    size_t r1 = q;
    while (r1 && isspace((unsigned char)s[r1 - 1])) --r1;
    size_t r0 = r1;
    while (r0 && Word(s[r0 - 1])) --r0;
    const size_t open = s.find('(', q), close = s.find(')', open);
    if (close == std::string::npos) return false;
    const std::string ret = s.substr(r0, r1 - r0), args = s.substr(open + 1, close - open - 1);
    if (args.find(',') != std::string::npos) return false;
    std::string in;
    for (size_t i = 0; i < args.size();) {
        while (i < args.size() && !Word(args[i])) ++i;
        size_t e = i;
        while (e < args.size() && Word(args[e])) ++e;
        const std::string w = args.substr(i, e - i);
        if (w != "const" && w != "in" && in.empty()) in = w;
        i = e;
    }
    if (in.empty() || ret.empty()) return false;
    std::string tail = kTail;
    for (const auto& [a, b] : {std::pair<std::string, std::string>{"@OUT@", ret}, {"@IN@", in}})
        for (size_t p = 0; (p = tail.find(a, p)) != std::string::npos; p += b.size()) tail.replace(p, a.size(), b);
    out = s.substr(0, r0) + kHead + ret + " ex_main" + s.substr(q + 4) + tail;
    return true;
}
}  // namespace perf::exhaust
