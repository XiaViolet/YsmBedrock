#include "WheelGeometry.h"
#include "UiMesh.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <stdexcept>

namespace ysm {
std::size_t uiMeshBatches(std::size_t vertices){return (vertices+uiBatchVertices-1)/uiBatchVertices;}
std::uint64_t uiShapeKey(std::span<UiPaint const> paint) {
    std::uint64_t hash=1469598103934665603ull;
    auto mix=[&](std::uint32_t n){hash^=n;hash*=1099511628211ull;};
    for(auto const& item:paint) if(!item.isAtlasItem()) {
        mix(item.color);mix(static_cast<std::uint32_t>(item.wheelSector));mix(item.line);
        for(float v:{item.rect.x,item.rect.y,item.rect.w,item.rect.h,item.radius,item.endX,item.endY}) mix(std::bit_cast<std::uint32_t>(v));
    }
    return hash;
}
std::vector<UiVertex> buildUiMesh(std::span<UiPaint const> paint) {
    std::vector<UiVertex> vertices;
    appendUiMesh(paint, vertices);
    return vertices;
}
void appendUiMesh(std::span<UiPaint const> paint, std::vector<UiVertex>& vertices) {
    vertices.reserve(vertices.size()+std::min<std::size_t>(paint.size()*18,100000));
    auto triangle=[&](UiVertex a,UiVertex b,UiVertex c){vertices.push_back(a);vertices.push_back(b);vertices.push_back(c);};
    for(auto const& item:paint) {
        auto const& r=item.rect;auto color=item.color;
        if(item.isAtlasItem()||item.isImage()||!(color>>24)||r.w<=0||r.h<=0)continue;
        if(!std::isfinite(r.x)||!std::isfinite(r.y)||!std::isfinite(r.w)||!std::isfinite(r.h)||!std::isfinite(item.radius))continue;
        float radius=std::clamp(item.radius,0.f,std::min(r.w,r.h)*.5f);
        if (item.line) {
            float dx=item.endX-r.x,dy=item.endY-r.y;
            auto length=std::hypot(dx,dy);
            if(!std::isfinite(length))continue;
            float ux=length>0?dx/length:1.f,uy=length>0?dy/length:0.f,half=r.w*.5f;
            float nx=-uy*half,ny=ux*half;
            UiVertex a{r.x+nx,r.y+ny,color},b{item.endX+nx,item.endY+ny,color},
                     c{item.endX-nx,item.endY-ny,color},d{r.x-nx,r.y-ny,color};
            triangle(a,b,c);triangle(a,c,d);
            constexpr float pi=3.141592653589793f;
            auto cap=[&](float x,float y,float sx,float sy){
                UiVertex center{x,y,color};
                UiVertex previous{x+sx*half,y+sy*half,color};
                for(int i=1;i<=4;++i){
                    float angle=-pi*i/4.f;
                    UiVertex next{x+(sx*std::cos(angle)-sy*std::sin(angle))*half,
                                  y+(sx*std::sin(angle)+sy*std::cos(angle))*half,color};
                    triangle(center,previous,next);previous=next;
                }
            };
            cap(r.x,r.y,uy,-ux);cap(item.endX,item.endY,-uy,ux);
        } else if (item.wheelSector >= 0) {

            auto sector=wheelSector(item);
            auto vertex=[&](WheelPoint p) {return UiVertex{p.x,p.y,color};};
            for(int n=0;n<wheelSteps;++n) {
                auto a=vertex(sector.inner[n]), b=vertex(sector.inner[n+1]);
                auto c=vertex(sector.outer[n+1]), d=vertex(sector.outer[n]);
                triangle(a,b,c);triangle(a,c,d);
            }
        } else if(radius<.5f) {
            UiVertex a{r.x,r.y,color},b{r.x,r.y+r.h,color},c{r.x+r.w,r.y+r.h,color},d{r.x+r.w,r.y,color};

            triangle(a,b,c);triangle(a,c,d);
        } else {
            constexpr float pi=3.141592653589793f;
            int segments=std::clamp(static_cast<int>(std::ceil(radius*.7f)),2,12);
            UiVertex center{r.x+r.w*.5f,r.y+r.h*.5f,color};
            std::array<std::array<float,2>,4> corners{{{r.x+radius,r.y+radius},{r.x+radius,r.y+r.h-radius},{r.x+r.w-radius,r.y+r.h-radius},{r.x+r.w-radius,r.y+radius}}};

            constexpr int maxSegments=12;
            std::array<UiVertex,4*(maxSegments+1)> perimeter{};
            int count=0;
            for(int corner=0;corner<4;++corner)for(int s=0;s<=segments;++s){float angle=-pi/2-corner*pi/2-static_cast<float>(s)/segments*pi/2;
                perimeter[count++]={corners[corner][0]+std::cos(angle)*radius,corners[corner][1]+std::sin(angle)*radius,color};}
            for(int i=0;i<count;++i)triangle(center,perimeter[i],perimeter[(i+1)%count]);
        }
        if(vertices.size()>uiBatchVertices*8)throw std::runtime_error("UI mesh exceeds bounded frame budget");
    }
}
}
