// The only CGLTF_IMPLEMENTATION in the project (like stb_impl.cpp for stb):
// every binary that parses glTF gets it through engine.cooker.objects.
#define _CRT_SECURE_NO_WARNINGS // cgltf opens files with fopen
#define CGLTF_IMPLEMENTATION
#include <cgltf.h>