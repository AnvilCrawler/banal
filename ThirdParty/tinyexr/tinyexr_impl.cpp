// The single translation unit that compiles tinyexr. It uses stb's zlib instead of bundling miniz.
#define TINYEXR_USE_MINIZ 0
#define TINYEXR_USE_STB_ZLIB 1
#define TINYEXR_IMPLEMENTATION
#include <stb_image.h>
#include <stb_image_write.h>

#include "tinyexr.h"
