#include "../wheels/wheel_material_mips.hpp"
#include "../wheels/wheel_compressed_atlas.hpp"
#include <iostream>

using namespace ovrlay;
using Bytes=std::vector<std::uint8_t>;

static void check(bool condition,const char* message) {
    if (!condition) throw std::runtime_error(message);
}

int main() {
    try {
        constexpr auto color=WheelAtlasKind::AlbedoAO;
        constexpr auto material=WheelAtlasKind::NormalRoughMetal;
        const Bytes flat={91,174,217,26};
        Bytes uniform;
        for (unsigned i=0;i<4;++i) uniform.insert(uniform.end(),flat.begin(),flat.end());
        for (const auto kind:{color,material}) {
            const auto levels=wheelMaterialMips(uniform,2,2,kind);
            check(levels.size()==1 && levels[0].width==1 && levels[0].height==1,"2x2 chain dimensions");
            check(levels[0].pixels==flat,"uniform RGBA survives both filters");
            check(wheelMaterialMips(flat,1,1,kind).empty(),"1x1 has no further levels");
        }
        const Bytes checker={0,0,0,0,255,255,255,255,255,255,255,255,0,0,0,0};
        check(wheelMaterialMips(checker,2,2,color)[0].pixels==Bytes({188,188,188,128}),
              "albedo averages in linear light and AO stays linear");
        const Bytes opposing={255,128,12,30,0,127,62,90};
        check(wheelMaterialMips(opposing,2,1,material)[0].pixels==Bytes({128,128,37,60}),
              "opposite normals yield a stable forward fallback");
        const Bytes diagonal={255,128,20,30,128,255,60,90};
        const auto tangentMip=wheelMaterialMips(diagonal,2,1,WheelAtlasKind::TangentRoughMetal)[0].pixels;
        check(tangentMip[0]>=216 && tangentMip[0]<=219 && tangentMip[1]>=216 && tangentMip[1]<=219 && tangentMip[2]==40,
              "tangent XY mips retain a normalized hemisphere rather than octahedral encoding");
        const auto n=wheelMaterialMips(diagonal,2,1,material)[0].pixels;
        check(n[0]>=190 && n[0]<=193 && n[1]>=190 && n[1]<=193 && n[2]==40 && n[3]==60,
              "orthogonal directions produce a normalized diagonal");
        Bytes line;
        for (std::uint8_t ao:{0,0,255,0,0}) line.insert(line.end(),{100,100,100,ao});
        for (const bool vertical:{false,true}) {
            const auto m=wheelMaterialMips(line,vertical?1:5,vertical?5:1,color);
            check(m.size()==2 && m[0].width==(vertical?1:2) && m[0].height==(vertical?2:1),
                  "odd dimensions use D3D floor rule");
            check(m[0].pixels[3]==51 && m[0].pixels[7]==51 && m[1].pixels[3]==51,
                  "odd middle texel contributes its exact area in both axes");
        }
        const Bytes edge={128,128,128,0,128,128,128,0,128,128,128,255};
        check(wheelMaterialMips(edge,1,3,color)[0].pixels[3]==85,"odd trailing row is included");
        bool rejected=false;
        try {wheelMaterialMips(flat,2,1,color);} catch(const std::invalid_argument&) {rejected=true;}
        check(rejected,"invalid byte length is rejected");
        // AGMESH1 v8: block-compressed chains with offline mips.
        std::vector<WheelCompressedLevel> blocks;
        check(wheelCompressedLevels(7168,2816,10,26913616,blocks) && blocks.size()==10,"Artemis-sized BC7 chain is accepted");
        check(blocks[0].pitch==7168*4 && blocks[0].bytes==std::size_t(7168)*2816 && blocks[0].offset==0,
              "BC7 stores one byte per texel in 16-byte rows of blocks");
        check(blocks[1].width==3584 && blocks[1].height==1408 && blocks[1].offset==blocks[0].bytes,"levels are tightly packed");
        check(blocks[9].width==14 && blocks[9].height==5 && blocks[9].pitch==64 && blocks[9].bytes==128,
              "a level that is not block-aligned still occupies whole blocks");
        check(!wheelCompressedLevels(7168,2816,10,26913615,blocks) && !wheelCompressedLevels(7168,2816,9,26913616,blocks),
              "chain byte count must match the declared levels exactly");
        check(!wheelCompressedLevels(4098,2816,1,std::size_t(4100)*2816,blocks),"top level must be block-aligned");
        check(!wheelCompressedLevels(8196,4096,1,std::size_t(8196)*4096,blocks) && !wheelCompressedLevels(0,4,1,0,blocks),
              "extent limits are enforced");
        check(!wheelCompressedLevels(16,4,4,16*4+16+16+16,blocks) && wheelCompressedLevels(16,4,3,16*4+32+16,blocks),
              "no levels beyond the shorter axis");
        check(!wheelCompressedLevels(64,64,15,1,blocks),"mip count is bounded");
        std::cout<<"PASS: linear sRGB, scalar channels, octahedral normals, odd extents, singleton mip chains and compressed chain layout.\n";
        return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
