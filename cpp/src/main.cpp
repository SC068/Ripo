#include "application.h"
#include "gallery_reader.h"
int main(int argc, char **argv) { if(Foldera::GalleryReader::isWorker(argc,argv))return Foldera::GalleryReader::runWorker(argc,argv);return Foldera::runApplication(argc, argv); }
