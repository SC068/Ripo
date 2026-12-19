# Pillow native algorithms

Upstream: https://github.com/python-pillow/Pillow/tree/12.3.0/src/libImaging

The hash table, heap, resampling and reduction sources are from Pillow 12.3.0, the version used by the original application. MedianCut.c retains Quant.c up to ImagingQuantize and replaces the Python image-object entry with an RGB-buffer adapter. Imaging.h and Memory.c are Foldera's standalone allocation adapter; no Python interpreter or Python ABI is used. Keep LICENSE and upstream copyright notices with these sources.

BcnDecode.c retains the original BC1–BC7 block algorithms (CC0 notice in source), with a standalone block-buffer entry point replacing the Imaging codec-state interface. No Python runtime is linked.
