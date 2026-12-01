#include "../wheels/wheel_material_mips.hpp"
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
        std::cout<<"PASS: linear sRGB, scalar channels, octahedral normals, odd extents and singleton mip chains.\n";
        return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
