#include "Imaging.h"
Imaging ImagingNewDirty(int mode,int width,int height) {
    if(width<=0||height<=0||(size_t)width*height>180000000) return NULL;
    Imaging image=calloc(1,sizeof(*image));if(!image) return NULL;
    image->mode=mode;image->type=IMAGING_TYPE_UINT8;image->bands=mode==IMAGING_MODE_L?1:mode==IMAGING_MODE_RGB?3:4;image->xsize=width;image->ysize=height;
    const size_t stride=(size_t)width*(image->bands==1?1:4);
    image->image=malloc((size_t)height*sizeof(char*));image->block=malloc(stride*height);
    if(!image->image||!image->block) {ImagingDelete(image);return NULL;}
    for(int y=0;y<height;++y) image->image[y]=image->block+stride*y;
    if(image->bands==1) image->image8=(UINT8**)image->image;else image->image32=(INT32**)image->image;
    return image;
}
void ImagingDelete(Imaging image) {if(image) {free(image->block);free(image->image);free(image);}}
Imaging ImagingCopy(Imaging input) {Imaging result=ImagingNewDirty(input->mode,input->xsize,input->ysize);if(result) memcpy(result->block,input->block,(size_t)input->xsize*input->ysize*(input->bands==1?1:4));return result;}
void* ImagingError_MemoryError(void) {return NULL;}
void* ImagingError_ModeError(void) {return NULL;}
void* ImagingError_ValueError(const char* message) {(void)message;return NULL;}
