#include "D3D11ImagePipeline.h"
#include <QPolygonF>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <d3dcompiler.h>
#include <dxgi1_2.h>
#include <array>
#include <stdexcept>
#include <vector>
namespace dogsc {
namespace {
using Microsoft::WRL::ComPtr;
void checked(HRESULT hr, const char *operation) {
    if (FAILED(hr))
        throw std::runtime_error(QString("%1: HRESULT 0x%2")
                                     .arg(operation)
                                     .arg(quint32(hr), 8, 16, QChar('0'))
                                     .toStdString());
}
float linear(double srgb) {
    return float(srgb <= .04045 ? srgb / 12.92 : std::pow((srgb + .055) / 1.055, 2.4));
}
enum Mode { layerMode = 0, readbackMode = 2, blurX = 3, blurY = 4, repeatMode = 5,
            presentMode = 7, nv12YMode = 8, nv12UVMode = 9, beautyMode = 10,
            screenOpticsMode = 11, screenShutterMode = 12 };
struct alignas(16) Parameters {
    float canvas[4]{}, targetExtent[4]{}, rect[4]{}, source[4]{}, color[4]{}, row0[4]{}, row1[4]{},
        row2[4]{}, maskRect[4]{}, options[4]{}, maskA[4]{}, maskAInfo[4]{}, maskB[4]{},
        maskBInfo[4]{}, cut[4]{}, cutInfo[4]{}, canvasMaskRect[4]{}, flags[4]{}, grad0[4]{},
        grad1[4]{}, gradColor0[4]{}, gradColor1[4]{}, clipRect[4]{}, extra[4]{},
        beautyFaces[4][4]{}, beautyOpacities[4]{};
};
static_assert(sizeof(Parameters) % 16 == 0);
constexpr const char *program = R"HLSL(
cbuffer Settings : register(b0) {
    float4 canvas,targetExtent,rect,sourceRect,color,row0,row1,row2,maskRect,options;
    float4 maskA,maskAInfo,maskB,maskBInfo,cut,cutInfo,canvasMaskRect,flags;
    float4 grad0,grad1,gradColor0,gradColor1,clipRect,extra;
    float4 beautyFace0,beautyFace1,beautyFace2,beautyFace3,beautyOpacities;
};
Texture2D<float4> picture : register(t0);
Texture2D<float> coverage : register(t1);
Texture2D<float> atlasA : register(t2);
Texture2D<float> atlasB : register(t3);
Texture2D<float> atlasCut : register(t4);
Texture2D<float4> canvasMask : register(t5);
Texture2D<float4> mixBase : register(t6);
SamplerState filtering : register(s0);
SamplerState border : register(s1);
struct Vertex {float4 position:SV_Position;};
Vertex vs(uint id:SV_VertexID) {
    Vertex v;float2 uv=float2((id<<1)&2,id&2);
    v.position=float4(uv*float2(2,-2)+float2(-1,1),0,1);return v;
}
float boxCoverage(float2 local,float2 size,float2 fw) {
    float2 edge=min(local,size-local)/max(fw,1e-4)+.5;
    float2 c=saturate(edge);return c.x*c.y;
}
float rounded(Texture2D<float> atlas,float4 r,float4 info,float2 q,float2 fw) {
    if(info.w<.5) return 1;
    float2 local=q-r.xy;
    if(info.w>1.5) return boxCoverage(local,r.zw,fw);
    float cap=info.x;float2 size=info.yz;
    if(cap>0) {
        float2 a;float side=2*cap+2;
        a.x=local.x<cap?local.x:(local.x>=size.x-cap?local.x-(size.x-side):cap+1);
        a.y=local.y<cap?local.y:(local.y>=size.y-cap?local.y-(size.y-side):cap+1);
        return atlas.SampleLevel(border,a/side,0);
    }
    return atlas.SampleLevel(border,local/size,0);
}
float3 encode(float3 c) {
    c=saturate(c);
    return c<=.0031308?c*12.92:1.055*pow(c,1/2.4)-.055;
}
float3 decodeSRGB(float3 c) {
    c=saturate(c);
    return c<=.04045?c/12.92:pow((c+.055)/1.055,2.4);
}
float faceEllipseMask(float2 uv,float4 fr,float op) {
    if(fr.z<=1e-3 || fr.w<=1e-3 || op<=1e-3) return 0;
    float2 fd=(uv-fr.xy)/max(fr.zw,float2(1e-4,1e-4));
    float wFace=1.0-smoothstep(0.68,1.18,length(fd));
    float2 neckCenter=float2(fr.x,fr.y+fr.w*1.12);
    float2 neckRadius=max(fr.zw*float2(0.64,0.68),float2(1e-4,1e-4));
    float2 nd=(uv-neckCenter)/neckRadius;
    float wNeck=(1.0-smoothstep(0.60,1.12,length(nd)))*0.88;
    return max(wFace,wNeck)*saturate(op);
}
float hash12(float2 p) {
    float3 p3=frac(float3(p.xyx)*0.1031);
    p3+=dot(p3,p3.yzx+33.33);
    return frac((p3.x+p3.y)*p3.z);
}
float3 sampleSRGB(Texture2D<float4> tex,float2 uv,out float outAlpha) {
    float4 s=tex.SampleLevel(filtering,saturate(uv),0);
    outAlpha=s.a;
    return s.a<=1e-7?float3(0,0,0):encode(s.rgb/s.a);
}
float4 ps(Vertex v):SV_Target {
    float2 p=v.position.xy;
    float mode=options.w;
    if(mode==12) {
        float2 uv=p/canvas.xy;
        float2 uvn=uv*2.0-1.0;
        float2 flow=grad0.xy+uvn.x*grad0.zw+uvn.y*grad1.xy
            +(uvn.x*uvn.x)*grad1.zw+(uvn.y*uvn.y)*gradColor0.xy+(uvn.x*uvn.y)*gradColor0.zw;
        float cap=clamp(canvas.y/160.0,2.0,14.0);
        float2 d=flow*(0.25*cap/sqrt(cap*cap+dot(flow,flow)))/max(canvas.xy,float2(1,1));
        float4 acc=picture.SampleLevel(filtering,uv,0)*1.5;
        [unroll] for(int i=1;i<=4;++i) {
            float w=1.5-0.2*float(i);
            float2 off=d*float(i);
            acc+=picture.SampleLevel(filtering,saturate(uv+off),0)*w;
            acc+=picture.SampleLevel(filtering,saturate(uv-off),0)*w;
        }
        return acc/9.5;
    }
    if(mode==11) {
        float2 uv=p/canvas.xy;
        float unit=min(canvas.x,canvas.y);
        float aspect=canvas.x/max(canvas.y,1.0);
        float depthAmt=options.x;
        float vigAmt=options.y;
        int texKind=(int)round(options.z);
        float diagFocus=flags.x;
        float focusDir=flags.y;
        float focusAngle=flags.z;
        float texAmt=flags.w;
        float2 focusPt=grad0.xy;
        float scanAmt=grad0.z;
        float mag=max(grad0.w,1.0);
        float tSec=grad1.x;
        float colorOn=grad1.y;
        int colorLook=(int)round(grad1.z);
        float colorSat=grad1.w;
        float colorBright=gradColor0.x;
        float colorContrast=gradColor0.y;
        float colorWarmth=gradColor0.z;
        float2 sampleUV=uv;
        float alpha=1.0;
        float3 rgb=float3(0,0,0);
        if(texKind==1 && texAmt>0.001) {
            float2 centered=uv*2.0-1.0;
            float r2=dot(centered,centered);
            float curv=0.0575*texAmt;
            sampleUV=0.5+centered*(1.0+curv*r2)*0.5;
            if(any(sampleUV<0.0)||any(sampleUV>1.0)) return float4(0,0,0,1);
            rgb=sampleSRGB(picture,sampleUV,alpha);
            float pitch=max(3.2,unit/284.0)*mag;
            float scan=0.5+0.5*cos(p.y*6.2831853/pitch);
            float sweep=smoothstep(0.0,0.08,frac(uv.y-tSec*0.18))*(1.0-smoothstep(0.08,0.22,frac(uv.y-tSec*0.18)));
            float shade=1.0-scanAmt*texAmt*0.36*(1.0-scan)+sweep*0.05*texAmt;
            rgb=rgb*shade*lerp(float3(1,1,1),float3(0.95,1.03,0.96),texAmt*0.45);
        } else if(texKind==2 && texAmt>0.001) {
            float tick=floor(tSec*18.0);
            float wave=sin(uv.y*28.0+tSec*7.0)*0.0018*texAmt;
            float drift=(hash12(float2(floor(uv.y*120.0),tick))-0.5)*0.0045*texAmt;
            sampleUV=float2(uv.x+wave+drift,uv.y);
            rgb=sampleSRGB(picture,sampleUV,alpha);
            float ca;
            float3 cLag=sampleSRGB(picture,sampleUV+float2(0.0045*texAmt,0.0),ca);
            float luma=dot(rgb,float3(0.299,0.587,0.114));
            float lumaLag=dot(cLag,float3(0.299,0.587,0.114));
            float3 chroma=cLag-lumaLag;
            rgb=lerp(rgb,luma+chroma*0.78,texAmt*0.85);
            float snow=(hash12(floor(p*0.5)+tick*13.7)-0.5)*0.11*texAmt;
            rgb=lerp(rgb,float3(luma,luma,luma),0.12*texAmt)*float3(0.97,0.99,1.03)+snow;
        } else if(texKind==3 && texAmt>0.001) {
            float2 delta=uv-focusPt;
            float2 scaled=float2(delta.x*aspect,delta.y);
            float rad=length(scaled)/0.72;
            float bulge=max(0.0,1.0-rad*rad);
            sampleUV=uv-delta*(0.58*texAmt*bulge*bulge);
            rgb=sampleSRGB(picture,sampleUV,alpha);
        } else if(texKind==4 && texAmt>0.001) {
            rgb=sampleSRGB(picture,uv,alpha);
            float luma=dot(rgb,float3(0.299,0.587,0.114));
            float3 stock=lerp(float3(luma,luma,luma),rgb,0.84)*float3(1.02,0.96,0.84)+float3(0.018,0.022,0.029)*(1.0-luma);
            float tick=floor(tSec*24.0);
            float cell=max(unit/810.0,1.0);
            float grain=(hash12(floor(p/cell)+tick*19.3)-0.5)*0.10*texAmt*(0.55+0.45*(1.0-abs(luma-0.5)*2.0));
            rgb=lerp(rgb,stock,texAmt)+grain;
        } else if(texKind==5 && texAmt>0.001) {
            rgb=sampleSRGB(picture,uv,alpha);
            float2 dF=float2((uv.x-focusPt.x)*aspect,uv.y-focusPt.y);
            float edge=smoothstep(0.13,0.53,length(dF));
            float pitch=max(6.0,unit/155.0)*mag;
            float2 cell=frac(p/pitch);
            float sub=cell.x*3.0;
            float3 emit=float3(smoothstep(0.0,0.2,1.0-abs(sub-0.5)),smoothstep(0.0,0.2,1.0-abs(sub-1.5)),smoothstep(0.0,0.2,1.0-abs(sub-2.5)));
            float rowGap=0.72+0.28*smoothstep(0.0,0.18,cell.y)*(1.0-smoothstep(0.82,1.0,cell.y));
            rgb=lerp(rgb,rgb*(0.58+0.78*emit)*rowGap,edge*texAmt*0.75);
        } else if(texKind==6 && texAmt>0.001) {
            float2 dF=float2((uv.x-focusPt.x)*aspect,uv.y-focusPt.y);
            float2 centered=uv*2.0-1.0;
            float edge=smoothstep(0.55,1.32,length(centered))*smoothstep(0.17,0.44,length(dF));
            float2 dir=normalize(uv-focusPt+float2(1e-5,1e-5));
            float shift=0.014*texAmt*edge;
            float ar,ab;
            float3 rS=sampleSRGB(picture,uv+dir*shift,ar);
            float3 gS=sampleSRGB(picture,uv,alpha);
            float3 bS=sampleSRGB(picture,uv-dir*shift,ab);
            rgb=float3(rS.r,gS.g,bS.b);
        } else {
            rgb=sampleSRGB(picture,uv,alpha);
        }
        if(alpha<=1e-7) return 0;
        if(depthAmt>0.001) {
            float ba;
            float3 blurRGB=sampleSRGB(mixBase,sampleUV,ba);
            float2 dF=float2((uv.x-focusPt.x)*aspect,uv.y-focusPt.y);
            float dofMask=0.0;
            if(diagFocus>0.5) {
                float2 nrm=float2(-sin(focusAngle),cos(focusAngle));
                float sd=dot(dF,nrm)-focusDir*0.25;
                dofMask=smoothstep(0.14,0.52,abs(sd))*depthAmt;
            } else {
                dofMask=smoothstep(0.18,0.62,length(dF))*depthAmt;
            }
            rgb=lerp(rgb,blurRGB,saturate(dofMask));
        }
        if(colorOn>0.5) {
            float effSat=colorSat;
            float effCon=colorContrast;
            if(colorLook==1) { effSat=colorSat*1.25; effCon=colorContrast*1.08; }
            else if(colorLook==2) { effSat=0.0; effCon=colorContrast*1.18; }
            rgb=rgb+colorBright;
            rgb=rgb*float3(1.0+colorWarmth*0.12,1.0+colorWarmth*0.02,1.0-colorWarmth*0.12);
            rgb=(rgb-0.5)*effCon+0.5;
            float luma=dot(rgb,float3(0.2126,0.7152,0.0722));
            rgb=lerp(float3(luma,luma,luma),rgb,effSat);
        }
        if(vigAmt>0.001) {
            float2 vc=(uv-0.5)*float2(1.0,canvas.y/max(canvas.x,1.0))*2.0;
            float vMask=smoothstep(0.45,1.35,length(vc));
            rgb*=(1.0-vMask*vigAmt*0.78);
        }
        return float4(decodeSRGB(saturate(rgb))*alpha,alpha);
    }
    if(mode==10) {
        float2 uv=p/canvas.xy;
        float4 srcVal=picture.SampleLevel(filtering,uv,0);
        if(srcVal.a<=1e-7) return 0;
        float regionMask=1.0;
        int faceCount=(int)round(options.z);
        if(faceCount>0) {
            regionMask=0.0;
            if(faceCount>0) regionMask=max(regionMask,faceEllipseMask(uv,beautyFace0,beautyOpacities.x));
            if(faceCount>1) regionMask=max(regionMask,faceEllipseMask(uv,beautyFace1,beautyOpacities.y));
            if(faceCount>2) regionMask=max(regionMask,faceEllipseMask(uv,beautyFace2,beautyOpacities.z));
            if(faceCount>3) regionMask=max(regionMask,faceEllipseMask(uv,beautyFace3,beautyOpacities.w));
            if(regionMask<=0.001) return srcVal;
        }
        float3 pSrc=encode(srcVal.rgb/srcVal.a);
        float cb=0.5-0.168736*pSrc.r-0.331264*pSrc.g+0.5*pSrc.b;
        float cr=0.5+0.5*pSrc.r-0.418688*pSrc.g-0.081312*pSrc.b;
        float luma=0.299*pSrc.r+0.587*pSrc.g+0.114*pSrc.b;
        float cbMask=smoothstep(0.22,0.30,cb)*(1.0-smoothstep(0.54,0.62,cb));
        float crMask=smoothstep(0.47,0.525,cr)*(1.0-smoothstep(0.78,0.87,cr));
        float darkProtect=smoothstep(0.055,0.19,luma);
        float skinMask=saturate(regionMask*cbMask*crMask*darkProtect);
        if(skinMask<=0.001) return srcVal;
        float smoothing=options.x;
        float whitening=options.y;
        float3 pOut=pSrc;
        if(smoothing>0.0) {
            float4 blurVal=mixBase.SampleLevel(filtering,uv,0);
            float3 pBlur=blurVal.a<=1e-7?pSrc:encode(blurVal.rgb/blurVal.a);
            float delta=length(pSrc-pBlur);
            float edge=smoothstep(0.055,0.165,delta);
            float blend=clamp(smoothing*0.88,0.0,0.88)*(1.0-edge*0.92);
            pOut=lerp(pSrc,pBlur,blend);
        }
        if(whitening>0.0) {
            float lumaOut=0.299*pOut.r+0.587*pOut.g+0.114*pOut.b;
            float shadowGuard=smoothstep(0.05,0.28,lumaOut);
            float lift=whitening*0.175*shadowGuard;
            float3 gain=float3(1.03,1.005,1.055);
            pOut=pOut+lift*(float3(1.0,1.0,1.0)-pOut)*gain;
        }
        float3 finalSRGB=lerp(pSrc,saturate(pOut),skinMask);
        return float4(decodeSRGB(finalSRGB)*srcVal.a,srcVal.a);
    }
    if(mode==2 || mode==7) {
        float4 value=picture.SampleLevel(filtering,p/canvas.xy,0);
        if(value.a<=1e-7) return 0;
        if(mode==2) return float4(value.rgb/value.a,value.a);
        return float4(encode(value.rgb/value.a)*value.a,value.a);
    }
    if(mode==8) {
        int2 lim=max(int2(sourceRect.xy)-1,int2(0,0));
        int2 sp=clamp(int2(floor(p)),int2(0,0),lim);
        float4 value=picture.Load(int3(sp,0));
        float3 rgb=value.a<=1e-7?0:encode(value.rgb/value.a)*value.a;
        float y=((47.0*rgb.r+157.0*rgb.g+16.0*rgb.b)*(255.0/256.0)+16.0)/255.0;
        return float4(saturate(y),0,0,1);
    }
    if(mode==9) {
        int2 base=int2(floor(p))*2;
        int2 lim=max(int2(sourceRect.xy)-1,int2(0,0));
        float3 sum=0;
        [unroll] for(int dy=0;dy<2;++dy) {
            [unroll] for(int dx=0;dx<2;++dx) {
                int2 sp=clamp(base+int2(dx,dy),int2(0,0),lim);
                float4 v=picture.Load(int3(sp,0));
                sum+=v.a<=1e-7?0:encode(v.rgb/v.a)*v.a;
            }
        }
        float3 rgb=sum*0.25;
        float u=clamp(((-26.0*rgb.r-86.0*rgb.g+112.0*rgb.b)*(255.0/256.0)+128.0)/255.0,16.0/255.0,240.0/255.0);
        float v=clamp(((112.0*rgb.r-102.0*rgb.g-10.0*rgb.b)*(255.0/256.0)+128.0)/255.0,16.0/255.0,240.0/255.0);
        return float4(u,v,0,1);
    }
    if(mode==5) {
        float2 uv=frac((p-rect.xy)/rect.zw);
        float4 value=picture.SampleLevel(filtering,uv,0);
        if(options.x<.5) value.rgb*=value.a;
        return value;
    }
    if(mode==3 || mode==4) {
        float2 uv=p/canvas.xy;
        float2 stepUV=(mode==3?float2(1,0):float2(0,1))/canvas.xy;
        float sigma=options.x;int radius=(int)ceil(sigma*3);
        float4 result=0;float weightSum=0;
        [loop] for(int i=-radius;i<=radius;++i) {
            float weight=exp(-float(i*i)/(2*sigma*sigma));
            float2 at=uv+stepUV*i;
            result+=(extra.y>.5?picture.SampleLevel(border,at,0):picture.SampleLevel(filtering,at,0))*weight;
            weightSum+=weight;
        }
        return result/weightSum;
    }
    float2 c=targetExtent.xy+p*targetExtent.zw/canvas.xy;
    float3 input=float3(c,1);
    float divisor=dot(row2.xyz,input);
    float2 q=float2(dot(row0.xyz,input),dot(row1.xyz,input))/divisor;
    float2 fw=fwidth(q);
    if(abs(divisor)<1e-8) return 0;
    float k=1;
    if(clipRect.z>0) k*=all(q>=clipRect.xy)&&all(q<=clipRect.xy+clipRect.zw)?1:0;
    k*=rounded(atlasA,maskA,maskAInfo,q,fw);
    k*=rounded(atlasB,maskB,maskBInfo,q,fw);
    if(cutInfo.w>.5) k*=1-rounded(atlasCut,cut,cutInfo,q,fw);
    if(flags.x>.5) {
        float m=canvasMask.SampleLevel(border,(c-canvasMaskRect.xy)/canvasMaskRect.zw,0).a;
        k*=flags.x>1.5?1-m:m;
    }
    if(options.y>0) {
        float2 maskUV=(q-maskRect.xy)/maskRect.zw;
        k*=any(maskUV<0)||any(maskUV>1)?0:coverage.SampleLevel(filtering,maskUV,0);
    }
    float4 value;
    float kind=flags.w;
    if(kind>.5) {
        float t;
        if(kind<1.5) {
            float2 axis=grad0.zw-grad0.xy;
            t=dot(q-grad0.xy,axis)/max(dot(axis,axis),1e-8);
        } else if(kind<2.5) {
            t=(distance(q,grad0.xy)-grad1.x)/max(grad1.y-grad1.x,1e-6);
        } else if(kind<3.5) {
            float d=distance(q,grad0.xy)/max(grad1.x,1e-6);
            t=1-exp(-4.5*d*d);
        } else {
            t=(abs(dot(q-grad0.xy,grad0.zw))-grad1.x)/max(grad1.y,1e-6);
        }
        value=lerp(gradColor0,gradColor1,saturate(t))*color.a;
    } else {
        float2 unit=(q-rect.xy)/rect.zw;
        bool inside=all(unit>=0)&&all(unit<=1);
        if(!inside && flags.z<.5 && flags.y<.5) value=0; else {
        if(options.w==1) {
            value=float4(color.rgb*color.a,color.a);
        } else {
            if(options.z>0) unit.x=1-unit.x;
            float2 uv=sourceRect.xy+saturate(unit)*sourceRect.zw;
            if(flags.y>.5) {
                float w,h;picture.GetDimensions(w,h);
                float2 half=.5/float2(w,h);
                uv=clamp(uv,sourceRect.xy+half,sourceRect.xy+sourceRect.zw-half);
            }
            value=picture.SampleLevel(filtering,uv,0);
            if(options.x>1.5) value.a=1;
            else if(options.x<.5) value.rgb*=value.a;
            value*=color.a;
        }
        }
    }
    if(extra.z>.5) {
        if(extra.x>0) value=float4(value.rgb*(1-extra.x),extra.x+value.a*(1-extra.x));
        float4 base=mixBase.SampleLevel(filtering,p/canvas.xy,0);
        return lerp(base,value,saturate(k*extra.w));
    }
    return value*k;
}
)HLSL";
ComPtr<ID3DBlob> compile(const char *entry, const char *profile) {
    ComPtr<ID3DBlob> blob, error;
    const auto hr = D3DCompile(
        program, std::strlen(program), "DogSC shared image pipeline", nullptr, nullptr, entry,
        profile, D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &blob, &error);
    if (FAILED(hr) && error)
        throw std::runtime_error(static_cast<const char *>(error->GetBufferPointer()));
    checked(hr, "D3DCompile");
    return blob;
}
void rect(float *out, CompositionRect r) {
    out[0] = float(r.x);
    out[1] = float(r.y);
    out[2] = float(r.width);
    out[3] = float(r.height);
}
void linearColor(float *out, const QColor &c, double alphaScale = 1) {
    const float a = float(c.alphaF() * alphaScale);
    out[0] = linear(c.redF()) * a;
    out[1] = linear(c.greenF()) * a;
    out[2] = linear(c.blueF()) * a;
    out[3] = a;
}
Parameters params(const GpuImage &target) {
    Parameters p;
    p.canvas[0] = float(target.size.width());
    p.canvas[1] = float(target.size.height());
    rect(p.targetExtent, target.area());
    p.row0[0] = 1;
    p.row1[1] = 1;
    p.row2[2] = 1;
    p.color[3] = 1;
    return p;
}
Parameters params(QSize size) {
    GpuImage target;
    target.size = size;
    return params(target);
}
void mask(float *rectOut, float *info, const GpuMask &m) {
    rect(rectOut, m.rect);
    if (m.atlas.view) {
        info[0] = float(m.cap);
        info[1] = float(m.width);
        info[2] = float(m.height);
        info[3] = 1;
    } else {
        info[3] = 2;
    }
}
} // namespace
struct D3D11ImagePipeline::Impl {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11Buffer> constants;
    ComPtr<ID3D11SamplerState> sampler, repeatSampler, borderSampler;
    ComPtr<ID3D11BlendState> blend, replace;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11DepthStencilState> depth;
    struct Pooled {
        GpuImage image;
        DXGI_FORMAT format;
        bool inUse = false;
        quint64 lastUsedFrame = 0;
    };
    quint64 frameGeneration = 0;
    std::vector<Pooled> pool;
    GpuImage surface(QSize size, DXGI_FORMAT format = DXGI_FORMAT_R16G16B16A16_FLOAT) {
        if (size.width() < 1 || size.height() < 1 || size.width() > 16384 || size.height() > 16384)
            throw std::invalid_argument("Invalid GPU canvas size");
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = UINT(size.width());
        desc.Height = UINT(size.height());
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = format;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        GpuImage image;
        image.size = size;
        image.premultiplied = true;
        checked(device->CreateTexture2D(&desc, nullptr, &image.texture), "CreateTexture2D");
        D3D11_SHADER_RESOURCE_VIEW_DESC view{};
        view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        view.Texture2D.MipLevels = 1;
        view.Format =
            format == DXGI_FORMAT_R8G8B8A8_TYPELESS ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : format;
        checked(device->CreateShaderResourceView(image.texture.Get(), &view, &image.view),
                "CreateShaderResourceView");
        D3D11_RENDER_TARGET_VIEW_DESC rtv{};
        rtv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        rtv.Format = view.Format;
        checked(device->CreateRenderTargetView(image.texture.Get(), &rtv, &image.target),
                "CreateRenderTargetView");
        return image;
    }
    GpuImage pooled(QSize size, CompositionRect extent) {
        GpuImage result;
        for (auto &entry : pool)
            if (!entry.inUse && entry.image.size == size) {
                entry.inUse = true;
                entry.lastUsedFrame = frameGeneration;
                result = entry.image;
                break;
            }
        if (!result.view) {
            result = surface(size);
            pool.push_back({result, DXGI_FORMAT_R16G16B16A16_FLOAT, true, frameGeneration});
        }
        const float clear[4]{};
        context->ClearRenderTargetView(result.target.Get(), clear);
        result.extent = extent;
        return result;
    }
    void draw(const GpuImage &target, const Parameters &p, ID3D11ShaderResourceView *image,
              ID3D11ShaderResourceView *mask, bool blending = true, bool repeats = false,
              std::array<ID3D11ShaderResourceView *, 5> extras = {}) {
        ComPtr<ID3D11RenderTargetView> ownView;
        ID3D11RenderTargetView *rtv = target.target.Get();
        if (!rtv) {
            D3D11_RENDER_TARGET_VIEW_DESC desc{};
            desc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
            D3D11_TEXTURE2D_DESC texture;
            target.texture->GetDesc(&texture);
            desc.Format = texture.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS
                              ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB
                              : texture.Format;
            checked(device->CreateRenderTargetView(target.texture.Get(), &desc, &ownView),
                    "CreateRenderTargetView");
            rtv = ownView.Get();
        }
        ID3D11ShaderResourceView *empty[7]{};
        context->PSSetShaderResources(0, 7, empty);
        context->OMSetRenderTargets(1, &rtv, nullptr);
        context->OMSetBlendState(blending ? blend.Get() : replace.Get(), nullptr, 0xffffffff);
        context->OMSetDepthStencilState(depth.Get(), 0);
        context->RSSetState(raster.Get());
        const D3D11_VIEWPORT viewport{0, 0, float(target.size.width()), float(target.size.height()),
                                      0, 1};
        context->RSSetViewports(1, &viewport);
        context->IASetInputLayout(nullptr);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(vs.Get(), nullptr, 0);
        context->PSSetShader(ps.Get(), nullptr, 0);
        context->GSSetShader(nullptr, nullptr, 0);
        context->HSSetShader(nullptr, nullptr, 0);
        context->DSSetShader(nullptr, nullptr, 0);
        context->UpdateSubresource(constants.Get(), 0, nullptr, &p, 0, 0);
        auto buffer = constants.Get();
        context->PSSetConstantBuffers(0, 1, &buffer);
        ID3D11SamplerState *samplers[2]{repeats ? repeatSampler.Get() : sampler.Get(),
                                        borderSampler.Get()};
        context->PSSetSamplers(0, 2, samplers);
        ID3D11ShaderResourceView *views[7]{image,     mask,      extras[0], extras[1],
                                           extras[2], extras[3], extras[4]};
        context->PSSetShaderResources(0, 7, views);
        context->Draw(3, 0);
        context->PSSetShaderResources(0, 7, empty);
        context->OMSetRenderTargets(0, nullptr, nullptr);
    }
    GpuImage upload(const QImage &input, bool isCoverage, bool raw = false) {
        if (input.isNull())
            return {};
        const auto image =
            raw ? (input.format() == QImage::Format_Alpha8 ||
                           input.format() == QImage::Format_Grayscale8
                       ? input
                       : input.convertToFormat(QImage::Format_Grayscale8))
                : input.convertToFormat(isCoverage ? QImage::Format_Grayscale8
                                                   : QImage::Format_RGBA8888);
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = UINT(image.width());
        desc.Height = UINT(image.height());
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = isCoverage ? DXGI_FORMAT_R8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data{image.constBits(), UINT(image.bytesPerLine()), 0};
        GpuImage output;
        output.size = image.size();
        checked(device->CreateTexture2D(&desc, &data, &output.texture), "UploadTexture");
        checked(device->CreateShaderResourceView(output.texture.Get(), nullptr, &output.view),
                "UploadView");
        return output;
    }
    // Reused DYNAMIC textures for non-stalling per-frame BGRA/RGBA uploads (MAP_WRITE_DISCARD).
    struct UploadSlot {
        GpuImage image;
        DXGI_FORMAT format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        bool inUse = false;
    };
    std::vector<UploadSlot> uploads;
    // Reused DEFAULT textures (B8G8R8A8_UNORM_SRGB or R16G16B16A16_FLOAT) for GPU-to-GPU CopyResource.
    struct SharedCopySlot {
        GpuImage image;
        DXGI_FORMAT format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        bool inUse = false;
        quint64 surfaceId = 0;
        quint64 frameSerial = 0;
        quint64 lastUsedFrame = 0;
    };
    std::vector<SharedCopySlot> sharedCopies;
    // Bounded cache of OpenSharedResource handles keyed by producer surfaceId.
    struct OpenedSharedSlot {
        quint64 surfaceId = 0;
        void *sharedHandle = nullptr;
        QSize size;
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<IDXGIKeyedMutex> keyedMutex;
        std::shared_ptr<void> owner;
        quint64 lastUsedFrame = 0;
    };
    std::vector<OpenedSharedSlot> sharedImports;
    quint64 adapterLuid = 0;
    // Cached readback & GPU NV12 targets/staging textures (avoid per-frame CreateTexture2D).
    GpuImage rgbaReadbackRt;
    ComPtr<ID3D11Texture2D> rgbaReadbackStaging;
    QSize rgbaReadbackSize;
    GpuImage nv12YRt, nv12UVRt;
    ComPtr<ID3D11Texture2D> nv12YStaging, nv12UVStaging;
    QSize nv12Size;

