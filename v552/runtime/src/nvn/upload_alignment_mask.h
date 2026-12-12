// Exact arithmetic shortcut; source ownership and upload selection are unchanged.
#pragma once
#include <cstdint>
#include <cstdlib>
namespace nx::nvn {
inline bool upload_alignment_mask_on(){static const bool on=[](){const char* e=std::getenv("NX_UPLOAD_ALIGNMENT_MASK");return e&&e[0]=='1';}();return on;}
inline bool upload_alignment_uses_mask(uint64_t alignment){return upload_alignment_mask_on()&&alignment&&!(alignment&(alignment-1));}
// Caller supplies a nonzero alignment. Non-power-of-two alignments use the
// original division, regardless of the optional shortcut flag.
inline bool upload_offset_aligned(uint64_t offset,uint64_t alignment,bool use_mask){return use_mask?(offset&(alignment-1))==0:offset%alignment==0;}
}
