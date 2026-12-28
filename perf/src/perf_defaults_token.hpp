#pragma once
#include "stellaris_sdk.hpp"
// Inspect the weapon preference vocabulary without registering a token.
#include <cstdint>
namespace perf::default_token {
using U=std::uintptr_t;
using I=std::uint32_t;
constexpr I unknown=0xffffffffu;
enum : I { hit=0, miss=1, unhandled=2, version=3, fault=4, dictionary=5 };
constexpr U lexerRva=sdk::glob::CStaticLexer_Instance, prefRva=sdk::glob::AutoDefault_fallbackKey;
struct Key {
    U ptr=0;
    char text[96]{};
    I id=unknown,status=unhandled;
};
struct Result {
    I status=unhandled,ndyn=unknown,next=unknown,locale=unknown;
    Key keys[3]{}; // all classes except 7/10, class 7, class 10
    bool ok() const noexcept {return status==hit;}
};
namespace detail {
template<class T> inline T rd(U p) noexcept {return *reinterpret_cast<const volatile T*>(p);}
inline I fingerprint(U p, I n) noexcept {
    I h=2166136261u;
    for(I i=0;i<n;++i)h=(h^rd<unsigned char>(p+i))*16777619u;
    return h;
}
inline bool layout(U base) noexcept {
    if(!base || rd<std::uint16_t>(base)!=0x5a4d)return false;
    const U pe=base+rd<I>(base+0x3c);
    return rd<I>(pe)==0x4550 && rd<I>(pe+8)==sdk::kExeTimestamp && rd<I>(pe+0x50)==sdk::rt::AutoDefault_imageSize &&
        fingerprint(base+sdk::fn::Auto_Candidates+sdk::rt::AutoDefault_Candidates_start,sdk::rt::AutoDefault_Candidates_bytes)==sdk::rt::AutoDefault_Candidates_hash &&
        fingerprint(base+sdk::fn::AutoDefault_Dynamic+sdk::rt::AutoDefault_Entry_start,sdk::rt::AutoDefault_Entry_bytes)==sdk::rt::AutoDefault_Entry_hash &&
        fingerprint(base+sdk::fn::CStaticLexer_Get+sdk::rt::AutoDefault_Lex_start,sdk::rt::AutoDefault_Lex_bytes)==sdk::rt::AutoDefault_Lex_hash &&
        fingerprint(base+sdk::fn::AutoDefault_Lookup,sdk::rt::AutoDefault_Lookup_bytes)==sdk::rt::AutoDefault_Lookup_hash &&
        fingerprint(base+sdk::fn::AutoDefault_Tail,sdk::rt::AutoDefault_Tail_bytes)==sdk::rt::AutoDefault_Tail_hash &&
        fingerprint(base+sdk::fn::AutoDefault_Lower,sdk::rt::AutoDefault_Lower_bytes)==sdk::rt::AutoDefault_Lower_hash;
}
// CString::size/capacity are 64-bit. Only inspect the preference vocabulary.
// The engine lowercases a signed byte; never fold non-ASCII through a plugin CRT.
inline I probe(Key& k, U node, I next,I locale) noexcept {
    const U len=rd<U>(k.ptr+sdk::rt::AutoDefault_strLength),cap=rd<U>(k.ptr+sdk::rt::AutoDefault_strCapacity);
    if(!len||len>=sizeof(k.text)||len>cap)return unhandled;
    const U p=cap<sdk::rt::AutoDefault_small?k.ptr+sdk::rt::CString_text:rd<U>(k.ptr+sdk::rt::CString_text);
    if(!p || rd<char>(p+len))return unhandled;
    for(U i=0;i<len;++i){
        const auto c=rd<unsigned char>(p+i);
        if(c<0x20||c>0x7e)return unhandled;
        k.text[i]=char(c);
    }
    if(k.text[0]=='-'||(k.text[0]>='0'&&k.text[0]<='9'))return unhandled;
    I pos=0;
    for(I steps=0;node && steps<4096;++steps){
        int c=k.text[pos];
        if(c>='A'&&c<='Z')c+=32;
        const int d=c-int(rd<signed char>(node+sdk::rt::AutoDefault_letter));
        if(d)node=rd<U>(node+(d<0?sdk::rt::AutoDefault_less:sdk::rt::AutoDefault_greater));
        else if(++pos==len){
            const U val=rd<U>(node);
            if(!val)return locale?unhandled:miss;
            k.id=rd<I>(val);
            if(k.id>=next)return dictionary;
            // If another CRT locale is in effect the ASCII id is just evidence.
            // Do not permit speculation using that id.
            return locale?unhandled:hit;
        }else node=rd<U>(node+sdk::rt::AutoDefault_equal);
    }
    if(node)return dictionary;
    return locale?unhandled:miss;
}
inline void examine(Result& r,U base,U country) noexcept {
    if(!layout(base)){r.status=version;return;}
    const U lex=base+lexerRva, vt=rd<U>(lex);
    r.ndyn=rd<I>(lex+sdk::rt::AutoDefault_dynamicCount);
    r.next=rd<I>(lex+sdk::rt::CStaticLexer_token_count);
    r.locale=rd<I>(base+sdk::glob::AutoDefault_locale);
    const U root=rd<U>(lex+sdk::rt::AutoDefault_root);
    if(vt!=base+sdk::vt::AutoDefault_lexTable||rd<U>(vt+sizeof(U)*sdk::vt::AutoDefault_LookupSlot)!=base+sdk::fn::AutoDefault_Lookup||rd<U>(vt+sizeof(U)*sdk::vt::AutoDefault_InsertSlot)!=base+sdk::fn::AutoDefault_Insert||
       !root||rd<unsigned char>(lex+sdk::rt::AutoDefault_caseSensitive)||!rd<unsigned char>(lex+sdk::rt::AutoDefault_lexerReady)||
       r.next>0x7fffffffu||U(r.ndyn)+1+rd<I>(lex+sdk::rt::AutoDefault_staticCount)!=r.next){r.status=dictionary;return;}
    if(!country)return;
    const U pref=rd<U>(country+sdk::rt::AutoDefault_pref), personality=rd<U>(country+sdk::rt::AutoDefault_personality);
    if(!pref)return;
    const U normal=rd<U>(pref+sdk::rt::AutoDefault_prefNormal+sdk::rt::AutoDefault_strLength)?pref+sdk::rt::AutoDefault_prefNormal:(personality?personality+sdk::rt::AutoDefault_personaKey:base+prefRva);
    r.keys[0].ptr=normal;
    r.keys[1].ptr=rd<U>(pref+sdk::rt::AutoDefault_prefBase+sdk::rt::AutoDefault_strLength)?pref+sdk::rt::AutoDefault_prefBase:normal;
    r.keys[2].ptr=rd<U>(pref+sdk::rt::AutoDefault_prefPlatform+sdk::rt::AutoDefault_strLength)?pref+sdk::rt::AutoDefault_prefPlatform:normal;
    r.status=hit;
    for(auto& k:r.keys){
        k.status=probe(k,root,r.next,r.locale);
        if(k.status>r.status)r.status=k.status;
    }
    if(r.ndyn!=rd<I>(lex+sdk::rt::AutoDefault_dynamicCount)||r.next!=rd<I>(lex+sdk::rt::CStaticLexer_token_count)||rd<U>(lex+sdk::rt::AutoDefault_root)!=root)r.status=dictionary;
}
} // namespace detail
inline I count(U base) noexcept {
    __try {return detail::rd<I>(base+lexerRva+sdk::rt::AutoDefault_dynamicCount);}
    __except(1) {return unknown;}
}
inline Result inspect(U base,U country) noexcept {
    Result r{};
    __try {detail::examine(r,base,country);}
    __except(1) {r.status=fault;}
    return r;
}
} // namespace perf::default_token