    GpuImage frameUpload(const QImage &input, bool &opaqueRgb) {
        opaqueRgb = false;
        QImage image = input;
        DXGI_FORMAT fmt = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        switch (input.format()) {
        case QImage::Format_RGB32:
            fmt = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
            opaqueRgb = true;
            break;
        case QImage::Format_ARGB32:
        case QImage::Format_ARGB32_Premultiplied:
            fmt = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
            break;
        case QImage::Format_RGBA8888:
        case QImage::Format_RGBA8888_Premultiplied:
            fmt = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
            break;
        default:
            image = input.convertToFormat(QImage::Format_RGBA8888);
            fmt = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
            break;
        }
        GpuImage straight;
        for (auto &slot : uploads)
            if (!slot.inUse && slot.image.size == image.size() && slot.format == fmt) {
                slot.inUse = true;
                straight = slot.image;
                break;
            }
        if (!straight.view) {
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = UINT(image.width());
            desc.Height = UINT(image.height());
            desc.MipLevels = 1;
            desc.ArraySize = 1;
            desc.Format = fmt;
            desc.SampleDesc.Count = 1;
            desc.Usage = D3D11_USAGE_DYNAMIC;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            straight.size = image.size();
            checked(device->CreateTexture2D(&desc, nullptr, &straight.texture), "FrameTexture");
            checked(device->CreateShaderResourceView(straight.texture.Get(), nullptr,
                                                     &straight.view),
                    "FrameView");
            uploads.push_back({straight, fmt, true});
        }
        D3D11_MAPPED_SUBRESOURCE mapped{};
        checked(context->Map(straight.texture.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped),
                "MapFrameTexture");
        const size_t rowBytes = size_t(image.width()) * 4;
        const uchar *srcBase = image.constBits();
        uchar *dstBase = static_cast<uchar *>(mapped.pData);
        const qsizetype srcPitch = image.bytesPerLine();
        if (srcPitch > 0 && UINT(srcPitch) == mapped.RowPitch && size_t(srcPitch) == rowBytes) {
            std::memcpy(dstBase, srcBase, rowBytes * size_t(image.height()));
        } else {
            for (int y = 0; y < image.height(); ++y)
                std::memcpy(dstBase + size_t(y) * mapped.RowPitch,
                            srcBase + qsizetype(y) * srcPitch, rowBytes);
        }
        context->Unmap(straight.texture.Get(), 0);
        straight.premultiplied = image.format() == QImage::Format_RGBA8888_Premultiplied ||
                                 image.format() == QImage::Format_ARGB32_Premultiplied;
        return straight;
    }
};
D3D11ImagePipeline::D3D11ImagePipeline(ID3D11Device *external) : d(std::make_unique<Impl>()) {
    if (external) {
        d->device = external;
        external->GetImmediateContext(&d->context);
    } else {
        static constexpr D3D_FEATURE_LEVEL levels[] = {
            D3D_FEATURE_LEVEL_11_1,
            D3D_FEATURE_LEVEL_11_0,
        };
        HRESULT hr = E_FAIL;
        // Prefer the highest-VRAM real hardware GPU (NVIDIA / AMD / Intel) and skip
        // Microsoft Basic Render Driver / software adapters on hybrid & multi-GPU PCs.
        ComPtr<IDXGIFactory1> factory;
        if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) && factory) {
            struct Candidate {
                ComPtr<IDXGIAdapter1> adapter;
                bool knownVendor = false;
                SIZE_T vram = 0;
            };
            std::vector<Candidate> candidates;
            for (UINT i = 0;; ++i) {
                ComPtr<IDXGIAdapter1> adapter;
                if (factory->EnumAdapters1(i, &adapter) == DXGI_ERROR_NOT_FOUND)
                    break;
                DXGI_ADAPTER_DESC1 desc{};
                if (FAILED(adapter->GetDesc1(&desc)))
                    continue;
                if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) ||
                    (desc.VendorId == 0x1414 && desc.DeviceId == 0x008C))
                    continue;
                const bool known = desc.VendorId == 0x10DE || desc.VendorId == 0x1002 ||
                                   desc.VendorId == 0x8086;
                candidates.push_back({std::move(adapter), known, desc.DedicatedVideoMemory});
            }
            std::stable_sort(candidates.begin(), candidates.end(),
                             [](const Candidate &a, const Candidate &b) {
                                 if (a.knownVendor != b.knownVendor)
                                     return a.knownVendor;
                                 return a.vram > b.vram;
                             });
            for (const auto &c : candidates) {
                hr = D3D11CreateDevice(c.adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                                       D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels,
                                       UINT(std::size(levels)), D3D11_SDK_VERSION, &d->device,
                                       nullptr, &d->context);
                if (SUCCEEDED(hr))
                    break;
            }
        }
        if (FAILED(hr))
            hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                   D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels,
                                   UINT(std::size(levels)), D3D11_SDK_VERSION, &d->device, nullptr,
                                   &d->context);
        if (FAILED(hr))
            hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                                   D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels,
                                   UINT(std::size(levels)), D3D11_SDK_VERSION, &d->device, nullptr,
                                   &d->context);
        checked(hr, "D3D11CreateDevice");
    }
    if (d->device) {
        ComPtr<IDXGIDevice> dxgiDev;
        if (SUCCEEDED(d->device.As(&dxgiDev)) && dxgiDev) {
            ComPtr<IDXGIAdapter> adapter;
            if (SUCCEEDED(dxgiDev->GetAdapter(&adapter)) && adapter) {
                DXGI_ADAPTER_DESC desc{};
                if (SUCCEEDED(adapter->GetDesc(&desc))) {
                    d->adapterLuid =
                        (quint64(static_cast<quint32>(desc.AdapterLuid.HighPart)) << 32) |
                        quint64(static_cast<quint32>(desc.AdapterLuid.LowPart));
                }
            }
        }
    }
    const auto vs = compile("vs", "vs_5_0"), ps = compile("ps", "ps_5_0");
    checked(
        d->device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &d->vs),
        "CreateVertexShader");
    checked(
        d->device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &d->ps),
        "CreatePixelShader");
    D3D11_BUFFER_DESC buffer{};
    buffer.ByteWidth = sizeof(Parameters);
    buffer.Usage = D3D11_USAGE_DEFAULT;
    buffer.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    checked(d->device->CreateBuffer(&buffer, nullptr, &d->constants), "CreateBuffer");
    D3D11_SAMPLER_DESC sampling{};
    sampling.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampling.AddressU = sampling.AddressV = sampling.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampling.MaxLOD = D3D11_FLOAT32_MAX;
    checked(d->device->CreateSamplerState(&sampling, &d->sampler), "CreateSamplerState");
    sampling.AddressU = sampling.AddressV = sampling.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    checked(d->device->CreateSamplerState(&sampling, &d->repeatSampler),
            "CreateRepeatSamplerState");
    sampling.AddressU = sampling.AddressV = sampling.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
    std::fill(std::begin(sampling.BorderColor), std::end(sampling.BorderColor), 0.0f);
    checked(d->device->CreateSamplerState(&sampling, &d->borderSampler),
            "CreateBorderSamplerState");
    D3D11_BLEND_DESC blending{};
    auto &rt = blending.RenderTarget[0];
    rt.BlendEnable = TRUE;
    rt.SrcBlend = D3D11_BLEND_ONE;
    rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    rt.BlendOp = D3D11_BLEND_OP_ADD;
    rt.SrcBlendAlpha = D3D11_BLEND_ONE;
    rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    checked(d->device->CreateBlendState(&blending, &d->blend), "CreateBlendState");
    rt.BlendEnable = FALSE;
    checked(d->device->CreateBlendState(&blending, &d->replace), "CreateReplaceState");
    D3D11_RASTERIZER_DESC raster{};
    raster.FillMode = D3D11_FILL_SOLID;
    raster.CullMode = D3D11_CULL_NONE;
    raster.DepthClipEnable = TRUE;
    checked(d->device->CreateRasterizerState(&raster, &d->raster), "CreateRasterizerState");
    D3D11_DEPTH_STENCIL_DESC depth{};
    depth.DepthEnable = FALSE;
    checked(d->device->CreateDepthStencilState(&depth, &d->depth), "CreateDepthState");
}
D3D11ImagePipeline::~D3D11ImagePipeline() = default;
ID3D11Device *D3D11ImagePipeline::device() const {
    return d->device.Get();
}
ID3D11DeviceContext *D3D11ImagePipeline::context() const {
    return d->context.Get();
}
quint64 D3D11ImagePipeline::adapterLuid() const {
    return d->adapterLuid;
}
GpuImage D3D11ImagePipeline::upload(const QImage &image) {
    const auto straight = d->upload(image, false);
    if (!straight.view)
        return {};
    // Decode sRGB and premultiply at native pixel centers before any scaled
    // sampling. Filtering straight RGBA first darkens translucent sprite edges.
    auto target = d->surface(straight.size);
    auto p = params(target);
    rect(p.rect, {0, 0, double(straight.size.width()), double(straight.size.height())});
    rect(p.source, {0, 0, 1, 1});
    d->draw(target, p, straight.view.Get(), nullptr, false);
    return target;
}
GpuImage D3D11ImagePipeline::uploadCoverage(const QImage &image) {
    return d->upload(image, true);
}
GpuImage D3D11ImagePipeline::uploadMask(const QImage &image) {
    return d->upload(image, true, true);
}
GpuImage D3D11ImagePipeline::transparent(QSize size) {
    auto image = d->surface(size);
    const float clear[4]{};
    d->context->ClearRenderTargetView(image.target.Get(), clear);
    return image;
}
GpuImage D3D11ImagePipeline::composite(QSize size, const QVector<GpuLayer> &layers,
                                       QColor background) {
    auto base = transparent(size);
    GpuLayer fill;
    fill.destination = {0, 0, double(size.width()), double(size.height())};
    fill.color = background;
    QVector<GpuLayer> all{fill};
    all += layers;
    return composite(base, all);
}
GpuImage D3D11ImagePipeline::composite(const GpuImage &base, const QVector<GpuLayer> &layers) {
    if (!base.texture || !base.premultiplied)
        throw std::invalid_argument("Composite requires a linear premultiplied GPU target");
    auto target = d->surface(base.size);
    target.extent = base.extent;
    d->context->CopyResource(target.texture.Get(), base.texture.Get());
    for (const auto &layer : layers)
        draw(target, layer);
    return target;
}
static Parameters layerParameters(const GpuImage &target, const GpuLayer &layer,
                                   std::array<ID3D11ShaderResourceView *, 5> &extras) {
    auto p = params(target);
    rect(p.rect, layer.destination);
    rect(p.source, layer.normalizedSource);
    const auto &t = layer.canvasToLayer;
    p.row0[0] = float(t.m11());
    p.row0[1] = float(t.m21());
    p.row0[2] = float(t.dx());
    p.row1[0] = float(t.m12());
    p.row1[1] = float(t.m22());
    p.row1[2] = float(t.dy());
    p.row2[0] = float(t.m13());
    p.row2[1] = float(t.m23());
    p.row2[2] = float(t.m33());
    p.color[0] = linear(layer.color.redF());
    p.color[1] = linear(layer.color.greenF());
    p.color[2] = linear(layer.color.blueF());
    p.color[3] = float(layer.color.alphaF() * std::clamp(layer.opacity, 0.0, 1.0));
    if (!layer.image.view)
        p.options[3] = 1;
    p.options[0] = layer.image.premultiplied ? 1.0f : 0.0f;
    if (layer.coverage.view && layer.coverageRect.width > 0 && layer.coverageRect.height > 0) {
        p.options[1] = 1;
        rect(p.maskRect, layer.coverageRect);
    }
    p.options[2] = layer.mirrored ? 1.0f : 0.0f;
    extras = {};
    if (layer.mask) {
        mask(p.maskA, p.maskAInfo, *layer.mask);
        extras[0] = layer.mask->atlas.view.Get();
    }
    if (layer.mask2) {
        mask(p.maskB, p.maskBInfo, *layer.mask2);
        extras[1] = layer.mask2->atlas.view.Get();
    }
    if (layer.cutout) {
        mask(p.cut, p.cutInfo, *layer.cutout);
        extras[2] = layer.cutout->atlas.view.Get();
    }
    if (layer.canvasMask.view) {
        p.flags[0] = layer.invertCanvasMask ? 2.0f : 1.0f;
        rect(p.canvasMaskRect, layer.canvasMask.area());
        extras[3] = layer.canvasMask.view.Get();
    }
    p.flags[1] = layer.clampsSource ? 1.0f : 0.0f;
    p.flags[2] = layer.unbounded ? 1.0f : 0.0f;
    if (const auto &g = layer.gradient) {
        p.flags[3] = float(int(g->kind) + 1);
        p.grad0[0] = float(g->start.x());
        p.grad0[1] = float(g->start.y());
        p.grad0[2] = float(g->end.x());
        p.grad0[3] = float(g->end.y());
        p.grad1[0] = float(g->radius0);
        p.grad1[1] = float(g->radius1);
        linearColor(p.gradColor0, g->color0);
        linearColor(p.gradColor1, g->color1);
        p.color[3] = float(std::clamp(layer.opacity, 0.0, 1.0));
    }
    if (layer.clip)
        rect(p.clipRect, *layer.clip);
    p.extra[0] = float(std::clamp(layer.dimming, 0.0, 1.0));
    return p;
}
void D3D11ImagePipeline::draw(GpuImage &target, const GpuLayer &layer, Blend blendMode) {
    if (!target.texture || !target.premultiplied)
        throw std::invalid_argument("Drawing requires a linear premultiplied GPU target");
    const bool fills = layer.unbounded || layer.gradient;
    if ((!fills && (layer.destination.width <= 0 || layer.destination.height <= 0)) ||
        !std::isfinite(layer.opacity) || layer.opacity <= 0)
        return;
    std::array<ID3D11ShaderResourceView *, 5> extras;
    const auto p = layerParameters(target, layer, extras);
    d->draw(target, p, layer.image.view.Get(), layer.coverage.view.Get(),
            blendMode == Blend::over, false, extras);
}
GpuImage D3D11ImagePipeline::mix(const GpuImage &base, const GpuLayer &layer) {
    if (!base.texture || !base.premultiplied)
        throw std::invalid_argument("Mix requires a linear premultiplied base");
    auto target = d->pooled(base.size, base.extent);
    std::array<ID3D11ShaderResourceView *, 5> extras;
    auto p = layerParameters(target, layer, extras);
    // A colour layer keeps mode 1 in options.w; mix is flagged separately.
    p.extra[2] = 1;
    // Opacity scales the blend weight, not the mixed colour.
    p.extra[3] = float(std::clamp(layer.opacity, 0.0, 1.0));
    p.color[3] = float(layer.color.alphaF());
    if (layer.gradient)
        p.color[3] = 1;
    extras[4] = base.view.Get();
    d->draw(target, p, layer.image.view.Get(), layer.coverage.view.Get(), false, false, extras);
    return target;
}
GpuImage D3D11ImagePipeline::repeatOverlay(const GpuImage &base, const GpuImage &tile,
                                           QSizeF period, QPointF translation) {
    if (!base.texture || !base.premultiplied || !tile.view || !std::isfinite(period.width()) ||
        !std::isfinite(period.height()) || period.width() <= 0 || period.height() <= 0 ||
        !std::isfinite(translation.x()) || !std::isfinite(translation.y()))
        throw std::invalid_argument("Invalid repeated overlay");
    auto target = d->surface(base.size);
    d->context->CopyResource(target.texture.Get(), base.texture.Get());
    auto p = params(base.size);
    rect(p.rect, {translation.x(), translation.y(), period.width(), period.height()});
    p.options[0] = tile.premultiplied ? 1.0f : 0.0f;
    p.options[3] = repeatMode;
    d->draw(target, p, tile.view.Get(), nullptr, true, true);
    return target;
}
GpuImage D3D11ImagePipeline::gaussianBlur(const GpuImage &source, double sigma) {
    if (!source.texture || !source.premultiplied || !std::isfinite(sigma) || sigma > 16384)
        throw std::invalid_argument("Invalid linear blur source");
    if (sigma <= .01)
        return source;
    auto x = d->surface(source.size), y = d->surface(source.size);
    auto p = params(source.size);
    p.options[0] = float(sigma);
    p.options[3] = blurX;
    d->draw(x, p, source.view.Get(), nullptr, false);
    p.options[3] = blurY;
    d->draw(y, p, x.view.Get(), nullptr, false);
    return y;
}
void D3D11ImagePipeline::beginFrame() {
    ++d->frameGeneration;
    for (auto &entry : d->pool)
        entry.inUse = false;
    for (auto &entry : d->uploads)
        entry.inUse = false;
    for (auto &entry : d->sharedCopies)
        entry.inUse = false;
    // Evict textures unused for more than 4 frames (e.g. after window resize or export size change),
    // and cap total pooled FP16 surfaces to keep VRAM bounded.
    constexpr quint64 maxIdleFrames = 4;
    d->pool.erase(std::remove_if(d->pool.begin(), d->pool.end(),
                                 [gen = d->frameGeneration](const Impl::Pooled &entry) {
                                     return gen > entry.lastUsedFrame &&
                                            (gen - entry.lastUsedFrame) > maxIdleFrames;
                                 }),
                  d->pool.end());
    constexpr size_t limit = 24;
    if (d->pool.size() > limit) {
        std::stable_sort(d->pool.begin(), d->pool.end(),
                         [](const Impl::Pooled &a, const Impl::Pooled &b) {
                             return a.lastUsedFrame < b.lastUsedFrame;
                         });
        d->pool.erase(d->pool.begin(), d->pool.begin() + qsizetype(d->pool.size() - limit));
    }
    if (d->uploads.size() > 8)
        d->uploads.erase(d->uploads.begin(), d->uploads.begin() + qsizetype(d->uploads.size() - 8));
    if (d->sharedCopies.size() > 12) {
        std::stable_sort(d->sharedCopies.begin(), d->sharedCopies.end(),
                         [](const Impl::SharedCopySlot &a, const Impl::SharedCopySlot &b) {
                             return a.lastUsedFrame < b.lastUsedFrame;
                         });
        d->sharedCopies.erase(d->sharedCopies.begin(),
                              d->sharedCopies.begin() + qsizetype(d->sharedCopies.size() - 12));
    }
    constexpr quint64 maxSharedIdleFrames = 60;
    d->sharedImports.erase(
        std::remove_if(d->sharedImports.begin(), d->sharedImports.end(),
                       [gen = d->frameGeneration](const Impl::OpenedSharedSlot &entry) {
                           return gen > entry.lastUsedFrame &&
                                  (gen - entry.lastUsedFrame) > maxSharedIdleFrames;
                       }),
        d->sharedImports.end());
}
qsizetype D3D11ImagePipeline::pooledSurfaceCount() const {
    return qsizetype(d->pool.size());
}
GpuImage D3D11ImagePipeline::frameSurface(QSize pixels, CompositionRect extent) {
    return d->pooled(pixels, extent);
}
GpuImage D3D11ImagePipeline::transparentFrame(QSize pixels, CompositionRect extent) {
    auto image = d->pooled(pixels, extent);
    const float clear[4]{};
    d->context->ClearRenderTargetView(image.target.Get(), clear);
    return image;
}
GpuImage D3D11ImagePipeline::persistentCopy(const GpuImage &source) {
    if (!source.texture)
        return {};
    D3D11_TEXTURE2D_DESC desc;
    source.texture->GetDesc(&desc);
    auto copy = d->surface(source.size, desc.Format);
    d->context->CopyResource(copy.texture.Get(), source.texture.Get());
    copy.extent = source.extent;
    copy.premultiplied = source.premultiplied;
    return copy;
}
GpuImage D3D11ImagePipeline::uploadFrame(const QImage &image) {
    if (image.isNull())
        return {};
    bool opaqueRgb = false;
    const auto straight = d->frameUpload(image, opaqueRgb);
    auto target = d->pooled(straight.size, {});
    auto p = params(target);
    rect(p.rect, {0, 0, double(straight.size.width()), double(straight.size.height())});
    rect(p.source, {0, 0, 1, 1});
    p.options[0] = opaqueRgb ? 2.0f : (straight.premultiplied ? 1.0f : 0.0f);
    d->draw(target, p, straight.view.Get(), nullptr, false);
    return target;
}
GpuImage D3D11ImagePipeline::importSharedFrame(const SharedGpuFrame &frame) {
    if (!frame.isValid() || !d->device || !d->context)
        return {};
    if (frame.adapterLuid != 0 && d->adapterLuid != 0 && frame.adapterLuid != d->adapterLuid)
        return {};
    ID3D11Texture2D *opened = nullptr;
    IDXGIKeyedMutex *openedMutex = nullptr;
    for (auto &slot : d->sharedImports) {
        if (slot.surfaceId == frame.surfaceId && slot.sharedHandle == frame.sharedHandle &&
            slot.size == frame.size && slot.texture) {
            slot.lastUsedFrame = d->frameGeneration;
            slot.owner = frame.owner;
            opened = slot.texture.Get();
            openedMutex = slot.keyedMutex.Get();
            break;
        }
    }
    if (!opened) {
        ComPtr<ID3D11Texture2D> tex;
        const HRESULT hr = d->device->OpenSharedResource(
            static_cast<HANDLE>(frame.sharedHandle), IID_PPV_ARGS(&tex));
        if (FAILED(hr) || !tex)
            return {};
        ComPtr<IDXGIKeyedMutex> keyedMutex;
        (void)tex.As(&keyedMutex);
        constexpr size_t maxSharedImports = 32;
        if (d->sharedImports.size() >= maxSharedImports) {
            auto oldest = std::min_element(
                d->sharedImports.begin(), d->sharedImports.end(),
                [](const Impl::OpenedSharedSlot &a, const Impl::OpenedSharedSlot &b) {
                    return a.lastUsedFrame < b.lastUsedFrame;
                });
            if (oldest != d->sharedImports.end())
                d->sharedImports.erase(oldest);
        }
        d->sharedImports.push_back({frame.surfaceId, frame.sharedHandle, frame.size, tex,
                                    keyedMutex, frame.owner, d->frameGeneration});
        opened = tex.Get();
        openedMutex = keyedMutex.Get();
    }
    D3D11_TEXTURE2D_DESC openedDesc{};
    opened->GetDesc(&openedDesc);
    const DXGI_FORMAT copyFormat = (openedDesc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT)
                                       ? DXGI_FORMAT_R16G16B16A16_FLOAT
                                       : DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    GpuImage copy;
    Impl::SharedCopySlot *copySlot = nullptr;
    bool cacheHit = false;
    if (frame.frameSerial != 0) {
        for (auto &slot : d->sharedCopies) {
            if (slot.image.view && slot.image.size == frame.size && slot.format == copyFormat &&
                slot.surfaceId == frame.surfaceId && slot.frameSerial == frame.frameSerial) {
                slot.inUse = true;
                slot.lastUsedFrame = d->frameGeneration;
                copy = slot.image;
                copySlot = &slot;
                cacheHit = true;
                break;
            }
        }
    }
    if (!cacheHit) {
        Impl::SharedCopySlot *lru = nullptr;
        for (auto &slot : d->sharedCopies) {
            if (!slot.inUse && slot.image.size == frame.size && slot.format == copyFormat) {
                if (!lru || slot.lastUsedFrame < lru->lastUsedFrame)
                    lru = &slot;
            }
        }
        if (lru) {
            lru->inUse = true;
            copy = lru->image;
            copySlot = lru;
        }
    }
    if (!copy.view) {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = UINT(frame.size.width());
        desc.Height = UINT(frame.size.height());
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = copyFormat;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        copy.size = frame.size;
        checked(d->device->CreateTexture2D(&desc, nullptr, &copy.texture), "SharedCopyTexture");
        checked(d->device->CreateShaderResourceView(copy.texture.Get(), nullptr, &copy.view),
                "SharedCopyView");
        d->sharedCopies.push_back({copy, copyFormat, true, 0, 0, d->frameGeneration});
        copySlot = &d->sharedCopies.back();
    }
    if (!cacheHit) {
        if (openedMutex) {
            const HRESULT acquireHr = openedMutex->AcquireSync(0, 100);
            if (acquireHr != S_OK) {
                if (copySlot) {
                    copySlot->inUse = false;
                    copySlot->surfaceId = 0;
                    copySlot->frameSerial = 0;
                }
                return {};
            }
            d->context->CopyResource(copy.texture.Get(), opened);
            d->context->Flush();
            openedMutex->ReleaseSync(0);
        } else {
            d->context->CopyResource(copy.texture.Get(), opened);
        }
        if (copySlot) {
            copySlot->surfaceId = frame.surfaceId;
            copySlot->frameSerial = frame.frameSerial;
            copySlot->lastUsedFrame = d->frameGeneration;
        }
    }
    auto target = d->pooled(copy.size, {});
    auto p = params(target);
    rect(p.rect, {0, 0, double(copy.size.width()), double(copy.size.height())});
    rect(p.source, {0, 0, 1, 1});
    p.options[0] = 2.0f; // opaque BGRA video frame
    d->draw(target, p, copy.view.Get(), nullptr, false);
    return target;
}
GpuImage D3D11ImagePipeline::resample(const GpuImage &source, QSize pixels,
                                      CompositionRect extent) {
    auto target = d->pooled(pixels, extent);
    GpuLayer layer;
    layer.image = source;
    layer.destination = source.area();
    draw(target, layer, Blend::replace);
    return target;
}
GpuImage D3D11ImagePipeline::applyCameraBeauty(const GpuImage &source,
                                               const CameraBeautySettings &rawSettings,
                                               const QVector<CameraBeautyFaceRegion> &faceRegions) {
    const auto settings = rawSettings.clamped();
    if (!settings.isEnabled() || !source.isValid() || !source.premultiplied ||
        source.size.width() < 2 || source.size.height() < 2)
        return source;
    const float smoothing = float(settings.smoothing);
    const float whitening = float(settings.whitening);
    GpuImage blurTex = source;
    if (smoothing > 0.001f) {
        const double minEdge = double(std::min(source.size.width(), source.size.height()));
        const double blurSigma =
            std::max(1.8, minEdge * 0.0085 * (0.45 + 0.55 * double(smoothing)));
        blurTex = blur(source, blurSigma, true);
    }
    auto target = d->pooled(source.size, source.extent);
    auto p = params(target);
    const int faceCount = std::min(int(faceRegions.size()), kMaxCameraBeautyFaceRegions);
    p.options[0] = smoothing;
    p.options[1] = whitening;
    p.options[2] = float(faceCount);
    p.options[3] = float(beautyMode);
    for (int i = 0; i < faceCount; ++i) {
        const auto &fr = faceRegions[i];
        p.beautyFaces[i][0] = fr.centerX;
        p.beautyFaces[i][1] = fr.centerY;
        p.beautyFaces[i][2] = fr.radiusX;
        p.beautyFaces[i][3] = fr.radiusY;
        p.beautyOpacities[i] = std::clamp(fr.opacity, 0.0f, 1.0f);
    }
    d->draw(target, p, source.view.Get(), nullptr, false, false,
            {nullptr, nullptr, nullptr, nullptr, blurTex.view.Get()});
    return target;
}
GpuImage D3D11ImagePipeline::applyScreenOptics(const GpuImage &source, const ScreenLook &look,
                                               const PictureColor &rawColor, CompositionPoint focus,
                                               double magnification, double time) {
    const auto color = rawColor.clamped();
    const bool hasOptics = look.isActive();
    const bool hasColor = !color.isNeutral();
    if ((!hasOptics && !hasColor) || !source.isValid() || !source.premultiplied ||
        source.size.width() < 2 || source.size.height() < 2)
        return source;
    GpuImage blurTex = source;
    if (look.hasDepth()) {
        const double minEdge = double(std::min(source.size.width(), source.size.height()));
        const double sigma = std::clamp(look.depth * 18.0 * minEdge / 1080.0, 1.0, 28.0);
        blurTex = blur(source, sigma, true);
    }
    auto target = d->pooled(source.size, source.extent);
    auto p = params(target);
    p.options[0] = float(std::clamp(look.depth, 0.0, 1.0));
    p.options[1] = float(std::clamp(look.vignette, 0.0, 1.0));
    p.options[2] = look.hasTexture() ? float(int(*look.texture) + 1) : 0.0f;
    p.options[3] = float(screenOpticsMode);
    p.flags[0] = look.usesDiagonalFocus ? 1.0f : 0.0f;
    p.flags[1] = float(std::clamp(look.focusDirection, -1.0, 1.0));
    p.flags[2] = float(std::clamp(look.focusAngle, -45.0, 45.0) * 3.14159265358979323846 / 180.0);
    p.flags[3] = float(std::clamp(look.textureStrength, 0.0, 1.0));
    p.grad0[0] = float(std::clamp(focus.x, 0.0, 1.0));
    p.grad0[1] = float(std::clamp(focus.y, 0.0, 1.0));
    p.grad0[2] = float(std::clamp(look.scanlineStrength, 0.0, 1.0));
    p.grad0[3] = float(std::max(magnification, 1.0));
    p.grad1[0] = float(std::isfinite(time) ? time : 0.0);
    p.grad1[1] = hasColor ? 1.0f : 0.0f;
    p.grad1[2] = float(int(color.look));
    p.grad1[3] = float(color.saturation);
    p.gradColor0[0] = float(color.brightness);
    p.gradColor0[1] = float(color.contrast);
    p.gradColor0[2] = float(color.warmth);
    d->draw(target, p, source.view.Get(), nullptr, false, false,
            {nullptr, nullptr, nullptr, nullptr, blurTex.view.Get()});
    return target;
}
GpuImage D3D11ImagePipeline::applyScreenExposure(const GpuImage &source,
                                                 const ScreenExposure &exposure) {
    if (!exposure.isActive() || !source.isValid() || !source.premultiplied ||
        source.size.width() < 2 || source.size.height() < 2)
        return source;
    auto target = d->pooled(source.size, source.extent);
    auto p = params(target);
    p.options[0] = float(std::clamp(exposure.strength, 0.0, 1.0));
    p.options[3] = float(screenShutterMode);
    p.grad0[0] = float(exposure.constant.x);
    p.grad0[1] = float(exposure.constant.y);
    p.grad0[2] = float(exposure.linearX.x);
    p.grad0[3] = float(exposure.linearX.y);
    p.grad1[0] = float(exposure.linearY.x);
    p.grad1[1] = float(exposure.linearY.y);
    p.grad1[2] = float(exposure.quadXX.x);
    p.grad1[3] = float(exposure.quadXX.y);
    p.gradColor0[0] = float(exposure.quadYY.x);
    p.gradColor0[1] = float(exposure.quadYY.y);
    p.gradColor0[2] = float(exposure.quadXY.x);
    p.gradColor0[3] = float(exposure.quadXY.y);
    d->draw(target, p, source.view.Get(), nullptr, false);
    return target;
}
GpuImage D3D11ImagePipeline::blur(const GpuImage &source, double sigma, bool clampEdges) {
    if (!source.texture || !source.premultiplied || !std::isfinite(sigma) || sigma > 16384)
        throw std::invalid_argument("Invalid linear blur source");
    if (sigma <= .01)
        return source;
    // Work at a resolution where the deviation is a few pixels. Each halving
    // averages 2x2 texels through bilinear filtering, so no step aliases.
    const auto area = source.area();
    const double unitsPerPixel = area.width / source.size.width();
    double pixelSigma = sigma / unitsPerPixel;
    GpuImage working = source;
    while (pixelSigma > 6 && working.size.width() > 16 && working.size.height() > 16) {
        const QSize half((working.size.width() + 1) / 2, (working.size.height() + 1) / 2);
        working = resample(working, half, area);
        pixelSigma = sigma * half.width() / area.width;
    }
    auto x = d->pooled(working.size, area), y = d->pooled(working.size, area);
    auto p = params(working.size);
    p.options[0] = float(pixelSigma);
    p.options[3] = blurX;
    p.extra[1] = clampEdges ? 0.0f : 1.0f;
    d->draw(x, p, working.view.Get(), nullptr, false);
    p.options[3] = blurY;
    d->draw(y, p, x.view.Get(), nullptr, false);
    return y;
}
void D3D11ImagePipeline::present(const GpuImage &source, ID3D11Texture2D *texture) {
    if (!source.view || !texture)
        throw std::invalid_argument("Invalid presentation");
    D3D11_TEXTURE2D_DESC desc;
    texture->GetDesc(&desc);
    GpuImage target;
    target.texture = texture;
    const bool srgb = desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ||
                      desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    const bool linearFloat = desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT;
    D3D11_RENDER_TARGET_VIEW_DESC rtv{};
    rtv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    rtv.Format = desc.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS ? DXGI_FORMAT_R8G8B8A8_UNORM
                                                              : desc.Format;
    checked(d->device->CreateRenderTargetView(texture, &rtv, &target.target), "PresentTarget");
    target.size = QSize(int(desc.Width), int(desc.Height));
    const QRect area(QPoint(), target.size);
    target.premultiplied = true;
    auto p = params(target);
    p.options[3] = (srgb || linearFloat) ? readbackMode : presentMode;
    if (srgb || linearFloat) {
        // An sRGB view encodes and an RGBA16F scRGB target expects linear extended values directly.
        p.options[3] = layerMode;
        rect(p.rect, {0, 0, double(area.width()), double(area.height())});
        rect(p.source, {0, 0, 1, 1});
        p.options[0] = 1;
    }
    d->draw(target, p, source.view.Get(), nullptr, false);
}
QImage D3D11ImagePipeline::readback(const GpuImage &source) {
    if (!source.texture || !source.premultiplied)
        throw std::invalid_argument("Invalid linear readback source");
    if (d->rgbaReadbackSize != source.size || !d->rgbaReadbackStaging) {
        d->rgbaReadbackRt = d->surface(source.size, DXGI_FORMAT_R8G8B8A8_TYPELESS);
        D3D11_TEXTURE2D_DESC desc;
        d->rgbaReadbackRt.texture->GetDesc(&desc);
        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        d->rgbaReadbackStaging.Reset();
        checked(d->device->CreateTexture2D(&desc, nullptr, &d->rgbaReadbackStaging),
                "ReadbackTexture");
        d->rgbaReadbackSize = source.size;
    }
    auto p = params(source.size);
    p.options[3] = readbackMode;
    d->draw(d->rgbaReadbackRt, p, source.view.Get(), nullptr, false);
    d->context->CopyResource(d->rgbaReadbackStaging.Get(), d->rgbaReadbackRt.texture.Get());
    D3D11_MAPPED_SUBRESOURCE mapped;
    checked(d->context->Map(d->rgbaReadbackStaging.Get(), 0, D3D11_MAP_READ, 0, &mapped),
            "ReadbackMap");
    QImage image(source.size, QImage::Format_RGBA8888);
    for (int y = 0; y < image.height(); ++y)
        std::memcpy(image.scanLine(y),
                    static_cast<const char *>(mapped.pData) + size_t(y) * mapped.RowPitch,
                    size_t(image.width()) * 4);
    d->context->Unmap(d->rgbaReadbackStaging.Get(), 0);
    return image;
}
void D3D11ImagePipeline::readbackNv12(const GpuImage &source, QSize encodedSize,
                                      uchar *destination) {
    if (!source.texture || !source.premultiplied || !destination || encodedSize.width() < 2 ||
        encodedSize.height() < 2 || (encodedSize.width() & 1) || (encodedSize.height() & 1))
        throw std::invalid_argument("Invalid NV12 readback arguments");
    const QSize uvSize(encodedSize.width() / 2, encodedSize.height() / 2);
    if (d->nv12Size != encodedSize || !d->nv12YStaging || !d->nv12UVStaging) {
        d->nv12YRt = d->surface(encodedSize, DXGI_FORMAT_R8_UNORM);
        d->nv12UVRt = d->surface(uvSize, DXGI_FORMAT_R8G8_UNORM);
        auto makeStaging = [&](ID3D11Texture2D *rt, ComPtr<ID3D11Texture2D> &out) {
            D3D11_TEXTURE2D_DESC desc;
            rt->GetDesc(&desc);
            desc.Usage = D3D11_USAGE_STAGING;
            desc.BindFlags = 0;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            out.Reset();
            checked(d->device->CreateTexture2D(&desc, nullptr, &out), "Nv12StagingTexture");
        };
        makeStaging(d->nv12YRt.texture.Get(), d->nv12YStaging);
        makeStaging(d->nv12UVRt.texture.Get(), d->nv12UVStaging);
        d->nv12Size = encodedSize;
    }
    auto py = params(encodedSize);
    py.source[0] = float(source.size.width());
    py.source[1] = float(source.size.height());
    py.options[3] = nv12YMode;
    d->draw(d->nv12YRt, py, source.view.Get(), nullptr, false);

    auto puv = params(uvSize);
    puv.source[0] = float(source.size.width());
    puv.source[1] = float(source.size.height());
    puv.options[3] = nv12UVMode;
    d->draw(d->nv12UVRt, puv, source.view.Get(), nullptr, false);

    d->context->CopyResource(d->nv12YStaging.Get(), d->nv12YRt.texture.Get());
    d->context->CopyResource(d->nv12UVStaging.Get(), d->nv12UVRt.texture.Get());

    const int w = encodedSize.width(), h = encodedSize.height();
    D3D11_MAPPED_SUBRESOURCE mappedY{};
    checked(d->context->Map(d->nv12YStaging.Get(), 0, D3D11_MAP_READ, 0, &mappedY), "Nv12MapY");
    if (int(mappedY.RowPitch) == w) {
        std::memcpy(destination, mappedY.pData, size_t(w) * h);
    } else {
        for (int y = 0; y < h; ++y)
            std::memcpy(destination + size_t(y) * w,
                        static_cast<const char *>(mappedY.pData) + size_t(y) * mappedY.RowPitch,
                        size_t(w));
    }
    d->context->Unmap(d->nv12YStaging.Get(), 0);

    uchar *chroma = destination + size_t(w) * h;
    D3D11_MAPPED_SUBRESOURCE mappedUV{};
    checked(d->context->Map(d->nv12UVStaging.Get(), 0, D3D11_MAP_READ, 0, &mappedUV), "Nv12MapUV");
    if (int(mappedUV.RowPitch) == w) {
        std::memcpy(chroma, mappedUV.pData, size_t(w) * uvSize.height());
    } else {
        for (int y = 0; y < uvSize.height(); ++y)
            std::memcpy(chroma + size_t(y) * w,
                        static_cast<const char *>(mappedUV.pData) + size_t(y) * mappedUV.RowPitch,
                        size_t(w));
    }
    d->context->Unmap(d->nv12UVStaging.Get(), 0);
}
std::optional<QTransform> D3D11ImagePipeline::inverseProjection(const ProjectedScreenQuad &quad,
                                                                CompositionRect plane) {
    const QPolygonF from{{quad.topLeft.x, quad.topLeft.y},
                         {quad.topRight.x, quad.topRight.y},
                         {quad.bottomRight.x, quad.bottomRight.y},
                         {quad.bottomLeft.x, quad.bottomLeft.y}};
    const QPolygonF to{{plane.x, plane.y},
                       {plane.x + plane.width, plane.y},
                       {plane.x + plane.width, plane.y + plane.height},
                       {plane.x, plane.y + plane.height}};
    QTransform transform;
    if (!QTransform::quadToQuad(from, to, transform))
        return std::nullopt;
    return transform;
}
} // namespace dogsc
