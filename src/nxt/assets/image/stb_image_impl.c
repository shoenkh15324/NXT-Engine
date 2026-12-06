/*
 * stb_image 구현 번역 단위이다.
 *
 * stb_image v2.30, nothings/stb commit 1da9ade1e66195252114f5da497f244704a6c58d
 * (public domain / MIT). PNG와 JPEG만 컴파일해 디코더 범위를 고정한다.
 */
#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
