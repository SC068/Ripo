#pragma once
#include <QtCore/QtGlobal>
#include <cstddef>
#ifdef FOLDERA_NATIVE_BUILD
# define FOLDERA_API Q_DECL_EXPORT
#else
# define FOLDERA_API Q_DECL_IMPORT
#endif
extern "C" {
FOLDERA_API int foldera_abi_version();
FOLDERA_API const char* foldera_qt_version();
FOLDERA_API void foldera_free(void* memory);
FOLDERA_API void* foldera_model_create();
FOLDERA_API void foldera_model_destroy(void* model);
FOLDERA_API int foldera_model_set(void* model,const char* json);
FOLDERA_API int foldera_model_update(void* model,int row,const char* json);
FOLDERA_API void foldera_model_begin(void* model);
FOLDERA_API int foldera_model_end(void* model,const char* json);
FOLDERA_API void* foldera_gallery_create();
FOLDERA_API void foldera_gallery_destroy(void* gallery);
FOLDERA_API void foldera_gallery_bind_rows(void* gallery,const void* rows);
FOLDERA_API int foldera_gallery_update(void* gallery,int row,const char* json);
FOLDERA_API int foldera_gallery_configure(void* gallery,const char* json);
FOLDERA_API int foldera_gallery_layout(void* gallery,int width,int cardWidth,int pureMode,int* sizes,int count);
FOLDERA_API void foldera_gallery_paint(void* gallery,void* painter,void* option,int row,void* pixmap,void** previews,int previewCount);
FOLDERA_API void* foldera_database_open(const char* database,int timeoutMs);
FOLDERA_API void foldera_database_close(void* database);
FOLDERA_API void* foldera_database_call(void* database,const char* request);
FOLDERA_API void* foldera_catalog_call(void* database,const char* directory,const char* request);
typedef void (*FolderaScanEvent)(int,const char*,void*);
typedef void* (*FolderaMetadata)(const char*,const char*,const char*,int,void*);
FOLDERA_API void* foldera_scan_create();
FOLDERA_API void foldera_scan_cancel(void* scan);
FOLDERA_API void foldera_scan_destroy(void* scan);
FOLDERA_API void* foldera_scan_run(void* scan,const char* request,FolderaScanEvent event,FolderaMetadata metadata,void* user);
FOLDERA_API void* foldera_query(const char* database,const char* sql,const char* arguments);
FOLDERA_API void* foldera_canvas_create(void* parent,const char* background);
FOLDERA_API void foldera_canvas_destroy(void* canvas);
FOLDERA_API void* foldera_canvas_item(void* canvas);
FOLDERA_API void* foldera_canvas_movie(void* canvas);
FOLDERA_API int foldera_canvas_state(void* canvas);
FOLDERA_API void foldera_canvas_clear(void* canvas);
FOLDERA_API void foldera_canvas_prepare(void* canvas,const char* path,const char* thumbnail,int width,int height,int allowUpscale);
FOLDERA_API void foldera_canvas_decoded(void* canvas,void* image,const char* error);
FOLDERA_API void foldera_canvas_command(void* canvas,int command,double factor,int allowUpscale);
FOLDERA_API int foldera_instance_acquire(void* lock,const char* channel,const char* data,const char* mapping,int background,int timeoutMs);
FOLDERA_API int foldera_instance_notify(const char* channel,const char* data,const char* mapping,int background);
typedef void* (*FolderaRequest)(const char*,void*);
FOLDERA_API void* foldera_server_create(void* parent,const char* name,FolderaRequest handler,void* user);
FOLDERA_API void* foldera_read_image(const char* source,int maxWidth,int maxHeight,int autoTransform);
FOLDERA_API void foldera_image_destroy(void* image);
}
