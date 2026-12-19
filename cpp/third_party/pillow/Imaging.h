/* Foldera standalone adapter for the upstream Pillow resampling kernels. */
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <math.h>
#ifdef _MSC_VER
#define restrict __restrict
#endif
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
typedef uint8_t UINT8;
typedef int32_t INT32;
typedef uint32_t UINT32;
typedef float FLOAT32;
enum {IMAGING_MODE_RGB=1,IMAGING_MODE_RGBA,IMAGING_MODE_L,IMAGING_MODE_P,IMAGING_MODE_1,IMAGING_MODE_I_16N,IMAGING_MODE_I_16B};
enum {IMAGING_TYPE_UINT8=0,IMAGING_TYPE_INT32,IMAGING_TYPE_FLOAT32,IMAGING_TYPE_SPECIAL};
enum {IMAGING_TRANSFORM_BOX=4,IMAGING_TRANSFORM_BILINEAR=2,IMAGING_TRANSFORM_HAMMING=5,IMAGING_TRANSFORM_BICUBIC=3,IMAGING_TRANSFORM_LANCZOS=1};
typedef struct ImagingMemoryInstance {int mode,type,bands,xsize,ysize;UINT8** image8;INT32** image32;char** image;char* block;}* Imaging;
typedef void* ImagingSectionCookie;
#define ImagingSectionEnter(cookie) ((void)(cookie))
#define ImagingSectionLeave(cookie) ((void)(cookie))
#define IMAGING_PIXEL_I(im,x,y) ((im)->image32[(y)][(x)])
#define IMAGING_PIXEL_F(im,x,y) (((FLOAT32*)(im)->image32[(y)])[(x)])
#define MAKE_UINT32(a,b,c,d) ((UINT32)(a)|((UINT32)(b)<<8)|((UINT32)(c)<<16)|((UINT32)(d)<<24))
#define CLIP16(value) ((value)<0?0:(value)>65535?65535:(value))
#define isModeI16(mode) ((mode)==IMAGING_MODE_I_16N||(mode)==IMAGING_MODE_I_16B)
#ifdef __cplusplus
extern "C" {
#endif
Imaging ImagingNewDirty(int mode,int width,int height);
Imaging ImagingCopy(Imaging input);
void ImagingDelete(Imaging image);
void* ImagingError_MemoryError(void);
void* ImagingError_ModeError(void);
void* ImagingError_ValueError(const char* message);
Imaging ImagingResample(Imaging input,int width,int height,int filter,float box[4]);
Imaging ImagingReduce(Imaging input,int xscale,int yscale,int box[4]);
int foldera_quantize_palette(const unsigned char* rgba,int count,unsigned char* colors,int* counts);
#ifdef __cplusplus
}
#endif
